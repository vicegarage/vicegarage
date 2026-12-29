#include "garages.h"

#include <windows.h>

#include <algorithm>
#include <map>

#include "calls.h"
#include "deal.h"
#include "game.h"
#include "listing.h"
#include "looks.h"
#include "lots.h"
#include "owned.h"
#include "property_rules.h"
#include "reserved.h"
#include "rows.h"
#include "settings.h"
#include "words.h"
#include "vehicles.h"

namespace garages {
namespace {

using namespace rows;

constexpr uint32_t kPlaces = 0x7BD5BE8, kItems = 0xABB75A0;  // the game's tables of places and of items
constexpr uint32_t kOwner = 0xC0000002, kOther = 0xC0000003, kStoryKeepsIt = 0xFFFFFFFF;
constexpr uint32_t kGanado = 0xD5F56270;  // the '70 Ganado that every player gets from the story: the first of the cars without a garage in every save

owned::List g_all;  // a big one; the script only

// The game's text of that number: a place's name has the place's, a car's has its item's.
std::string text(uint32_t key) {
    alignas(16) char t[256] = {};
    host::native(0x5649534554584C47ull, {key, reinterpret_cast<uint64_t>(t), sizeof(t)});  // VISE::_GET_TEXT_LABEL
    t[sizeof(t) - 1] = 0;
    return t;
}
std::string carName(uint32_t key) {
    static std::map<uint32_t, std::string> known;
    std::string& n = known[key];
    if (n.empty()) n = text(key);
    return n.empty() ? TR("Car") : n;
}
bool owns(uint32_t property) {
    for (const uint32_t who : {kOwner, kOther})
        if (static_cast<int>(host::native(0x0368842118780FA2ull, {calls::s32(who), property, 1})) > 0) return true;
    return false;
}
// Spaces for cars have the names slotid_vehicle_0, 1, 2 ... in every garage. -1: that is none.
int spaceOf(uint32_t slot) {
    static const std::map<uint32_t, int> spaces = [] {
        std::map<uint32_t, int> m;
        for (int i = 0; i < rules::kSpots; i++) m[rules::spotName(i)] = i;
        return m;
    }();
    const auto it = spaces.find(slot);
    return it == spaces.end() ? -1 : it->second;
}
// Whether that kind of vehicle goes in a car's space: the item's row says which slots it fits in. A boat fits there too, says the game, so it has to be
// a road vehicle as well.
bool fitsSpace(uint8_t* base, uint32_t key) {
    if (!vehicles::isRoad(key)) return false;
    static std::map<uint32_t, bool> known;
    if (const auto it = known.find(key); it != known.end()) return it->second;
    uint8_t *table = nullptr, *list = nullptr, *layout = nullptr, *slots = nullptr;
    uint16_t n = 0, count = 0;
    if (!copy(&table, base + kItems, 8) || !table || !copy(&list, table + 0x58, 8) || !copy(&n, table + 0x60, 2)) return false;
    int from = 0, to = n;  // in the order of the keys
    while (from < to) {
        const int mid = (from + to) / 2;
        uint32_t k = 0;
        if (!copy(&k, list + size_t(mid) * 0x68, 4)) return false;
        if (k == key) {
            if (!copy(&layout, list + size_t(mid) * 0x68 + 8, 8) || !layout || !copy(&slots, layout + 0x28, 8) || !copy(&count, layout + 0x30, 2)) return false;
            bool fits = false;
            for (int i = 0; i < count && !fits; i++) {
                uint32_t slot = 0;
                fits = copy(&slot, slots + size_t(i) * 4, 4) && slot == rules::spotName(0);
            }
            return known[key] = fits;
        }
        if (k < key) from = mid + 1;
        else to = mid;
    }
    return known[key] = false;
}

// The player's garages with spaces for cars. A row of the table is 0x90 bytes: the place, +8 its property, +0x58 its points, 0x40 each, a space's name first.
void garagesOf(uint8_t* base, View& out) {
    uint8_t* rows = nullptr;
    uint16_t n = 0;
    if (!copy(&rows, base + kPlaces, 8) || !copy(&n, base + kPlaces + 8, 2) || !rows || n > 500) return;
    for (int i = 0; i < n; i++) {
        uint8_t row[0x90];
        if (!copy(row, rows + size_t(i) * sizeof(row), sizeof(row))) continue;
        Garage g;
        g.item = at<uint32_t>(row + 8);
        if (!g.item || out.garage(g.item)) continue;  // home 5 has two places
        for (int k = 0; k < at<uint16_t>(row + 0x60); k++) {
            uint32_t name = 0;
            if (copy(&name, at<uint8_t*>(row + 0x58) + size_t(k) * 0x40, 4)) g.spaces = (std::max)(g.spaces, spaceOf(name) + 1);
        }
        static owned::Holder h;
        if (!g.spaces || !owns(g.item) || !owned::holderOf(base, g.item, h)) continue;
        const int lot = lots::byItem(g.item);
        g.name = lot >= 0 ? lots::kAll[lot].name : text(at<uint32_t>(row)), g.lot = lot >= 0;
        if (g.name.empty()) g.name = TR("Garage");
        out.garages.push_back(g);
    }
    const lots::Order order = settings::now().order;
    const auto rank = [&](const Garage& g) {
        const int lot = lots::byItem(g.item);
        return lot < 0 ? lots::kLots : static_cast<int>(std::find(order.lot, order.lot + lots::kLots, lot) - order.lot);
    };
    std::sort(out.garages.begin(), out.garages.end(), [&](const Garage& a, const Garage& b) { return rank(a) != rank(b) ? rank(a) < rank(b) : a.name < b.name; });
}

void write(uint8_t* item, int at, uint32_t v) { rows::copy(item + at, &v, 4); }
// Whether another vehicle is there by now, or that can't be told: the view is some frames old.
bool takenMeanwhile(uint8_t* base, Spot s, uint32_t number) {
    static std::vector<owned::Parked> all;
    return !owned::parked(base, all) || std::any_of(all.begin(), all.end(), [&](const owned::Parked& p) { return p.garage == s.garage && p.slot == rules::spotName(s.space) && p.number != number; });
}
const owned::Vehicle* byNumber(uint8_t* base, uint32_t number) { return owned::read(base, g_all) ? g_all.byNumber(number) : nullptr; }

}  // namespace

bool read(uint8_t* base, View& out) {
    out = {};
    static std::vector<owned::Parked> parked;
    if (!owned::read(base, g_all) || !owned::parked(base, parked)) return false;
    garagesOf(base, out);
    out.reserved = reserved::all();
    for (int i = 0; i < g_all.count; i++) {
        const owned::Vehicle& v = g_all.all[i];
        Car c;
        if (!v.look || !rows::copy(&c.number, v.item + 0x5C, 4) || !c.number || !fitsSpace(base, v.key)) continue;
        c.idLo = v.idLo, c.idHi = v.idHi, c.key = v.key, c.look = v.look, c.loose = v.loose, c.story = v.inUseBy == kStoryKeepsIt || (v.loose && v.key == kGanado), c.name = carName(v.key);
        const int space = spaceOf(v.slot);
        if (v.garage && !v.inUse() && space >= 0) c.garage = v.garage, c.space = space;
        car_file::Look look;
        if (looks::read(base, v.look, look))
            for (const char p : look.plate)
                if (p >= 0x20 && p < 0x7F) c.plate += p;
        while (!c.plate.empty() && c.plate.back() == ' ') c.plate.pop_back();
        out.cars.push_back(std::move(c));
    }
    for (const owned::Parked& p : parked) {
        const Spot s{p.garage, spaceOf(p.slot)};
        const int car = out.carAt(s.garage, s.space);
        if (s && !out.other(s) && !(car >= 0 && out.cars[car].number == p.number)) out.others.push_back(s);
    }
    return true;
}

bool kept(uint8_t* base, std::vector<Kept>& cars, std::vector<uint32_t>& others, std::vector<uint32_t>& known) {
    cars.clear(), others.clear(), known.clear();
    if (!owned::read(base, g_all)) return false;
    for (int i = 0; i < g_all.count; i++) {
        const owned::Vehicle& v = g_all.all[i];
        uint32_t number = 0;
        if (!rows::copy(&number, v.item + 0x5C, 4) || !number) continue;
        // A save without the mods loses the boats together with the cars: they can't tell whose list it is.
        if (!v.look || !fitsSpace(base, v.key)) { known.push_back(number); continue; }
        if (v.inUseBy == kStoryKeepsIt || (v.loose && v.key == kGanado)) { others.push_back(number); continue; }
        if (std::any_of(cars.begin(), cars.end(), [&](const Kept& c) { return c.number == number; })) continue;  // two with one number: the first counts
        const int space = v.garage && !v.inUse() ? spaceOf(v.slot) : -1;
        cars.push_back({number, v.key, v.look, space >= 0 ? v.garage : 0, space});
    }
    return true;
}
std::string nameOf(uint32_t key) { return carName(key); }
bool canBring(uint8_t* base, uint32_t key) {
    uint32_t price = 0;
    return fitsSpace(base, key) && listing::price(key, price);
}

bool carry(uint8_t* base, const Step& s) {
    if (s.to && takenMeanwhile(base, s.to, s.number)) return game::logf("space %d of %08X is taken", s.to.space + 1, s.to.garage), false;
    static owned::Holder h;
    const owned::Vehicle* v = byNumber(base, s.number);
    if (!v || !(s.to ? owned::holderOf(base, s.to.garage, h) : owned::holderOf(base, owned::In::loose, h))) return false;
    const owned::Vehicle was = *v;
    const uint32_t slot = s.to ? rules::spotName(s.to.space) : owned::freeSlot(owned::In::loose, h);
    if (!slot || !deal::move(was.inventory, was, h, slot)) return false;
    // Where it is, in its own words. Nothing else of it changes: an impounded one stays impounded.
    if ((v = byNumber(base, s.number)) != nullptr) write(v->item, 0x54, s.to ? slot : 0), write(v->item, 0x70, s.to.garage);
    return true;
}

bool carryAll(uint8_t* base, const View& was, const std::vector<Step>& steps) {
    size_t done = 0;
    while (done < steps.size() && carry(base, steps[done])) done++;
    if (done == steps.size()) return true;
    for (size_t i = done; i-- > 0;) {  // back where they were, the last one first
        const Car& c = was.cars[was.byNumber(steps[i].number)];
        carry(base, {c.number, Spot{c.garage, c.space}});
    }
    return game::logf("a car was not moved: step %d was refused", static_cast<int>(done) + 1), false;
}

bool bring(uint8_t* base, const Car& c, const car_file::Look& look, Spot to) {
    static owned::Holder h;
    static owned::Money money;
    uint32_t price = 0;
    const uint32_t slot = rules::spotName(to.space);
    if (!fitsSpace(base, c.key) || !listing::price(c.key, price)) return game::logf("%08X can't be restored: this game has no such car to give", c.key), false;
    if (takenMeanwhile(base, to, c.number)) return game::logf("space %d of %08X is taken", to.space + 1, to.garage), false;
    if (owned::exists(base, c.number)) return game::logf("%08X (%08X) is somewhere already, or that can't be told: not made again", c.key, c.number), false;
    if (!owned::holderOf(base, to.garage, h) || !owned::money(base, money)) return false;
    const uint32_t record = looks::make(base, look);  // first: a car without a look would be left over as a car that is none
    if (!record) return false;
    listing::setPriceOf(c.key, 0);
    const bool bought = deal::buy(kOwner, money, c.key, h, slot);
    listing::setPriceOf(c.key, price);
    if (!bought) return false;
    for (const ULONGLONG end = GetTickCount64() + 5000; GetTickCount64() < end; host::wait(0)) {
        if (!owned::read(base, g_all)) continue;
        for (int i = 0; i < g_all.count; i++) {
            const owned::Vehicle& v = g_all.all[i];
            if (v.key != c.key || v.slot != slot || v.look || v.amongUsed || v.loose) continue;
            const uint8_t one = 1;
            write(v.item, 0x44, 0), write(v.item, 0x54, slot), write(v.item, 0x58, 0), write(v.item, 0x5C, c.number), write(v.item, 0x68, record);
            write(v.item, 0x6C, 0x20), write(v.item, 0x70, to.garage), rows::copy(v.item + 0x80, &one, 1);
            return true;
        }
    }
    return game::logf("%08X was given but is not there", c.key), false;
}

}  // namespace garages
