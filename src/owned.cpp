#include "owned.h"

#include <windows.h>


#include "rows.h"

namespace owned {
namespace {

using rows::copy;

constexpr uint32_t kVehicleKindRva = 0x6396980, kInventoriesRva = 0xA922BD8, kVehicleDataRva = 0x655D0B0, kPoolRva = 0x7ED5610;
constexpr uint32_t kOwners[] = {0xC0000002, 0xC0000003};            // what the two characters own
constexpr uint32_t kImpounded = 0x400;                              // in a record's state
constexpr uint32_t kSpaces = 0x48C26615, kBank = 0x33D93B8C, kCash = 0x7C407083;

struct Item {
    uint8_t b[0x88];
    template <class T> T at(int o) const {
        T v;
        memcpy(&v, b + o, sizeof(v));
        return v;
    }
};

// Calls each(item's address, item, its kind of thing) for all items below that one. The game changes these on its script thread only.
template <class F> void walk(uint8_t* base, uint8_t* p, int depth, int& left, F&& each) {
    Item i;
    if (!p || (reinterpret_cast<uintptr_t>(p) & 7) || depth > 9 || --left < 0 || !copy(i.b, p, sizeof(i.b))) return;
    // Every item starts with the list of functions of its kind, and those of all kinds lie together. Whatever else there is must not be
    // followed: that takes seconds, on the game's own thread.
    const uint64_t kind = i.at<uint64_t>(0) - reinterpret_cast<uint64_t>(base) - kVehicleKindRva + 0x280;
    if (kind >= 0x400) return;
    uint32_t key[4] = {};
    if (!copy(key, i.at<uint8_t*>(0x38), sizeof(key))) return;
    if (!each(p, i, key[2])) return;
    uint8_t* const children = i.at<uint8_t*>(8);
    const int n = i.at<uint16_t>(0x10);
    for (int c = 0; children && c < n; c++) {
        uint8_t* child = nullptr;
        if (!copy(&child, children + size_t(c) * 8, 8)) return;
        walk(base, child, depth + 1, left, each);
    }
}
// Whether that item lies right in the one of that kind.
bool isIn(const Item& i, uint32_t kind) {
    uint8_t *parent = i.at<uint8_t*>(0x30), *row = nullptr;
    uint32_t key[4] = {};
    return parent && copy(&row, parent + 0x38, 8) && row && copy(key, row, sizeof(key)) && key[2] == kind;
}
// Some of an inventory's fields are plain numbers. This read fails without a fault, which the runtime would write to its log even when caught.
// Not VirtualQuery: that goes through all of a region's pages, and the game's regions are huge.
bool readable(const void* p) {
    uint64_t v;
    SIZE_T got = 0;
    return p && ReadProcessMemory(GetCurrentProcess(), p, &v, sizeof(v), &got) && got == sizeof(v);
}
template <class F> bool inventories(uint8_t* base, F&& each) {
    uint8_t *all = nullptr, *table = nullptr;
    uint32_t room = 0;
    if (!base || !copy(&all, base + kInventoriesRva, 8) || !all || !copy(&room, all + 0x77C8, 4) || !copy(&table, all + 0x77D0, 8) || !table || !room || room > 4096) return false;
    int found = 0;
    for (uint32_t g = 0; g < room; g++) {  // groups of 16: a byte each that says whether it is taken, then key and inventory
        uint8_t group[0x110];
        if (!copy(group, table + size_t(g) * 0x110, sizeof(group))) return false;
        for (int k = 0; k < 16; k++) {
            uint32_t key;
            uint8_t* inventory;
            memcpy(&key, group + 0x10 + k * 16, 4), memcpy(&inventory, group + 0x18 + k * 16, 8);
            if (group[k] >= 0x80 || (key != kOwners[0] && key != kOwners[1]) || !inventory) continue;
            found++;
            int left = 20000;
            for (int o = 0x10; o < 0x148; o += 8) {
                uint8_t* p = nullptr;
                if (copy(&p, inventory + o, 8) && readable(p)) walk(base, p, 0, left, [&](uint8_t* at, const Item& i, uint32_t what) { return each(key, at, i, what); });
            }
        }
    }
    return found > 0;
}

}  // namespace

bool received(uint8_t* base, const uint32_t* awards, int n, bool* had) {
    for (int i = 0; i < n; i++) had[i] = false;
    uint8_t *all = nullptr, *table = nullptr;
    uint32_t room = 0;
    if (!base || !copy(&all, base + kInventoriesRva, 8) || !all || !copy(&room, all + 0x77C8, 4) || !copy(&table, all + 0x77D0, 8) || !table || !room || room > 4096) return false;
    int read = 0;
    for (uint32_t g = 0; g < room * 16; g++) {
        uint8_t taken = 0x80, *inventory = nullptr, *list = nullptr, *of = nullptr, *notes = nullptr;
        uint32_t key = 0, size[2] = {};  // groups of 16, notes in them
        uint8_t* const group = table + size_t(g / 16) * 0x110;
        if (!copy(&taken, group + g % 16, 1) || taken >= 0x80 || !copy(&key, group + 0x10 + g % 16 * 16, 4) || (key != kOwners[0] && key != kOwners[1])) continue;
        if (!copy(&inventory, group + 0x18 + g % 16 * 16, 8) || !copy(&list, inventory + 0x100, 8) || !readable(list) || !copy(&of, list + 8, 8) || of != inventory) continue;
        if (!copy(size, list + 0x20, 8) || !copy(&notes, list + 0x28, 8) || !size[0] || size[0] > 1024 || size[1] > size[0] * 16 || !readable(notes)) continue;
        read++;
        for (uint32_t k = 0; k < size[0]; k++) {
            struct { uint8_t taken[16]; uint32_t note[16][2]; } b;  // the award, how often
            static_assert(sizeof(b) == 0x90);
            if (!copy(&b, notes + size_t(k) * sizeof(b), sizeof(b))) return false;
            for (int j = 0; j < 16; j++)
                for (int i = 0; b.taken[j] < 0x80 && i < n; i++) had[i] |= b.note[j][0] == awards[i];
        }
    }
    return read > 0;
}

const Vehicle* List::inUse(uint32_t who) const {
    for (int i = 0; i < count; i++)
        if (who && all[i].inUseBy == who && all[i].inUse()) return &all[i];
    return nullptr;
}
const Vehicle* List::byNumber(uint32_t number) const {
    for (int i = 0; number && i < count; i++) {
        uint32_t n = 0;
        if (rows::copy(&n, all[i].item + 0x5C, 4) && n == number) return &all[i];
    }
    return nullptr;
}
const Vehicle* List::byLook(uint32_t look) const {
    for (int i = 0; look && i < count; i++)
        if (all[i].look == look) return &all[i];
    return nullptr;
}
const Vehicle* List::byId(uint32_t lo, uint32_t hi) const {
    for (int i = 0; i < count; i++)
        if (all[i].idLo == lo && all[i].idHi == hi) return &all[i];
    return nullptr;
}

bool read(uint8_t* base, List& out) {
    out.count = 0;
    return inventories(base, [&](uint32_t inventory, uint8_t* at, const Item& i, uint32_t what) {
        if (i.at<uint64_t>(0x48) != reinterpret_cast<uint64_t>(base) + kVehicleDataRva) return true;
        for (int k = 0; k < out.count; k++)
            if (out.all[k].item == at) return false;  // reached twice
        if (out.count < kMost)
            out.all[out.count++] = {at, i.at<uint32_t>(0x2C), i.at<uint32_t>(0x28), what, i.at<uint32_t>(0x40), i.at<uint32_t>(0x70), i.at<uint32_t>(0x68), i.at<uint32_t>(0x58), i.at<uint32_t>(0x6C), inventory, isIn(i, kInUse), isIn(i, kNoGarage)};
        return false;  // its parts are no vehicles
    });
}

namespace {
// Calls each(record) for the game's pool of registered vehicles, laid out as said at storedCars in property.cpp. False when a part can't be read.
template <class F> bool records(uint8_t* base, F&& each) {
    uint8_t *pool = nullptr, *records = nullptr, *marks = nullptr;
    uint32_t count = 0, inUse = 0;
    if (!base || !copy(&pool, base + kPoolRva, 8) || !pool || !copy(&records, pool, 8) || !copy(&count, pool + 0xC, 4) || !copy(&marks, pool + 0x28, 8) || !copy(&inUse, pool + 0x30, 4) || !records || !marks || !inUse || count > 1000) return false;
    for (uint32_t i = 0; i < count; i++) {
        uint32_t mark = 0;
        Item item;
        if (!copy(&mark, marks + size_t(i) * 4, 4)) return false;
        if ((mark & inUse) != inUse) continue;
        if (!copy(item.b, records + size_t(i) * sizeof(item.b), sizeof(item.b))) return false;
        each(item);
    }
    return true;
}
}  // namespace

bool parked(uint8_t* base, std::vector<Parked>& out) {
    out.clear();
    return records(base, [&](const Item& i) {
        if (i.at<uint32_t>(0x70)) out.push_back({i.at<uint32_t>(0x5C), i.at<uint32_t>(0x70), i.at<uint32_t>(0x54)});
    });
}
bool exists(uint8_t* base, uint32_t number) {
    bool found = false;
    return !records(base, [&](const Item& i) { found |= i.at<uint32_t>(0x5C) == number; }) || found;
}
bool countImpounded(uint8_t* base, int& all, int& impounded) {
    all = impounded = 0;
    return records(base, [&](const Item& i) { all++, impounded += (i.at<uint32_t>(0x6C) & kImpounded) != 0; });
}

bool heldIn(const Vehicle& v, uint32_t property) {
    uint8_t* p = v.item;
    Item i;
    for (int up = 0; up < 5; up++) {  // the item with the slots, a group, the property
        if (!copy(&p, p + 0x30, 8) || !p || (reinterpret_cast<uintptr_t>(p) & 7) || !copy(i.b, p, sizeof(i.b)) || (!up && i.at<uint32_t>(0x40) != kSpaces)) return false;
        uint32_t key[4] = {};
        if (!copy(key, i.at<uint8_t*>(0x38), sizeof(key))) return false;
        if (key[2] == property) return true;
    }
    return false;
}
bool holderOf(uint8_t* base, uint32_t property, Holder& out) {
    // The property, below it a group of things, below that the item with the slots. Told apart by walking only below the property.
    uint8_t* at = nullptr;
    inventories(base, [&](uint32_t, uint8_t* p, const Item&, uint32_t what) {
        if (what == property && !at) at = p;
        return !at;
    });
    if (!at) return false;
    uint8_t* holder = nullptr;
    int left = 2000;
    walk(base, at, 0, left, [&](uint8_t* p, const Item& i, uint32_t) {
        if (i.at<uint32_t>(0x40) == kSpaces && !holder) holder = p, out.idLo = i.at<uint32_t>(0x2C), out.idHi = i.at<uint32_t>(0x28);
        return !holder;
    });
    if (!holder) return false;
    out.count = 0, left = 2000;
    walk(base, holder, 0, left, [&](uint8_t* p, const Item& i, uint32_t) {
        if (p != holder && out.count < 256) out.taken[out.count++] = i.at<uint32_t>(0x40);
        return p == holder;
    });
    return true;
}

namespace {
uint8_t* find(uint8_t* base, uint32_t key) {
    uint8_t* at = nullptr;
    inventories(base, [&](uint32_t, uint8_t* p, const Item&, uint32_t what) {
        if (what == key && !at) at = p;
        return !at;
    });
    return at;
}
constexpr uint32_t kLooseSlots[] = {0x080B25D3, 0x1142580E, 0x1CA74F0B, 0x2255FA35, 0x268462C5, 0x446B1E96, 0x4B25ABEF, 0x4DDD317A, 0x7140F841, 0x80CDB72B,
                                    0x9A02C9A8, 0xA5B88100, 0xA772847C, 0xABB16D05, 0xB687229D, 0xC9B648FB, 0xCAF82BAE, 0xCBE84D67, 0xD6AA62EB, 0xDBFBED86};
}  // namespace

bool holderOf(uint8_t* base, In in, Holder& out) {
    uint8_t* const holder = find(base, in == In::use ? kInUse : kNoGarage);
    Item i;
    if (!holder || !copy(i.b, holder, sizeof(i.b))) return false;
    out.idLo = i.at<uint32_t>(0x2C), out.idHi = i.at<uint32_t>(0x28), out.count = 0;
    int left = 2000;
    walk(base, holder, 0, left, [&](uint8_t* p, const Item& c, uint32_t) {
        if (p != holder && out.count < 256) out.taken[out.count++] = c.at<uint32_t>(0x40);
        return p == holder;
    });
    return true;
}
uint32_t freeSlot(In in, const Holder& h) {
    const auto first = [&](const auto& slots) {
        for (const uint32_t s : slots) {
            bool taken = false;
            for (int i = 0; i < h.count; i++) taken |= h.taken[i] == s;
            if (!taken) return s;
        }
        return 0u;
    };
    return in == In::use ? first(kInUseSlots) : first(kLooseSlots);
}

bool money(uint8_t* base, Money& out) {
    out.count = 0, out.dollars = 0;
    uint8_t* top = find(base, kInUse);  // the bank is in no list of the inventory: from here up to what holds it all, and down again
    Item i;
    for (int d = 0; top && d < 12 && copy(i.b, top, sizeof(i.b)) && i.at<uint8_t*>(0x30); d++) top = i.at<uint8_t*>(0x30);
    uint8_t* bank = nullptr;
    int left = 5000;
    walk(base, top, 0, left, [&](uint8_t* p, const Item&, uint32_t what) {
        if (what == kBank && !bank) bank = p;
        return !bank && (p == top);  // it is right below the top
    });
    if (!bank) return false;
    left = 500;
    walk(base, bank, 0, left, [&](uint8_t*, const Item& c, uint32_t what) {
        if (what != kCash || out.count == 16) return true;
        const uint64_t dollars = c.at<uint64_t>(0x18);
        if (dollars) out.stacks[out.count++] = {c.at<uint32_t>(0x2C), c.at<uint32_t>(0x28), dollars}, out.dollars += dollars;
        return false;
    });
    return true;
}

}  // namespace owned
