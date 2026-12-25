#include "listing.h"

#include "game.h"
#include "lots.h"
#include "property_rules.h"
#include "rows.h"

namespace listing {
namespace {

using namespace rows;
using lots::kAll;
using lots::kLots;

struct Table {
    const char* name;
    uint32_t global, rows, count, stride;
    bool price, texts;
    uint8_t* mine;
    const char* said;
    rules::Settled settled;
};
Table g_tables[] = {{"prices", 0xABB9AA8, 0x30, 0x38, 0x28, true, false, nullptr, nullptr, {}},
                    {"price groups", 0xABB9AA8, 0x90, 0x98, 0x20, false, false, nullptr, nullptr, {}},
                    {"texts", 0xABB75A0, 0x110, 0x118, 0x30, false, true, nullptr, nullptr, {}}};
constexpr uint32_t kUnlocks = 0xA922F90;  // -> {u32 room, u32 count, rows}
constexpr uint8_t kForSale = 0x0F, kSeen = 2 | 4;  // what the game's own garages have; unlocked and visible

uint8_t* g_base;
uint32_t* g_dollars[kLots];

// A price row points at +0x18 to its one entry: {buy, ... +0x10 costs {list, count}}, with one cost: {cash, dollars}.
constexpr uint32_t kBuy = 0xC96FEC6B, kCash = 0x7C407083;
bool readCost(uint8_t* row, uint8_t* entry, uint8_t*& cost, uint32_t (&was)[2]) {
    return at<uint16_t>(row + 0x20) == 1 && copy(entry, at<void*>(row + 0x18), 0x20) && at<uint32_t>(entry) == kBuy && at<uint16_t>(entry + 0x18) == 1 &&
           copy(was, cost = at<uint8_t*>(entry + 0x10), 8) && was[0] == kCash;
}
bool ownCost(uint8_t* row, int lot) {
    uint8_t* e = memory(0x40);
    if (!e) return false;
    uint8_t* cost = nullptr;
    uint32_t was[2];
    if (!readCost(row, e, cost, was)) return release(e), false;
    at<uint32_t>(e + 0x20) = kCash;
    at<uint32_t>(e + 0x24) = g_dollars[lot] ? *g_dollars[lot] : kAll[lot].dollars;  // the tables read anew: the price stays
    at<void*>(e + 0x10) = e + 0x20;
    at<void*>(row + 0x18) = e;
    g_dollars[lot] = &at<uint32_t>(e + 0x24);
    return true;
}

// A text row points at +0x10 to its three entries: {kind, +0x08 texts {list, count}}. One of them is the name.
constexpr uint32_t kName = 0x1E32A1BB;
bool ownName(uint8_t* row, int lot) {
    uint8_t* e = at<uint16_t>(row + 0x18) == 3 ? memory(0x50) : nullptr;
    if (!e) return false;
    if (copy(e, at<void*>(row + 0x10), 3 * 0x18))
        for (int i = 0; i < 3; i++)
            if (uint8_t* x = e + i * 0x18; at<uint32_t>(x) == kName && at<uint16_t>(x + 0x10) == 1) {
                at<uint32_t>(e + 0x48) = kAll[lot].place;
                at<void*>(x + 8) = e + 0x48;
                at<void*>(row + 0x10) = e;
                return true;
            }
    return release(e), false;
}

// Null when our rows are in, otherwise why not.
const char* addTo(Table& t) {
    uint8_t *h = nullptr, *list = nullptr;
    uint16_t n[2] = {};
    if (!copy(&h, g_base + t.global, 8) || !h || !copy(&list, h + t.rows, 8) || !copy(n, h + t.count, 4) || !list || !n[0]) return "not loaded";
    if (list == t.mine) return nullptr;
    const ULONGLONG now = GetTickCount64();
    if (!t.settled.ask(now, reinterpret_cast<uint64_t>(list), n[0], 0)) return "still changing";
    const auto no = [&](const char* why) { return t.settled.refused(now), why; };
    if (n[0] > 0xFFFF - kLots) return no("full");
    uint8_t* a = memory((size_t(n[0]) + kLots) * t.stride);
    if (!a) return no("no memory");
    const char* why = copy(a, list, size_t(n[0]) * t.stride) ? nullptr : "not readable";
    int m = n[0];
    for (int lot = 0; lot < kLots && !why; lot++) {
        const rules::Place p = rules::find(a, m, t.stride, kLikeItem, kAll[lot].item);
        uint8_t row[0x30];
        if (p.present) {  // a hot reload: the older copy put it in
            uint8_t entry[0x20], *cost = nullptr;
            uint32_t was[2];
            const int i = rules::find(a, m, t.stride, kAll[lot].item, kAll[lot].item).src;
            if (t.price && readCost(a + size_t(i) * t.stride, entry, cost, was)) g_dollars[lot] = reinterpret_cast<uint32_t*>(cost + 4);
            continue;
        }
        if (!p.sorted || p.src < 0) {
            why = p.sorted ? "without the garage ours are made from" : "not in order";
            break;
        }
        memcpy(row, a + size_t(p.src) * t.stride, t.stride);
        const rules::Swap keys[] = {{kLikeItem, kAll[lot].item}, {kLikePlace, kAll[lot].place}};
        rules::swapKeys(row, t.stride, keys, 2);
        if (t.price && !ownCost(row, lot)) why = "its prices are not as expected";
        else if (t.texts && !ownName(row, lot)) why = "its texts are not as expected";
        else rules::insert(a, m++, t.stride, p.at, row);
    }
    if (why) return release(a), no(why);
    if (m == n[0]) return release(a), t.mine = list, nullptr;
    t.mine = a;
    publish(h + t.rows, h + t.count, a, m);
    return nullptr;
}

uint32_t* priceOf(uint32_t item) {
    const Table& t = g_tables[0];
    uint8_t *h = nullptr, *list = nullptr;
    uint16_t n = 0;
    if (!g_base || !copy(&h, g_base + t.global, 8) || !h || !copy(&list, h + t.rows, 8) || !copy(&n, h + t.count, 2) || !list || !n) return nullptr;
    int from = 0, to = n;  // in the order of the items
    while (from < to) {
        const int mid = (from + to) / 2;
        uint8_t row[0x28];
        if (!copy(row, list + size_t(mid) * t.stride, sizeof(row))) return nullptr;
        const uint32_t key = at<uint32_t>(row);
        if (key == item) {  // a vehicle's row has several entries of 0x30, one of them for buying
            for (int i = 0; i < at<uint16_t>(row + 0x20) && i < 8; i++) {
                uint8_t e[0x20];
                uint32_t cost[2];
                if (copy(e, at<uint8_t*>(row + 0x18) + size_t(i) * 0x30, sizeof(e)) && at<uint32_t>(e) == kBuy && at<uint16_t>(e + 0x18) == 1 && copy(cost, at<void*>(e + 0x10), 8) && cost[0] == kCash)
                    return at<uint32_t*>(e + 0x10) + 1;
            }
            return nullptr;
        }
        if (key < item) from = mid + 1;
        else to = mid;
    }
    return nullptr;
}

uint8_t* flagOf(uint32_t item) {  // open addressing, the next one when taken
    uint8_t *o = nullptr, *list = nullptr, *flag = nullptr;
    uint32_t room = 0, key = 0;
    if (!g_base || !copy(&o, g_base + kUnlocks, 8) || !o || !copy(&room, o, 4) || !copy(&list, o + 8, 8) || !list || !room || (room & (room - 1))) return nullptr;
    for (uint32_t i = item & (room - 1), n = 0; n < room; i = (i + 1) & (room - 1), n++) {
        if (!copy(&key, list + size_t(i) * 16, 4) || !key) return nullptr;
        if (key == item) return copy(&flag, list + size_t(i) * 16 + 8, 8) ? flag : nullptr;
    }
    return nullptr;
}

}  // namespace

bool add(uint8_t* gameBase) {
    g_base = gameBase;
    bool all = true;
    for (Table& t : g_tables) {
        const char* why = addTo(t);
        if (!why) t.said = nullptr;
        else {
            all = false;
            if (why != t.said && strcmp(why, "not loaded") && strcmp(why, "still changing")) game::logf("the lots can't be sold for now: the game's table of %s can't be used: %s", t.name, why);
            if (strcmp(why, "not loaded") && strcmp(why, "still changing")) t.said = why;
        }
    }
    return all;
}

bool setPrice(int lot, uint32_t dollars) {
    if (!g_dollars[lot]) return false;
    if (*g_dollars[lot] == dollars) return true;
    InterlockedExchange(reinterpret_cast<volatile LONG*>(g_dollars[lot]), static_cast<LONG>(dollars));
    return true;
}

bool price(uint32_t item, uint32_t& dollars) {
    const uint32_t* p = priceOf(item);
    return p && copy(&dollars, p, 4);
}
bool setPriceOf(uint32_t item, uint32_t dollars) {
    uint32_t* p = priceOf(item);
    return p && copy(p, &dollars, 4);
}

int unlocked(int lot) {
    uint8_t f = 0;
    const uint8_t* flag = flagOf(kAll[lot].item);
    return !flag || !copy(&f, flag, 1) ? -1 : (f & kSeen) == kSeen;
}

lots::FlagRow rowFor(const uint8_t* list, uint32_t room, uint32_t count, uint32_t key) {
    __try {
        return lots::flagRow(list, room, count, key);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return {};
    }
}
// The game makes its table of flags once, from the items it has then. When ours came later, theirs go in here.
bool addFlag(int lot) {
    uint8_t *o = nullptr, *list = nullptr;
    uint32_t n[2] = {};
    const uint32_t key = kAll[lot].item;
    if (!g_base || !copy(&o, g_base + kUnlocks, 8) || !o || !copy(n, o, 8) || !copy(&list, o + 8, 8) || !list || !n[0] || n[0] > 1u << 22) return false;
    const lots::FlagRow r = rowFor(list, n[0], n[1], key);
    if (r.there || r.at < 0) return r.there;
    static uint8_t* flags = memory(kLots);  // stays when the mod goes: the game goes on reading it
    if (!flags) return false;
    uint8_t* row = list + size_t(r.at) * 16;
    uint8_t* flag = flags + lot;
    if (!copy(row + 8, &flag, 8)) return false;
    InterlockedExchange(&at<LONG>(row), static_cast<LONG>(key));  // last: the key makes it a row
    InterlockedIncrement(&at<LONG>(o + 4));
    return true;
}

void unlock(int lot) {
    if (uint8_t* flag = flagOf(kAll[lot].item)) copy(flag, &kForSale, 1);
}

}  // namespace listing
