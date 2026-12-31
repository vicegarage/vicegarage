#include "property.h"

#include <algorithm>
#include <cmath>
#include <atomic>
#include <cfloat>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <initializer_list>
#include <vector>

#include "bays.h"
#include "cars.h"
#include "game.h"
#include "host.h"
#include "words.h"
#include "listing.h"
#include "icons.h"
#include "impound.h"
#include "lost_cars.h"
#include "lots.h"
#include "names.h"
#include "family.h"
#include "favourites.h"
#include "menu.h"
#include "owned.h"
#include "pictures.h"
#include "property_rules.h"
#include "place.h"
#include "realty.h"
#include "reserved.h"
#include "rows.h"
#include "settings.h"

// How it works: the game knows its properties from three sorted tables (items, price bundles, awards) and a table of
// places that is read again with every save. We add a row for each of our lots to each, made from a garage the game has.
// What the realty app needs to sell them is in listing.cpp. An award hands a lot out for free. The places table is freed by the game, so ours is in it only while the game reads it.
// A car is stored in a slot of the garage's item. The two-car garage we copy has two, and cars fit in the game's 20 at most:
// the item gets a slot per bay of our largest lot, and the cars fit in those too.
namespace property {
namespace {

using namespace rows;
using lots::kAll;
using lots::kLots;
using lots::kTower;

constexpr uint32_t kLikeItem = 0x72254FB4, kLikeAward = 0xB6A273E0, kLikePlace = 0x05ED16A9;  // a two-car garage
constexpr uint32_t kSlotItem = 0x87D55CDE;  // the item with the slots, in ours and in the game's two-car garages
constexpr uint32_t kLikeZone = 0x06242333;  // the copied garage's map area
constexpr uint32_t kZoneArea = 0x7664F198, kTowerPlace = 0xE8E19F36;  // the own id of the tower's area, and the game's place that has that area already
static_assert(kAll[kTower].count == rules::kSpots);
constexpr int32_t kOwnerA = -1073741822, kOwnerB = -1073741821;  // what the two characters own

// inPlace: the global itself is {rows, count}. Otherwise it points at an object that holds them.
struct Table { const char* name; uint32_t global, rows, count, stride, like; uint32_t lots::Lot::*ours; int expect; bool inPlace; };
constexpr Table kTables[] = {{"items", 0xABB75A0, 0x58, 0x60, 0x68, kLikeItem, &lots::Lot::item, 27114, false},
                             {"price bundles", 0xABB9AA8, 0x18, 0x20, 0x40, kLikeItem, &lots::Lot::item, 26696, false},
                             {"awards", 0xABB81F8, 0x18, 0x20, 0x70, kLikeAward, &lots::Lot::award, 2388, false},
                             {"places", 0x7BD5BE8, 0, 8, 0x90, kLikePlace, &lots::Lot::place, 27, true}};
constexpr int kItems = 0, kPrices = 1, kPlaces = 3;
constexpr uint32_t kList = 0x7BD5A40, kListStride = 0x40;  // the property list the game builds: {rows, u16 count}

// Where the game builds that list and frees the places, with checksums of the code's first bytes.
struct Hook { uint32_t at; size_t len; uint64_t sum; };
constexpr Hook kBuildList{0x1EC5750, 12, 0x045AA609D2BDB0DEull}, kFreePlaces{0x2B214B0, 9, 0x1C9765A5486CD103ull};
constexpr uint32_t kExitPlaces = 0x2ABFE80;
// Where it makes the player's things from a save, and drops those its tables don't have.
constexpr Hook kLoadItems{0x2887580, 13, 0xDB02575D96E67F49ull};
// Where it looks up a garage's place, lists the free spots, picks a spot for a car, and notes a spot as taken.
constexpr Hook kFindPlace{0x2B219D0, 12, 0x28D56ED1F636C033ull}, kFreeSpots{0x2B21DA0, 12, 0x045AA609D2BDB0DEull},
    kPickSpot{0x2B22FA0, 12, 0x045AA609D2BDB0DEull}, kNoteTaken{0x2B231F0, 12, 0xDA89586B4CCC3501ull};
constexpr uint32_t kIsNearest = 0x2B24190;  // its callback that keeps the nearest free spot
constexpr Hook kNearest{0x2B23FC0, 15, 0x171C316FB64DDCAAull};  // where it looks for that spot in all garages
// Where it says that a character came into a place's area, or left it.
constexpr Hook kEnter{0x2B04760, 12, 0x045AA609D2BDB0DEull}, kLeave{0x2B05CB0, 12, 0x045AA609D2BDB0DEull};
// Where it works out which places of one of its car parks get a car: when it loads the car park and again later.
constexpr Hook kFill{0x4EA2E10, 12, 0x0ED301F8B353E546ull};
// Where it takes one of its few setups for making a saved car, and what makes a setup. 0xA4A03C0: room, +4 how many, +8 the list.
constexpr Hook kSetup{0x32E8450, 12, 0x11E3366BCBE0F368ull};
constexpr Hook kMakeSetup{0x32E5EE0, 12, 0x76EE776A51C8D769ull}, kGameMemory{0x4D9C140, 12, 0x5E48B5957A7D6054ull};  // called, not hooked
constexpr uint32_t kSetups = 0xA4A03C0;
// Where it makes the room for all registered cars, of both characters and the ones in use. Its size is in the game's table of sizes: 40.
constexpr Hook kMakeCarRoom{0x5D19040, 12, 0xA2FF9985F8913E36ull};
constexpr uint32_t kSizes = 0xABBEEF0, kCarRoom = 0x7ED5610, kCarRoomName = 0xC5CAFB2C;
constexpr Hook kTakeOff{0x25F330, 14, 0x91572CA328BBDECDull};  // called, not hooked

uint8_t* g_base;
uint8_t* g_rows[4];      // our longer tables
uint8_t* g_placesWere;   // the places as they were before ours went in
uint8_t* g_placesOwn;    // and as we made them then: what is left of ours when another mod that put its own on top takes those off
uint16_t g_placesWereN[2];
std::atomic<bool> g_ready{false}, g_hooked{false}, g_off{false};  // off: the player has to know, as cars can be lost
std::atomic<int> g_loads{0};
constexpr uint32_t kBuild = 1794606036;  // game 1.0.2.1
std::atomic<bool> g_stop{false};  // the loader has stopped the mod
HANDLE g_keeper = nullptr;        // the thread that keeps our rows in

uint8_t* holder(const Table& t) {
    uint8_t* h = g_base + t.global;
    return t.inPlace || copy(&h, h, 8) ? h : nullptr;
}
bool ours(int i) {
    uint8_t *h = holder(kTables[i]), *rows = nullptr;
    return g_rows[i] && h && copy(&rows, h + kTables[i].rows, 8) && rows == g_rows[i];
}

// Our keys instead of the copied garage's, also in the one-entry lists the row points to (copied, so the original stays).
void rekey(uint8_t* row, uint32_t stride, const lots::Lot& lot) {
    const rules::Swap keys[] = {{kLikeItem, lot.item}, {kLikeAward, lot.award}, {kLikePlace, lot.place}, {listing::kLikeItem, lot.item}, {listing::kLikePlace, lot.place}};
    constexpr int kKeys = sizeof(keys) / sizeof(keys[0]);
    rules::swapKeys(row, stride, keys, kKeys);
    for (uint32_t o = 8; o + 16 <= stride; o += 8) {
        const uint64_t p = at<uint64_t>(row + o);
        if (p < 0x10000 || (p & 7) || at<uint32_t>(row + o + 8) != 0x00010001) continue;
        uint8_t* c = memory(0x1000);
        if (!c) continue;
        if (copy(c, reinterpret_cast<void*>(p), 0x80) && rules::swapKeys(c, 0x10, keys, kKeys)) at<uint64_t>(row + o) = reinterpret_cast<uint64_t>(c);
        else release(c);
    }
}

// Our own parking points: the lot's spaces in place of the copied garage's spots, and its other points (the sign, the
// entrance) moved along. A point is 0x40 bytes: name, area, +0x10 x y z x, +0x20 heading in radians, +0x24 kind.
// The game puts the stored cars there while the player is in the place's zone, so that becomes the lot's too.
bool parkAt(uint8_t* row, const lots::Lot& lot) {
    const uint16_t c = at<uint16_t>(row + 0x60);
    uint8_t old[16 * 0x40];
    if (!c || c > 16 || !copy(old, reinterpret_cast<void*>(at<uint64_t>(row + 0x58)), size_t(c) * 0x40)) return false;
    const uint8_t* spot = nullptr;
    for (int i = 0; i < c; i++)
        if (at<uint32_t>(old + i * 0x40) == rules::spotName(0)) spot = old + i * 0x40;
    uint8_t zone[0x10];
    const rules::Swap toLot{kLikeZone, lot.area};
    if (!spot || at<uint16_t>(row + 0x50) != 1 || !copy(zone, at<void*>(row + 0x48), sizeof(zone)) || rules::swapKeys(zone, sizeof(zone), &toLot, 1) != 1) return false;
    uint8_t* points = memory(size_t(lot.count + c) * 0x40 + sizeof(zone));
    if (!points) return false;
    uint8_t* zoneAt = points + size_t(lot.count + c) * 0x40;
    memcpy(zoneAt, zone, sizeof(zone));
    at<void*>(row + 0x48) = zoneAt;
    const Bay* bays = lot.bays;
    auto put = [](uint8_t* p, float x, float y, float z) {
        at<float>(p + 0x10) = at<float>(p + 0x1C) = x;
        at<float>(p + 0x14) = y;
        at<float>(p + 0x18) = z;
    };
    const bool noseIn = settings::now().noseIn != 0;
    float was[3];
    memcpy(was, spot + 0x10, sizeof(was));
    int n = 0;
    for (int i = 0; i < lot.count; i++) {
        uint8_t* p = points + 0x40 * n++;
        memcpy(p, spot, 0x40);
        at<uint32_t>(p) = rules::spotName(i);
        put(p, bays[i].x, bays[i].y, bays[i].z);
        at<float>(p + 0x20) = lots::heading(bays[i].heading, noseIn) * 0.01745329252f;
    }
    for (int i = 0; i < c; i++) {
        uint8_t* o = old + i * 0x40;
        bool isSpot = false;
        for (int s = 0; s < rules::kSpots; s++) isSpot |= at<uint32_t>(o) == rules::spotName(s);
        if (isSpot) continue;
        uint8_t* p = points + 0x40 * n++;
        memcpy(p, o, 0x40);
        const float x = at<float>(o + 0x10), y = at<float>(o + 0x14), z = at<float>(o + 0x18);
        if (x != 0 || y != 0) put(p, x - was[0] + bays[0].x, y - was[1] + bays[0].y, z - was[2] + bays[0].z);
    }
    at<uint64_t>(row + 0x58) = reinterpret_cast<uint64_t>(points);
    at<uint32_t>(row + 0x60) = static_cast<uint32_t>(n | n << 16);
    if (uint32_t* picture = pictures::nameOf(static_cast<int>(&lot - kAll))) at<void*>(row + 0x18) = picture, at<uint32_t>(row + 0x20) = 0x00010001;
    return true;
}

// A slot per bay. An item's row points to its layout: the slots it has at +0x18 {name, 1, -1}, the slots it fits in at +0x28.
// The price table has the first list once more, {hash, name, 0, 1, 0...} in the order of the hash; only its order matters here.
struct Slot { uint32_t name, one, any; };
struct PriceSlot { uint32_t hash, name, zero, one, rest[4]; };
struct List { void* at; uint16_t count, room; };

void setList(uint8_t* where, void* list, int n) { publish(where, where + 8, list, n); }

bool layoutSlots(uint8_t* layout) {
    List l;
    if (!copy(&l, layout + 0x18, sizeof(l)) || !l.count) return false;
    if (l.count > rules::kMostSlots) return false;
    auto* slots = reinterpret_cast<Slot*>(memory((l.count + size_t(rules::kSpots)) * sizeof(Slot)));
    if (!slots) return false;
    if (!copy(slots, l.at, l.count * sizeof(Slot))) return release(slots), false;
    // What is there stays, also what is not ours: ViceGarageBoats' berths, when it came first.
    int n = l.count, missing[rules::kSpots];
    std::vector<uint32_t> names(l.count);
    for (int i = 0; i < n; i++) names[i] = slots[i].name;
    const int more = rules::missingSlots(names.data(), n, missing);
    if (!more) return release(slots), true;
    for (int i = 0; i < more; i++) slots[n++] = {rules::spotName(missing[i]), 1, 0xFFFFFFFF};
    std::sort(slots, slots + n, [](const Slot& a, const Slot& b) { return a.name < b.name; });
    setList(layout + 0x18, slots, n);
    return true;
}

bool priceSlots(uint8_t* row) {
    uint32_t had;  // 2, or more when another mod came first
    if (!copy(&had, at<uint8_t*>(row + 0x20) + 0x10, 4) || had < 2 || had > static_cast<uint32_t>(rules::kMostSlots)) return false;
    uint8_t* entry = memory(0x30 + (had + size_t(rules::kSpots)) * sizeof(PriceSlot));
    if (!entry) return false;
    List l;
    auto* slots = reinterpret_cast<PriceSlot*>(entry + 0x30);
    if (!copy(entry, at<void*>(row + 0x20), 0x30) || at<uint32_t>(entry) != kSlotItem || !copy(&l.at, entry + 0x18, 8)) return release(entry), false;
    if (at<uint32_t>(entry + 0x10) != had || !copy(slots, l.at, had * sizeof(PriceSlot))) return release(entry), false;
    int n = static_cast<int>(had), missing[rules::kSpots];
    std::vector<uint32_t> names(had);
    for (int i = 0; i < n; i++) names[i] = slots[i].name;
    const int more = rules::missingSlots(names.data(), n, missing);
    if (!more) return release(entry), true;
    for (int i = 0; i < more; i++) slots[n++] = {rules::spotName(missing[i]) ^ kSlotItem, rules::spotName(missing[i]), 0, 1, {}};
    std::sort(slots, slots + n, [](const PriceSlot& a, const PriceSlot& b) { return a.hash < b.hash; });
    at<uint32_t>(entry + 0x10) = at<uint32_t>(entry + 0x14) = static_cast<uint32_t>(n);
    at<void*>(entry + 0x18) = slots;
    at<void*>(row + 0x20) = entry;
    return true;
}

int g_cars;  // layouts of cars that fit our slots
// Another mod's garages can have given the cars many more slots than the game's 20 (B-091): theirs stay, ours come in between.
const char* carSlots(const uint8_t* rows, int n, uint32_t stride) {
    std::vector<uint8_t*> layouts;
    for (int i = 0; i < n; i++) layouts.push_back(*reinterpret_cast<uint8_t* const*>(rows + size_t(i) * stride + 8));
    std::sort(layouts.begin(), layouts.end());
    layouts.erase(std::unique(layouts.begin(), layouts.end()), layouts.end());
    struct More { uint8_t* layout; size_t from; int count; };
    std::vector<More> more;
    std::vector<uint32_t> all, fits, with;
    g_cars = 0;
    for (uint8_t* layout : layouts) {
        List l;
        if (!layout || !copy(&l, layout + 0x28, sizeof(l)) || l.count < rules::kGameSlots || l.count > rules::kMostSlots) continue;
        fits.resize(l.count), with.resize(l.count + size_t(rules::kSpots));
        if (!copy(fits.data(), l.at, l.count * size_t(4)) || !rules::fitsCars(fits.data(), l.count)) continue;
        g_cars++;
        if (const int m = rules::addSlots(fits.data(), l.count, with.data())) more.push_back({layout, all.size(), m}), all.insert(all.end(), with.begin(), with.begin() + m);
    }
    if (!g_cars) return "no car in it has the game's 20 slots";
    if (more.empty()) return nullptr;  // done before: a hot reload
    auto* out = reinterpret_cast<uint32_t*>(memory(all.size() * 4));
    if (!out) return "no memory";
    memcpy(out, all.data(), all.size() * 4);
    for (const More& m : more) setList(m.layout + 0x28, out + m.from, m.count);
    return nullptr;
}

// Another mod that adds garages can put its own, shorter list of slots back when both start at the same moment.
void slotsStill(int i, uint8_t* rows, int n, uint32_t stride) {
    const int g = i == kItems || i == kPrices ? rules::find(rows, n, stride, kSlotItem, kSlotItem).src : -1;
    if (g >= 0) i == kPrices ? priceSlots(rows + size_t(g) * stride) : layoutSlots(at<uint8_t*>(rows + size_t(g) * stride + 8));
}

// Null: done. Otherwise what is not as expected.
const char* moreSlots(int i, uint8_t* rows, int n, uint32_t stride) {
    const int g = rules::find(rows, n, stride, kSlotItem, kSlotItem).src;
    if (g < 0) return "without the slots of a two-car garage";
    uint8_t* row = rows + size_t(g) * stride;
    if (!(i == kPrices ? priceSlots(row) : layoutSlots(at<uint8_t*>(row + 8)))) return "the slots of a two-car garage are not as expected";
    return i == kPrices ? nullptr : carSlots(rows, n, stride);
}

rules::Settled g_settled[kPlaces];  // only the thread that keeps our rows in asks these
const char* g_why[4];               // why our rows are not in a table
int g_count[4];                     // and how long it was then

// Both the thread that keeps our rows in and the game's own add them.
SRWLOCK g_addLock = SRWLOCK_INIT;
struct AddLock {
    AddLock() { AcquireSRWLockExclusive(&g_addLock); }
    ~AddLock() { ReleaseSRWLockExclusive(&g_addLock); }
};

// True when our rows are in the table, now or already. sure: the table is whole, so there is nothing to wait for.
bool add(int i, bool sure = false) {
    const Table& t = kTables[i];
    uint8_t *h = holder(t), *rows = nullptr;
    uint16_t n[2] = {};
    const ULONGLONG now = GetTickCount64();
    const auto no = [&](const char* why) {
        g_why[i] = why, g_count[i] = n[0];
        if (i < kPlaces) g_settled[i].refused(now);
        return false;
    };
    if (!h || !copy(&rows, h + t.rows, 8) || !copy(n, h + t.count, 4) || !rows || !n[0]) return g_why[i] = "not loaded", g_count[i] = 0, false;
    if (n[0] > 0xFFFF - kLots) return no("full");
    // The places are whole when the game comes to read them, the only time we are asked for those.
    if (i < kPlaces && !sure && !g_settled[i].ask(now, reinterpret_cast<uint64_t>(rows), n[0], t.expect)) {
        if (n[0] < t.expect) g_why[i] = "shorter than the game's own", g_count[i] = n[0];
        else if (!g_why[i] || g_count[i] != n[0]) g_why[i] = "still changing", g_count[i] = n[0];
        return false;
    }
    const size_t bytes = size_t(n[0]) * t.stride;
    uint8_t* a = memory(bytes + kLots * size_t(t.stride));
    if (!a) return no("no memory");
    if (!copy(a, rows, bytes)) return release(a), no("not readable");
    // Some of ours can be in already: an older copy of the mod put them there, before a hot reload.
    int there = 0;
    rules::Place p;
    for (const lots::Lot& lot : kAll) there += (p = rules::find(a, n[0], t.stride, t.like, lot.*t.ours)).present;
    const bool tower = rules::find(a, n[0], t.stride, t.like, kAll[kTower].*t.ours).present;
    if (there == kLots) return release(a), slotsStill(i, rows, n[0], t.stride), g_rows[i] = rows, true;  // or another mod made the table longer still
    if (!p.sorted || p.src < 0 || n[0] < t.expect)  // still loading, or not the table we know
        return release(a), no(!p.sorted ? "not in order" : p.src < 0 ? "without the garage ours is made from" : "shorter than the game's own");

    if ((i == kItems || i == kPrices) && !tower)
        if (const char* why = moreSlots(i, a, n[0], t.stride)) return release(a), no(why);
    uint8_t like[0x90], shown[0x90], row[0x90];
    memcpy(like, a + size_t(p.src) * t.stride, t.stride);
    if (t.inPlace) {  // what the realty app shows of a place, from a garage it sells
        const int from = rules::find(a, n[0], t.stride, listing::kLikePlace, listing::kLikePlace).src;
        if (from < 0) return release(a), no("without the garage on sale ours is made from");
        memcpy(shown, a + size_t(from) * t.stride, t.stride);
        memcpy(like + 0x10, shown + 0x10, 0x38);
    }
    int m = n[0];
    for (const lots::Lot& lot : kAll) {
        const rules::Place q = rules::find(a, m, t.stride, t.like, lot.*t.ours);
        if (q.present) continue;
        memcpy(row, like, t.stride);
        rekey(row, t.stride, lot);
        if (t.inPlace) at<uint32_t>(row + 0x38) = at<uint32_t>(row + 0x3C) = lot.region;
        if (t.inPlace && !parkAt(row, lot)) return release(a), no("its garage is not as expected");
        rules::insert(a, m, t.stride, q.at, row);
        m++;
    }
    if (t.inPlace) {
        g_placesWere = rows, g_placesOwn = a;
        memcpy(g_placesWereN, n, 4);
    }
    g_rows[i] = a;
    publish(h + t.rows, h + t.count, a, m);
    if (n[0] != t.expect) game::logf("the game's table of %s has %d rows instead of %d, so another mod changed it; our lots were added to it", t.name, n[0], t.expect);
    return true;
}

// The game's own places back, so it only ever frees its own memory.
void takePlacesOut() {
    const AddLock lock;
    uint8_t *h = g_base + kTables[kPlaces].global, *rows = nullptr;
    if (!g_placesWere || !copy(&rows, h, 8) || (rows != g_rows[kPlaces] && rows != g_placesOwn)) return;
    LONG n;
    memcpy(&n, g_placesWereN, 4);
    InterlockedExchange(&at<LONG>(h + 8), n);  // the shorter count first
    InterlockedExchange64(&at<LONG64>(h), reinterpret_cast<LONG64>(g_placesWere));
    g_placesWere = nullptr;
}

// Another mod that stops, as ViceGarageBoats when it is loaded anew, puts the game's own places back, and ours are gone with its: then the lots' spaces no
// longer count, until a save is loaded (B-008). So the script looks now and then. Never while the game is without its places.
std::atomic<bool> g_placesFreed{false};
void freePlaces() {
    {
        const AddLock lock;
        g_placesFreed = true;
    }
    takePlacesOut();
}
void keepPlaces() {
    static ULONGLONG next = 0;
    if (const ULONGLONG now = GetTickCount64(); now < next || g_placesFreed || ours(kPlaces)) return;
    else next = now + 100;
    const AddLock lock;
    uint16_t before = 0, after = 0;
    const uint8_t* n = g_base + kTables[kPlaces].global + 8;
    if (g_placesFreed || !copy(&before, n, 2) || !add(kPlaces) || !copy(&after, n, 2)) return;
    if (after != before) game::logf("another mod took our places out: they are in again, %d rows instead of %d", after, before);
}

using Fn = void* (*)(void*, void*, void*, void*);
Fn o_build, o_free, o_exit;
void* hkBuild(void* a, void* b, void* c, void* d) {
    uint16_t before = 0, after = 0;
    copy(&before, g_base + kList + 8, 2);
    const auto places = [] {
        const AddLock lock;
        g_placesFreed = false;
        if (!ours(kPlaces)) add(kPlaces);
    };
    places();
    void* r = o_build(a, b, c, d);
    places();  // another mod behind ours has just put its places in: the table with both is ours too
    copy(&after, g_base + kList + 8, 2);
    if (before != after) g_loads++;
    return r;
}
// The lots have to be in before the game reads a save, whatever else the PC is busy with: it drops a garage it does not know, with its cars.
// So this hook goes in first of all, from the mod's start, and does not need the others: those are put in one by one on a thread of its own,
// and a save was once read before they were all there (2026-12-23: the tower gone, its cars without a garage).
std::atomic<bool> g_noHooks{false};  // the others could not be put in: the garage is off
Fn o_load;
void* hkLoad(void* a, void* b, void* c, void* d) {
    if (!g_noHooks && !g_stop) {
        const AddLock lock;
        bool late = false, all = true;
        for (int i = 0; i < kPlaces; i++)
            if (!ours(i)) late = true, all &= add(i, true);
        static int said = -1;  // it comes by several times for one save
        if (const int what = !all ? 2 : late; what != said) said = what, game::logf(!all ? "a save is read without our garages" : late ? "our garages went in just before the save was read" : "our garages were in before the save was read");
    }
    return o_load(a, b, c, d);
}
void* hkFree(void* a, void* b, void* c, void* d) { freePlaces(); g_loads++; return o_free(a, b, c, d); }
void* hkExit(void* a, void* b, void* c, void* d) { freePlaces(); return o_exit(a, b, c, d); }

// The game lists a garage's free spots, and its taken ones, with room for 15 each, and writes past the end when there are
// more. So it goes through ours 15 at a time: meanwhile, on this thread only, the place it looks up has just those spots.
struct Part {
    alignas(16) uint8_t place[0x88];  // what the lookup returns: the row without its key
    uint32_t id;
    const uint8_t* points;
    int count;
};
thread_local Part* t_part;
constexpr int kPoints = 0x50, kPointCount = 0x58;

using FindPlace = uint8_t* (*)(uint32_t id);
using FreeSpots = void (*)(uint32_t id, uint32_t a, uint32_t b, void* each);
using PickSpot = uint32_t (*)(uint32_t id, uint32_t forCar, void* out);
using NoteTaken = uint32_t (*)(void* list, void* a, uint8_t* car);
FindPlace o_find;
FreeSpots o_spots;
PickSpot o_pick;
NoteTaken o_taken;

uint8_t* hkFind(uint32_t id) { return t_part && t_part->id == id ? t_part->place : o_find(id); }

// f() once per part; false when f stopped it. Other garages, and calls from within a part, go through as they are.
template <class F> bool eachPart(uint32_t id, int most, F f) {
    uint8_t* place = !t_part && lots::byItem(id) >= 0 ? o_find(id) : nullptr;
    if (!place || at<uint16_t>(place + kPointCount) <= most) return f();
    Part part;
    memcpy(part.place, place, sizeof(part.place));
    part.id = id;
    const uint8_t* points = at<const uint8_t*>(place + kPoints);
    const bool all = rules::inParts(at<uint16_t>(place + kPointCount), most, [&](int first, int n) {
        part.points = at<const uint8_t*>(part.place + kPoints) = points + size_t(first) * 0x40;
        part.count = at<uint16_t>(part.place + kPointCount) = static_cast<uint16_t>(n);
        t_part = &part;
        const bool more = f();
        t_part = nullptr;
        return more;
    });
    return all;
}

// The game's callback: code, and what it belongs to (none: the spot is the first argument). It returns false to stop.
struct Each { void* self; void* code; void* rest[2]; };
struct Relay { Each* to; bool one, stopped, win; };  // win: our spot beats every other garage's, however far
uint32_t relay(Relay* r, void* spot) {
    uint32_t more = 0;
    auto show = [&] {
        more = r->to->self ? reinterpret_cast<uint32_t (*)(void*, void*)>(r->to->code)(r->to->self, spot)
                           : reinterpret_cast<uint32_t (*)(void*)>(r->to->code)(spot);
    };
    if (r->one && r->win && r->to->self) rules::winNearest(at<float*>(static_cast<uint8_t*>(r->to->self) + 8), show);
    else show();
    if (r->one || !(more & 0xFF)) r->stopped = true;
    return more;
}

// Which of our lots the car goes to that is being put away: the first in the order with room (lot_rules.h).
std::atomic<bool> g_owned[kLots];  // the script keeps these up to date
std::atomic<uint64_t> g_stored[kLots];  // when a lot last got a car since the player came near it, 0: not
thread_local int t_from = -1;       // the lot the ordered car comes from, during the search for a spot
thread_local int t_to = -1;         // and where that search sends the other one
std::atomic<int> g_drivenFrom{-1};  // the lot whose car the player drives out just now, -1: none (Taken)
#ifdef VG_TEST_FULL  // for testing only: a bit per lot that counts as full, also when the ordered car leaves a space there
constexpr int kTestFull = VG_TEST_FULL;
#else
constexpr int kTestFull = 0;
#endif
bool hasRoom(int lot, uint32_t a, uint32_t b, const Each& like) {
    if (kTestFull >> lot & 1) return false;
    bool found = false;
    eachPart(kAll[lot].item, rules::kRoom, [&] {
        Each mine = like;
        mine.self = &found;
        mine.code = reinterpret_cast<void*>(+[](bool* any, void*) -> uint32_t { *any = true; return 0; });
        o_spots(kAll[lot].item, a, b, &mine);
        return !found;
    });
    return found;
}
int whereTo(uint32_t a, uint32_t b, const Each& like) {
    bool owned[kLots];
    int room[kLots];
    for (int i = 0; i < kLots; i++) owned[i] = g_owned[i], room[i] = owned[i] && i != t_from && hasRoom(i, a, b, like);
    const lots::Order order = settings::now().order;
    return t_from < 0 || (kTestFull >> t_from & 1) ? lots::chooseLot(order, owned, room) : lots::putAway(order, owned, room, t_from, g_drivenFrom == t_from);
}

void hkSpots(uint32_t id, uint32_t a, uint32_t b, void* each) {
    // To put a car away the game looks for the free spot nearest to it. Of our lots only the one it should go to shows a spot,
    // its first one, so that a lot fills in order, and that one wins from the other garages. When the game counts the free spots
    // it sees them all.
    // With "nearest garage" in the menu (settings: nearest) every lot of ours with room shows its first free spot and nothing wins by
    // force: the game keeps the nearest one, ours or its own, as without the mod. The lot the ordered car comes from shows none.
    const int lot = t_part ? -1 : lots::byItem(id);
    const bool nearest = settings::now().nearest != 0;
    Relay r{static_cast<Each*>(each), lot >= 0 && static_cast<Each*>(each)->code == g_base + kIsNearest, false, !nearest};
    if (r.one && nearest && (lot == t_from || !g_owned[lot])) return;
    if (r.one && !nearest && (t_to = whereTo(a, b, *r.to)) != lot) return;
    eachPart(id, r.one ? 1 : rules::kRoom, [&] {
        Each mine = *r.to;
        mine.self = &r;
        mine.code = reinterpret_cast<void*>(&relay);
        o_spots(id, a, b, &mine);
        return !r.stopped;
    });
}
// When a car is ordered, the garage it comes from is left out of the search, and only without a free spot elsewhere does the car
// put away get the ordered one's spot. From one of our lots it goes to a better lot with room, or else the two change places.
using Nearest = uint32_t (*)(const float* from, uint32_t* garage, void* spot, const uint32_t* leftOut, uint32_t n);
Nearest o_nearest;
uint32_t hkNearest(const float* from, uint32_t* garage, void* spot, const uint32_t* leftOut, uint32_t n) {
    t_from = t_to = -1;
    for (int i = 0; i < kLots; i++)
        if (rules::holds(leftOut, n, kAll[i].place, 1)) t_from = i;  // by their places
    const int ordered = t_from;
    uint32_t found = o_nearest(from, garage, spot, leftOut, n);
    const int to = t_to;
    t_from = t_to = -1;
    // Our lots first: no better lot of ours had room, so the two cars change places. Nearest garage: the game's own answer stands.
    if (ordered >= 0 && !settings::now().nearest && (to < 0 || to == ordered)) *garage = 0, found = 0;
    const int went = found & 0xFF ? lots::byPlace(*garage) : ordered;  // where the game really puts it, -1: a garage of its own
    if (went >= 0) g_stored[went] = GetTickCount64();
    static std::atomic<int> said{-99};
    const int now = ordered * 10 + went;
    if (said.exchange(now) != now) {
        if (ordered >= 0 && !(found & 0xFF)) game::logf("the car put away takes the ordered one's space in the lot by home %d", kAll[ordered].home);
        else if (went >= 0) game::logf("cars put away now go to the lot by home %d", kAll[went].home);
        else game::logf("cars put away now go to a garage of the game's own");
    }
    return found;
}
uint32_t hkPick(uint32_t id, uint32_t forCar, void* out) {
    uint32_t found = 0;
    if (!(forCar & 0xFF)) return o_pick(id, forCar, out);  // where to walk in: no list
    eachPart(id, rules::kRoom, [&] { return !((found = o_pick(id, forCar, out)) & 0xFF); });
    return found;
}
uint32_t hkTaken(void* list, void* a, uint8_t* car) {  // the car's spot is at +0x0C; only this part's go in the list
    if (t_part) {
        bool here = false;
        for (int i = 0; i < t_part->count; i++) here |= *reinterpret_cast<const uint32_t*>(t_part->points + i * 0x40) == at<uint32_t>(car + 0x0C);
        if (!here) return 1;
    }
    return o_taken(list, a, car);
}

// The game's scripts put the stored cars out when they hear that the player came into the garage's place. An area speaks for
// one place only, and the tower's is taken by the game's own garage up top (the player's home 5 has it). The game sets up one garage
// at a time: told for both, it filled the one it heard of first and left ours empty (issue #4). So what is said for that place goes to
// one of the two, by the player's height (lots::upTop): ours while they are down at its car park or in the street, the game's own up
// at its garage, and when they change floors the one left behind hears that they left and the other that they came. The other lots
// have no area on the map, so the script says it for them (atLots).
using Moved = void (*)(uint32_t place, uint32_t kind, uint32_t who, uint32_t area);
Moved o_enter, o_leave;
// Kinds of coming in: near the place (the stored cars are put out then), onto the property, to its parking spots (a stored car that
// is driven away from those becomes the car in use, and the one before is put away), and into its garage.
constexpr uint32_t kNear = 0xE180731F, kOnProperty = 0xA7BCE98F, kAtSpots = 0xC604915F, kInGarage = 0x216993EA;
struct Arrival { uint32_t kind, who, area; bool in; int load; };  // load: g_loads when the game said it
Arrival g_arrivals[] = {{kNear}, {kOnProperty}, {kAtSpots}, {kInGarage}};  // what the game said for the tower's place, in that order
std::atomic<bool> g_upTop{false};
SRWLOCK g_towerLock = SRWLOCK_INIT;
bool sharedTower() { return ours(kPlaces) && g_owned[kTower]; }  // without ours there it all stays the game's own
uint32_t towerGarage() { return sharedTower() && !g_upTop ? kAll[kTower].place : kTowerPlace; }
void tell(Moved f, uint32_t place, uint32_t kind, uint32_t who, uint32_t area) {
    if (place != kTowerPlace) {
        f(place, kind, who, area);
        if (area == kZoneArea && ours(kPlaces) && place != kAll[kTower].place) f(kAll[kTower].place, kind, who, area);
        return;
    }
    AcquireSRWLockExclusive(&g_towerLock);
    for (Arrival& a : g_arrivals)
        if (a.kind == kind) a = {kind, who, area, f == o_enter, g_loads};
    const uint32_t to = towerGarage();
    ReleaseSRWLockExclusive(&g_towerLock);
    f(to, kind, who, area);
}
// The player went up to the game's own garage at the tower, or came down from it.
void changeFloors(bool up) {
    if (up == g_upTop) return;
    AcquireSRWLockExclusive(&g_towerLock);
    const uint32_t from = towerGarage();
    g_upTop = up;
    const uint32_t to = towerGarage();
    Arrival in[4];
    memcpy(in, g_arrivals, sizeof(in));
    ReleaseSRWLockExclusive(&g_towerLock);
    if (from == to) return;
    for (int i = 3; i >= 0; i--)
        if (in[i].in) o_leave(from, in[i].kind, in[i].who, in[i].area);
    for (const Arrival& a : in)
        if (a.in) o_enter(to, a.kind, a.who, a.area);
    game::logf("the player went %s: the tower's arrivals go to %s", up ? "up to the game's own garage at the tower" : "down from the game's own garage at the tower", up ? "that one" : "ours");
}
// A save was loaded: what was said before that. The script gets here late: the game may have said already that the player, who stands in the garage up top
// in the save, came in. With that forgotten too, our cars were not put out when they went straight down (issue #13).
void forgetTower() {
    AcquireSRWLockExclusive(&g_towerLock);
    for (Arrival& a : g_arrivals) a.in = a.in && a.load == g_loads;
    ReleaseSRWLockExclusive(&g_towerLock);
}
constexpr uint32_t kGarageArea = 0x6622AA8C;  // the copied garage's inside, which our parking points still name
std::atomic<uint32_t> g_who{0};      // the character played, as the game last said for any place. 0: it has not said yet
std::atomic<uint32_t> g_visitor{0};  // the character near the tower, 0 for nobody. Not by its area: some bays lie outside it
// The game keeps one garage at a time filled with its cars, and each of our lots is near the home it comes with, which has a garage of its
// own (100 m from the lots of homes 2 and 3, 20 m at The Y). Told of both, it filled the one it heard of first and left the other empty. So
// it is told of one: that nearest to the player, if it has cars (lots::oursFirst, AtLots). The game's own is held back meanwhile: it does
// not hear that the player is near it. This is what the game says for its own places. busy: at its spaces or inside.
struct Neighbour { uint32_t place, who, area; bool near_, held, atSpots, inside; };
Neighbour g_neighbours[8];
bool g_oursTold = false;  // the game goes by one of our lots now
SRWLOCK g_neighbourLock = SRWLOCK_INIT;
bool gamesOwn(uint32_t place) { return place != kTowerPlace && place >> 16 != 0x7647; }  // not one of ours, or of ViceGarageBoats
bool noteNeighbour(uint32_t place, uint32_t kind, uint32_t who, uint32_t area, bool in) {  // false: the game is not to hear it now
    if (!gamesOwn(place)) return true;
    bool pass = true;
    AcquireSRWLockExclusive(&g_neighbourLock);
    Neighbour *it = nullptr, *spare = nullptr;
    for (Neighbour& g : g_neighbours) {
        if (g.place == place) it = &g;
        else if (!g.near_ && !g.atSpots && !g.inside) spare = &g;
    }
    if (!it && in && spare) *spare = {place}, it = spare;
    if (it && kind == kNear) {
        pass = in ? !g_oursTold : !it->held;
        it->near_ = in, it->held = in && !pass, it->who = who, it->area = area;
    }
    if (it && kind == kAtSpots) it->atSpots = in;
    if (it && kind == kInGarage) it->inside = in;
    ReleaseSRWLockExclusive(&g_neighbourLock);
    return pass;
}
int neighbours(Neighbour (&out)[8]) {  // those the player is near
    int n = 0;
    AcquireSRWLockShared(&g_neighbourLock);
    for (const Neighbour& g : g_neighbours)
        if (g.near_) out[n++] = g;
    ReleaseSRWLockShared(&g_neighbourLock);
    return n;
}
void holdNeighbours(bool hold) {
    Neighbour change[8];
    int n = 0;
    AcquireSRWLockExclusive(&g_neighbourLock);
    g_oursTold = hold;
    for (Neighbour& g : g_neighbours)
        if (g.near_ && g.held != hold) g.held = hold, change[n++] = g;
    ReleaseSRWLockExclusive(&g_neighbourLock);
    for (int i = 0; i < n; i++) (hold ? o_leave : o_enter)(change[i].place, kNear, change[i].who, change[i].area);
}
void forgetNeighbours() {
    AcquireSRWLockExclusive(&g_neighbourLock);
    memset(g_neighbours, 0, sizeof(g_neighbours)), g_oursTold = false;
    ReleaseSRWLockExclusive(&g_neighbourLock);
}
void hkEnter(uint32_t place, uint32_t kind, uint32_t who, uint32_t area) {
    if (noteNeighbour(place, kind, who, area, true)) tell(o_enter, place, kind, who, area);
    if (kind == kNear) g_who = who;
    if (place == kTowerPlace) g_visitor = who;
}
void hkLeave(uint32_t place, uint32_t kind, uint32_t who, uint32_t area) {
    if (noteNeighbour(place, kind, who, area, false)) tell(o_leave, place, kind, who, area);
    if (place == kTowerPlace && kind == kNear) g_visitor = 0;
}

// The game parks cars of its own in its car parks. Not in a lot the player owns: those bays are for the player's cars. Until it is
// known what is owned, as while a save loads, all of them are kept free.
std::atomic<bool> g_keep[kLots] = {true, true, true, true};
void (*o_fill)(uint8_t* carPark);
std::vector<bays::Area> g_tower;
// The other lots are a few rows of a larger car park, and only those stay empty. A row: +0x08 its single spaces (0x1C each, position
// at +0x0C), +0x10 how many, +0x18 flags, +0x38 how full it gets, which the game has just worked out. That keeps out its empty cars;
// with the flag for a row that is not in use, drivers don't come to park there either.
constexpr uint16_t kNotInUse = 0x800;
constexpr uint32_t kParkCount = 0xA951CCC, kParks = 0xA951CD0;
struct OurRows {  // remembered per car park, as the game asks about 50 times a second
    uint8_t *park = nullptr, *list = nullptr;
    float x = 0, y = 0;
    struct Row { int index; uint8_t* at; int lot; bool marked; };  // marked: by us
    std::vector<Row> rows;
    bool still(const Row& r) const {  // the car park has that row yet
        uint8_t* now = nullptr;
        return copy(&now, list + size_t(r.index) * 8, 8) && now == r.at;
    }
};
SRWLOCK g_rowLock = SRWLOCK_INIT;
OurRows g_ourRows[8];
int g_nextRows = 0;

OurRows& rowsOf(uint8_t* park) {
    uint8_t* list = at<uint8_t*>(park);
    const float x = at<float>(park + 0x70), y = at<float>(park + 0x74);
    for (OurRows& r : g_ourRows)
        if (r.park == park && r.list == list && r.x == x && r.y == y) return r;
    OurRows& r = g_ourRows[g_nextRows++ % 8];
    r = OurRows{park, list, x, y, {}};
    for (int i = 0, n = at<uint16_t>(park + 8); i < n; i++) {
        uint8_t *row = nullptr, head[0x12], space[0x1C];
        if (!copy(&row, list + size_t(i) * 8, 8) || !copy(head, row, sizeof(head))) continue;
        for (int k = 0; k < at<uint16_t>(head + 0x10); k++) {
            if (!copy(space, at<uint8_t*>(head + 8) + size_t(k) * 0x1C, sizeof(space))) break;
            const int lot = lots::lotOfSpace(at<float>(space + 0x0C), at<float>(space + 0x10), at<float>(space + 0x14));
            if (lot < 0) continue;
            r.rows.push_back({i, row, lot, false});
            break;
        }
    }
    if (!r.rows.empty()) game::logf("%d rows of the car park at %.0f, %.0f are for stored cars, once owned", static_cast<int>(r.rows.size()), x, y);
    return r;
}
// The game settles on a space for an empty car long before the car is there, and keeps to it while the player is away. So the spaces it
// had settled on when the lot was bought would get their cars at every return. This is the game's own way to give one up, at random
// among the row's; false: none, or that one has its car out. Those go when the player is away, and are given up on the return.
constexpr uint8_t kSettledOn = 2;  // a space's mark, at +0x18
bool (*g_takeOff)(uint8_t* row);
void giveUpEmptyCars(uint8_t* row) {
    uint8_t *spaces = nullptr, mark = 0;
    uint16_t n = 0;
    if (!g_takeOff || !copy(&spaces, row + 8, 8) || !copy(&n, row + 0x10, 2)) return;
    for (int i = 0; i < n; i++)
        if (copy(&mark, spaces + size_t(i) * 0x1C + 0x18, 1) && mark == kSettledOn) g_takeOff(row);
}
void keepFree(uint8_t* park) {
    AcquireSRWLockExclusive(&g_rowLock);
    OurRows* known = &rowsOf(park);
    if (!std::all_of(known->rows.begin(), known->rows.end(), [&](const OurRows::Row& r) { return known->still(r); })) {
        known->park = nullptr;  // the game loaded it anew in the same place
        known = &rowsOf(park);
    }
    for (OurRows::Row& r : known->rows) {
        uint16_t flags = 0;
        const float none = 0;
        const bool keep = g_keep[r.lot];
        if ((!keep && !r.marked) || (keep && !copy(r.at + 0x38, &none, 4)) || !copy(&flags, r.at + 0x18, 2)) continue;
        if (keep) giveUpEmptyCars(r.at);
        const uint16_t now = static_cast<uint16_t>(keep ? flags | kNotInUse : flags & ~kNotInUse);
        if (now != flags && copy(r.at + 0x18, &now, 2)) r.marked = keep;
    }
    ReleaseSRWLockExclusive(&g_rowLock);
}
// The mark stays in the game's memory, so it has to come out again. Only in car parks the game still has.
void giveRowsBack() {
    AcquireSRWLockExclusive(&g_rowLock);
    uint8_t *parks = nullptr, *park = nullptr;
    uint32_t n = 0;
    if (copy(&parks, g_base + kParks, 8) && copy(&n, g_base + kParkCount, 4) && parks)
        for (uint32_t i = 0; i < n && copy(&park, parks + size_t(i) * 8, 8); i++)
            for (OurRows& r : g_ourRows) {
                uint8_t* list = nullptr;
                if (!park || r.park != park || !copy(&list, park, 8) || list != r.list) continue;
                for (const OurRows::Row& k : r.rows) {
                    uint16_t flags = 0;
                    if (!k.marked || !r.still(k) || !copy(&flags, k.at + 0x18, 2)) continue;
                    flags &= static_cast<uint16_t>(~kNotInUse);
                    copy(k.at + 0x18, &flags, 2);
                }
            }
    ReleaseSRWLockExclusive(&g_rowLock);
}
void hkFill(uint8_t* carPark) {  // +0x70 its middle, +0x10C how full it should be instead of what its kind says
    const float* middle = reinterpret_cast<const float*>(carPark + 0x70);
    const bool tower = bays::inside(g_tower, {middle[0], middle[1], middle[2]});
    static std::atomic<bool> emptied{false};
    if (tower && g_keep[kTower]) at<float>(carPark + 0x10C) = 0, emptied = true;
    else if (tower && emptied.exchange(false)) at<float>(carPark + 0x10C) = FLT_MAX;  // what the game has there: nothing instead
    o_fill(carPark);
    if (!tower && lots::mayHoldSpaces(middle[0], middle[1])) keepFree(carPark);
}

bool untouched(const Hook& h) {
    uint8_t b[16];
    return copy(b, g_base + h.at, h.len) && rules::checksum(b, h.len) == h.sum;
}
bool free(const Hook& h) { return untouched(h) || host::linkable(h.at); }

// The game makes a stored car with one of 8 setups, and a lot's cars all at once: those that find none are left out until the player comes
// back. So there are as many as the largest lot has spaces, and some for the game. Found by hardworkingdick (GitHub issue 1).
uint32_t* (*o_setup)(uint32_t*, uint32_t, void*, uint32_t);
void moreSetups() {
    constexpr uint32_t kWanted = 128;
    uint8_t* list = at<uint8_t*>(g_base + kSetups + 8);
    const uint32_t had = at<uint32_t>(g_base + kSetups + 4);
    if (!list || !had || had >= kWanted) return;
    auto* longer = reinterpret_cast<uint8_t* (*)(uint32_t, size_t)>(g_base + kGameMemory.at)(16, size_t{kWanted} * 16);  // the game's, as it may free it
    if (!longer) return;
    memset(longer, 0, size_t{kWanted} * 16);
    memcpy(longer, list, size_t{had} * 16);
    uint32_t n = had;
    for (; n < kWanted; n++) {
        uint8_t* setup = reinterpret_cast<uint8_t* (*)(uint32_t)>(g_base + kMakeSetup.at)(0x56470000u + n);
        if (!setup) break;
        memcpy(longer + size_t{n} * 16, &setup, 8);
    }
    at<uint8_t*>(g_base + kSetups + 8) = longer;  // the old list stays: the game may be in it
    at<uint32_t>(g_base + kSetups) = at<uint32_t>(g_base + kSetups + 4) = n;
    game::logf("the game can make %u stored cars at once now, instead of %u", n, had);
}
uint32_t* hkSetup(uint32_t* out, uint32_t a, void* b, uint32_t c) {  // on the thread that also gives them back
    static bool once = false;
    if (!once) once = true, moreSetups();
    return o_setup(out, a, b, c);
}

// The game has room for 40 registered cars, and one more is never made: too few for the lots. It asks for the size once, when it starts.
constexpr uint32_t kWanted = 400;  // the lots, the game's garages and those of other mods

// VISE starts the mods some seconds after the game, and on a fast start the game has asked by then. So this runs from the moment the game is in
// memory (startEarly): it waits for the game's table of sizes and changes ours there, until the room is made. The hook below stays for an older VISE.
std::atomic<uint32_t> g_had{0};  // what the table had, once it was changed early
DWORD WINAPI earlyRoom(void* p) {
    uint8_t* const base = static_cast<uint8_t*>(p);
    for (const ULONGLONG end = GetTickCount64() + 120000; !g_stop && GetTickCount64() < end; Sleep(1)) {
        uint8_t *room = nullptr, *sizes = nullptr, *lists = nullptr;
        uint32_t n = 0;
        if (copy(&room, base + kCarRoom, 8) && room) break;
        rules::SizeNode s{};
        uint8_t* at = nullptr;
        if (!copy(&sizes, base + kSizes, 8) || !sizes || !copy(&lists, sizes + 8, 8) || !lists || !copy(&n, sizes + 0x10, 4) || !n) continue;
        if (!copy(&at, lists + size_t{kCarRoomName % n} * 8, 8)) continue;
        for (int i = 0; at && i < 1000; i++, at = reinterpret_cast<uint8_t*>(s.next)) {  // the game may be filling it
            if (!copy(&s, at, sizeof(s))) break;
            if (s.name != kCarRoomName) continue;
            if (s.size && s.size < kWanted && copy(at + offsetof(rules::SizeNode, size), &kWanted, 4)) g_had = s.size;
            break;
        }
    }
    return 0;
}

void (*o_makeCarRoom)();
void hkMakeCarRoom() {
    uint8_t* sizes = at<uint8_t*>(g_base + kSizes);
    uint32_t* size = sizes ? rules::sizeOf(at<rules::SizeNode**>(sizes + 8), at<uint32_t>(sizes + 0x10), kCarRoomName) : nullptr;
    const uint32_t had = size ? (g_had ? g_had.load() : *size) : 0;
    if (size && *size && *size < kWanted) *size = kWanted;
    o_makeCarRoom();
    uint8_t* room = at<uint8_t*>(g_base + kCarRoom);
    game::logf("the game has room for %u registered cars now, instead of %u", room ? at<uint32_t>(room + 0xC) : 0, had);
}
void moreCars() {
    uint8_t* room = nullptr;
    uint32_t n = 0;
    if (copy(&room, g_base + kCarRoom, 8) && room) {  // after a reload, or when we come too late
        if (!copy(&n, room + 0xC, 4)) return;
        if (n < kWanted) game::logf("the game has room for only %u registered cars: ViceGarage has to be there when it starts", n);
        else if (g_had) game::logf("the game has room for %u registered cars now, instead of %u (set before it asked)", n, g_had.load());
        return;
    }
    const char* why = free(kMakeCarRoom) ? host::hook(kMakeCarRoom.at, reinterpret_cast<void*>(&hkMakeCarRoom), reinterpret_cast<void**>(&o_makeCarRoom)) : "its code is not what was expected";
    if (why) game::logf("the game has room for only 40 registered cars: %s", why);
}

// When the selection moves in the delivery app, the game copies links of the app's list into two lists on the stack with room for 32 each
// (game+0x787C40: 0x100 bytes each, capacity 0x20) and adds to them without looking (game+0x22FA000). With many stored cars there are more than
// 32: the stack is overwritten and the game crashes (seen with 38 and more rows and an "Empty" row, 2026-12-20). Room for 512 each instead.
struct Imm { uint32_t at; uint8_t len, from; uint64_t sum; uint32_t to; };
constexpr Imm kAppLists[] = {{0x787C40, 5, 1, 0xCE0D50C3DD7DC90Cull, 0x1000}, {0x787C57, 6, 2, 0xB319099284DD5122ull, 0x200}, {0x787C61, 5, 1, 0xCE0D50C3DD7DC90Cull, 0x1000}};
void widerAppLists() {
    for (const Imm& i : kAppLists) {
        uint8_t b[8];
        if (copy(b, g_base + i.at, i.len) && rules::checksum(b, i.len) == i.sum) continue;
        // Another mod was here first. One that makes the same two lists longer itself (Homestead) leaves nothing to warn of (issue #21).
        uint8_t now[rules::kAppListCode] = {};
        copy(now, g_base + kAppLists[0].at, sizeof(now));
        if (const uint32_t room = rules::appListRoom(now)) return game::logf("the delivery app's lists have room for %u already, made by another mod", room);
        char hex[3 * sizeof(now) + 1] = {};
        for (size_t k = 0; k < sizeof(now); k++) snprintf(hex + 3 * k, 4, "%02X ", now[k]);
        return game::logf("the delivery app's lists: another mod has changed this game code, so it is left as it is (%s)", hex);
    }
    for (const Imm& i : kAppLists) {
        DWORD was;
        if (!VirtualProtect(g_base + i.at, i.len, PAGE_EXECUTE_READWRITE, &was)) return game::logf("the delivery app's lists keep their room for 32: the code can't be changed");
        memcpy(g_base + i.at + i.from, &i.to, 4);
        VirtualProtect(g_base + i.at, i.len, was, &was);
    }
    FlushInstructionCache(GetCurrentProcess(), g_base + 0x787C40, 0x30);
    game::logf("the delivery app's lists have room for 512 now, instead of 32");
}

// Parq (vise-parq) hooks the same functions and gives up when one is taken, and the cars in its garages are lost at the next save. Ours can
// go in front of its hooks, so it goes first. Its last one is where the game builds its property list. Its plugin is loose in VISE's
// plugins folder, or in its VISE package (VISE 0.9.5): packages beside the scripts folder, in VISE's own folder (where vise_core.dll is),
// loaded right after the loose plugins.
bool letParqGoFirst() {
    wchar_t vise[MAX_PATH] = L"";
    if (const HMODULE core = GetModuleHandleW(L"vise_core.dll"); !core || !GetModuleFileNameW(core, vise, MAX_PATH)) vise[0] = 0;
    if (wchar_t* cut = wcsrchr(vise, L'\\')) *cut = 0;
    if (!rules::parqInstalled(settings::folder(), vise[0] ? std::filesystem::path(vise) / L"packages" : std::filesystem::path())) return false;
    for (int i = 0; i < 1000 && !g_stop && untouched(kBuildList); i++) Sleep(10);
    if (untouched(kBuildList)) return game::logf("Parq is installed but did not start its garages"), false;
    return true;
}

bool isOwned(int lot) { return g_owned[lot]; }
void makeFirst(int lot) {
    lots::Settings s = settings::now();
    s.order = lots::first(s.order, lot);
    settings::set(s);
    game::logf("the lot by home %d gets cars first now", kAll[lot].home);
}

bool hook() {
    // After a reload the older copy's hooks may still be there for a moment. Longer than that: another mod has them.
    auto clean = [] { return free(kBuildList) && free(kFreePlaces) && (g_base[kExitPlaces] != 0xE9 || host::linkable(kExitPlaces)) && free(kFindPlace) &&
                                free(kFreeSpots) && free(kNearest) && free(kPickSpot) && free(kNoteTaken) && free(kEnter) && free(kLeave) && free(kFill); };
    for (int i = 0; i < 300 && !clean(); i++) Sleep(10);
    if (!clean()) return false;
    if (untouched(kTakeOff)) g_takeOff = reinterpret_cast<bool (*)(uint8_t*)>(g_base + kTakeOff.at);
    std::vector<bays::Vec> spots;
    for (const Bay& b : kTowerBays) spots.push_back({b.x, b.y, b.z});
    g_tower = bays::areas(spots);
    auto p = [](auto* f) { return reinterpret_cast<void*>(f); };
    struct { uint32_t at; void* to; void* was; } all[] = {{kFreePlaces.at, p(&hkFree), &o_free}, {kExitPlaces, p(&hkExit), &o_exit},
                                                          {kFindPlace.at, p(&hkFind), &o_find}, {kNoteTaken.at, p(&hkTaken), &o_taken},
                                                          {kFreeSpots.at, p(&hkSpots), &o_spots}, {kPickSpot.at, p(&hkPick), &o_pick},
                                                          {kNearest.at, p(&hkNearest), &o_nearest},
                                                          {kEnter.at, p(&hkEnter), &o_enter}, {kLeave.at, p(&hkLeave), &o_leave},
                                                          {kFill.at, p(&hkFill), &o_fill},
                                                          {kBuildList.at, p(&hkBuild), &o_build}};
    for (auto& x : all)  // the one that puts our place in comes last: never without the others
        if (const char* why = host::hook(x.at, x.to, static_cast<void**>(x.was))) {
            game::logf("no hook at 0x%X: %s", x.at, why);
            host::unhook();
            return false;
        }
    if (!free(kSetup) || !untouched(kMakeSetup) || !untouched(kGameMemory)) game::logf("only 8 stored cars can be put out at once: the game's code for it is not what was expected");
    else if (const char* why = host::hook(kSetup.at, p(&hkSetup), reinterpret_cast<void**>(&o_setup))) game::logf("only 8 stored cars can be put out at once: %s", why);
    if (const char* why = names::add(g_base)) game::logf("the lots have no names in the realty app: %s", why);
    if (const char* why = icons::answer(g_base)) game::logf("the app's buttons don't work for the lots: %s", why);
    else if (const char* no = icons::onMap(g_base)) game::logf("the map can't go to the lots: %s", no);
    if (const char* why = realty::add(g_base, isOwned, makeFirst)) game::logf("the realty app has no Set Priority: %s", why);
    else favourites::add(g_base);  // its line's press comes through the same hook
    return true;
}

// The game's side of hkLoad. False when VISE does not know yet where the game is: then the thread does it.
bool guardSaves() {
    if (o_load) return true;
    if (!g_base && !(g_base = host::gameBase())) return false;
    if (const char* why = free(kLoadItems) ? host::hook(kLoadItems.at, reinterpret_cast<void*>(&hkLoad), reinterpret_cast<void**>(&o_load)) : "its code is not what was expected")
        game::logf("our garages may come too late for a save: %s", why);
    return true;
}

bool ended() { return g_stop; }
// VISE takes our hooks out just before it tells us to stop, and without telling us when it shuts a faulting mod out. Without
// the two hooks that take our places out before the game frees its own, ours must not stay in.
bool jumpAt(uint32_t at) {
    uint8_t b = 0;
    return copy(&b, g_base + at, 1) && b == 0xE9;
}

// Runs from the mod's start: the rows must be there before a save that holds our garage is read. Puts them back if the
// game reads its tables again. The thread holds the module until VISE stops the mod.
// The spaces of all lots the other way round, when the player chose so. The game looks there each time it puts a car out; the cars that
// stand in a lot already are put out anew once the player is away from its spaces.
void turnSpaces(bool noseIn) {
    const Table& t = kTables[kPlaces];
    uint16_t n = 0;
    if (!copy(&n, holder(t) + t.count, 2)) return;
    for (int g = 0; g < kLots; g++)
        for (int i = 0; i < n; i++) {
            uint8_t* row = g_rows[kPlaces] + size_t(i) * t.stride;
            if (at<uint32_t>(row) != kAll[g].place) continue;
            uint8_t* points = at<uint8_t*>(row + 0x58);
            for (int k = 0; k < kAll[g].count; k++)
                if (at<uint32_t>(points + k * 0x40) == rules::spotName(k)) at<float>(points + k * 0x40 + 0x20) = lots::heading(kAll[g].bays[k].heading, noseIn) * 0.01745329252f;
            g_stored[g] = GetTickCount64();
        }
}

DWORD WINAPI keepRows(void* module) {
    settings::load(module);
    while (!ended() && !(g_base = host::gameBase())) Sleep(10);
    if (g_base && host::gameBuild() == kBuild) {
        guardSaves();
        moreCars();  // early too: the game does not wait
        widerAppLists();
#ifdef VG_TEST_LATE  // a test build: this thread sleeps while the save is read
        while (!ended() && !ours(kItems)) Sleep(100);
#endif
        const bool parq = letParqGoFirst();
        g_hooked = hook();
        g_off = g_noHooks = !g_hooked;
        if (g_hooked && parq) game::logf("Parq is here too: ours is in front of its hooks");
        if (!g_hooked) game::logf("another copy or mod is using the same game code, so the garage is off");
        ULONGLONG waiting = GetTickCount64(), told = 0;  // since when, and when the log last said why
        bool noSave = false;  // the log said that the game has no tables yet, as at the title screen
        int turned = settings::now().noseIn != 0;
        while (g_hooked && !ended() && jumpAt(kFreePlaces.at) && jumpAt(kExitPlaces)) {
            bool all = true;
            {
                const AddLock lock;
                for (int i = 0; i < kPlaces; i++)
                    if (!ours(i) && !add(i)) all = false;
            }
            if (all && listing::add(g_base)) {
                const lots::Settings s = settings::now();
                for (int g = 0; g < kLots; g++) listing::setPrice(g, s.dollars[g]);
            }
            if (const int in = settings::now().noseIn != 0; in != turned && ours(kPlaces)) turnSpaces(in != 0), turned = in;
            g_ready = all;
            const ULONGLONG now = GetTickCount64();
            bool none = !all;  // not one of the missing tables is there
            for (int i = 0; i < kPlaces; i++)
                if (!ours(i) && g_count[i]) none = false;
            if (noSave && !none) noSave = false, waiting = now, told = 0;  // a save is being loaded: a real reason gets its own minute
            if (all) waiting = now, told = 0, g_off = false;
            else if (none && now - waiting > 60000) {
                g_off = true;  // the player hears of it only when a save is played without our garages
                if (!noSave) game::logf("waiting for a save to load: the game's tables aren't there yet (normal at the title screen)");
                noSave = true;
            } else if (now - waiting > 60000 && (!told || now - told > 300000)) {
                told = now;
                g_off = true;
                for (int i = 0; i < kPlaces; i++)
                    if (!ours(i)) game::logf("the garage is off for now: the game's table of %s can't be used: %s (%d rows, the game's own has %d)", kTables[i].name, g_why[i] ? g_why[i] : "?", g_count[i], kTables[i].expect);
            }
            settings::save();
            cars::disk(), lost_cars::disk(), reserved::disk();
            Sleep(5);
        }
        settings::save();
        g_ready = false;
        giveRowsBack();
        freePlaces();  // for good: the script may still run for a moment. VISE takes our hooks out itself, and keeps the module loaded
    }
    FreeLibraryAndExitThread(static_cast<HMODULE>(module), 0);
}

// ---- handing it out ----
uint64_t call(uint64_t id, std::initializer_list<uint64_t> args, uint64_t* second = nullptr) { return host::native(id, args, second); }
uint64_t s32(int32_t v) { return static_cast<uint64_t>(static_cast<int64_t>(v)); }
bool ownsLot(int g) {
    for (int32_t who : {kOwnerA, kOwnerB})
        if (static_cast<int>(call(0x0368842118780FA2ull, {s32(who), kAll[g].item, 1})) > 0) return true;
    return false;
}
// Lots this save had and lost, a bit each (B-130): a save made without the mod drops them. The game keeps the note of a lot that was given; one
// that was bought is in the save's own list (lost_cars.h). A lot can't be sold, so noted and not there = lost.
unsigned lostLots(uint8_t* base) {
    uint32_t awards[kLots];
    bool had[kLots];
    for (int g = 0; g < kLots; g++) awards[g] = kAll[g].award;
    unsigned lost = lost_cars::lostLots();
    if (owned::received(base, awards, kLots, had))
        for (int g = 0; g < kLots; g++) lost |= unsigned(had[g]) << g;
    for (int g = 0; g < kLots; g++)
        if (ownsLot(g)) lost &= ~(1u << g);
    return lost;
}
int ownedCount() {
    int n = 0;
    for (int g = 0; g < kLots; g++) n += ownsLot(g);
    return n;
}

// Two type records the request has to point to. They're in the game's memory, found by their ids.
struct Type { uint64_t head, id, next, found; int n; };
Type g_types[] = {{0xC023ull, 0xC2C570759322BA5Bull, 0x00000C0710865695ull, 0, 0}, {0x101ull, 0xB28E5FA5CA551F78ull, 0x00000B122CCB9152ull, 0, 0}};
enum Search { kIdle, kGoingOn, kOver };
std::atomic<int> g_search{kIdle};
void searchRange(const uint64_t* p, const uint64_t* e) {
    __try {
        for (; p + 4 <= e; p++)
            for (Type& t : g_types)
                if (p[2] == t.id && p[3] == t.next && p[1] == t.head && !p[0]) t.found = reinterpret_cast<uint64_t>(p), t.n++;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}
// On a thread of its own, as it takes seconds. Every page it reads comes into the PC's memory, and the game has set aside far more than it
// uses (30 GB, 17 of them unused): so the small blocks first, where the records are, and no further than needed.
DWORD WINAPI search(void* module) {
    constexpr size_t kSmall = 16 << 20;
    const ULONGLONG from = GetTickCount64();
    uint64_t bytes = 0;
    auto going = [] { return !g_stop && !(g_types[0].n && g_types[1].n); };
    for (const bool small : {true, false}) {
        MEMORY_BASIC_INFORMATION m;
        for (uint8_t* a = nullptr; going() && VirtualQuery(a, &m, sizeof(m)) == sizeof(m);) {
            uint8_t* next = static_cast<uint8_t*>(m.BaseAddress) + m.RegionSize;
            if (m.State == MEM_COMMIT && m.Type != MEM_IMAGE && m.Protect == PAGE_READWRITE && (m.RegionSize <= kSmall) == small) {
                searchRange(static_cast<uint64_t*>(m.BaseAddress), reinterpret_cast<uint64_t*>(next));
                bytes += m.RegionSize;
            }
            if (next <= a) break;
            a = next;
        }
    }
    game::logf("type records found %d and %d times: %llu MB read in %llu ms", g_types[0].n, g_types[1].n, bytes >> 20, GetTickCount64() - from);
    g_search = kOver;
    FreeLibraryAndExitThread(static_cast<HMODULE>(module), 0);
}
HANDLE thread(LPTHREAD_START_ROUTINE f) {  // it holds the module until it ends
    HMODULE h = nullptr;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS, reinterpret_cast<LPCWSTR>(f), &h)) return nullptr;
    const HANDLE t = CreateThread(nullptr, 0, f, h, 0, nullptr);
    if (!t) FreeLibrary(h);
    return t;
}

bool stillThere(const Type& t) {
    static uint64_t r[4];  // not on the stack: a later search would find the copy there
    return t.found && copy(r, reinterpret_cast<const uint8_t*>(t.found), sizeof(r)) && !r[0] && r[1] == t.head && r[2] == t.id && r[3] == t.next;
}
// Whether a lot can be given. soon: the search for the records is going on, ask again. The script never waits for it: cars
// arrive at the lots meanwhile.
enum class Can { no, soon, yes };
Can canGive() {
    if (g_search == kGoingOn) return Can::soon;
    const bool searched = g_search.exchange(kIdle) == kOver;
    if (g_types[0].n == 1 && g_types[1].n == 1 && stillThere(g_types[0]) && stillThere(g_types[1])) return Can::yes;
    if (searched) return Can::no;
    for (Type& t : g_types) t.found = 0, t.n = 0;
    g_search = kGoingOn;
    if (const HANDLE t = thread(search)) return CloseHandle(t), Can::soon;
    g_search = kIdle;
    return Can::no;
}

bool giveLot(int g) {
    alignas(16) static uint8_t request[0x80], info[0x80];
    memset(request, 0, sizeof(request));
    memset(info, 0, sizeof(info));
    constexpr uint32_t kReason = 0xC53CD33B;
    at<uint64_t>(request) = g_types[0].found;
    at<uint32_t>(request + 0x08) = kReason;
    at<uint32_t>(request + 0x10) = 0x0537AEB1;
    at<uint32_t>(request + 0x14) = kAll[g].award;
    at<uint64_t>(info) = g_types[1].found;
    const uint64_t batch = call(0x63DA4F4BDF9233AAull, {s32(kOwnerA), s32(static_cast<int32_t>(kReason)), s32(-1)});
    call(0x3478D513180FEE2Full, {batch, reinterpret_cast<uint64_t>(request)});
    call(0xDBEAF62AAB3C57DDull, {batch, reinterpret_cast<uint64_t>(info)});
    const uint64_t token = call(0x0F6ED769F4BE5742ull, {batch});
    int status = 0;
    for (const ULONGLONG end = GetTickCount64() + 5000; GetTickCount64() < end && !ownsLot(g);) {
        if (const int s = static_cast<int>(call(0x370F26D5ED02CF31ull, {s32(kOwnerA), token}))) status = s;
        host::wait(0);
    }
    const bool ok = ownsLot(g);
    game::logf("the lot by home %d given: %s (status %d)", kAll[g].home, ok ? "yes" : "NO", status);
    return ok;
}

// For lost_cars.h: a lot the save has lost, for nothing as it was paid for once.
int giveBack(int g) {
    const Can can = canGive();
    return can == Can::soon ? 0 : can == Can::yes && giveLot(g) ? 1 : -1;
}

void where(uint64_t player, uint64_t half, float& x, float& y) {
    uint64_t z = 0;
    const uint64_t xy = call(0x6C660BB25792A0F9ull, {player, half, 0}, &z);  // GET_ENTITY_COORDS
    float p[2];
    memcpy(p, &xy, sizeof(p));
    x = p[0], y = p[1];
}

// The game puts the stored cars out frozen, and lets them go when it hears that the player came into the garage itself. The tower
// has no such area, so we say it when the player gets into a frozen car there. And that they left again as soon as the car is
// free: until then the game makes the player drive slowly, as in its own garages.
bool inFrozenCar() {
    uint64_t half = 0, carHalf = 0;
    const uint64_t player = call(0x6471F11FF69D8A77ull, {}, &half);                         // PLAYER_PED_ID
    const uint64_t car = call(0xE5D157829F6B52FEull, {player, half, 0}, &carHalf);      // GET_VEHICLE_PED_IS_USING
    return (car || carHalf) && (call(0xA848BFF0F7C2B682ull, {car, carHalf}) & 0xFF) != 0;  // _IS_ENTITY_FROZEN
}
void letCarsGo(int lot, uint32_t who) {
    const uint32_t place = kAll[lot].place;
    static ULONGLONG next = 0;
    if (!who || GetTickCount64() < next) return;
    next = GetTickCount64() + 100;
    if (!ours(kPlaces) || !inFrozenCar()) return;
    // Only at this lot's own spaces: a mission's helicopter over the tower and a car on a space of the home's own garage are held frozen too.
    uint64_t half = 0;
    const uint64_t player = call(0x6471F11FF69D8A77ull, {}, &half);  // PLAYER_PED_ID
    float x = 0, y = 0;
    where(player, half, x, y);
    if (lots::toSpaces(lot, x, y) >= 15 || (lot == kTower && g_upTop)) return;
    o_enter(place, kInGarage, who, kGarageArea);
    bool frozen = true;
    for (const ULONGLONG end = GetTickCount64() + 2000; frozen && GetTickCount64() < end; frozen = inFrozenCar()) host::wait(0);
    o_leave(place, kInGarage, who, kGarageArea);
    game::logf(frozen ? "the game did not let the stored car go" : "the stored cars can be driven");
    if (frozen) next = GetTickCount64() + 5000;
}

// The vehicle the player got into at a space of one of our lots, until it is driven off. A stored car becomes the one in use, and the one
// before is put away, when the game hears that the player left the spaces in it. At the tower the game has an area for that, a small one
// in front of the entrance: in the whole car park the car before stayed the one in use. So the script says it there once the car is driven
// off, as at the other lots. Not only for cars the game holds frozen: it lets all of them go with the first. Any other vehicle it leaves alone.
class Taken {
public:
    void forget() { drop(), car_ = {}; }
    void look(ULONGLONG now) {
        if (now < next_) return;
        next_ = now + 250;
        if (step_ == Step::said) return say(o_leave), step_ = Step::done, void(until_ = now + 5000);
        uint64_t mine = 0;
        const uint64_t player = call(0x6471F11FF69D8A77ull, {}, &mine);  // PLAYER_PED_ID
        Car car;
        car.a = call(0xE5D157829F6B52FEull, {player, mine, 0}, &car.b);  // GET_VEHICLE_PED_IS_USING
        if (!(car == car_)) {
            drop(), car_ = car;
            if (!car) return;
            where(player, mine, x_, y_);
            for (int i = 0; i < kLots; i++)
                if (g_owned[i] && lots::toSpaces(i, x_, y_) < 15) lot_ = i;
            return;
        }
        if (lot_ < 0) return;
        float x = 0, y = 0;
        where(player, mine, x, y);
        if (step_ == Step::waits && lots::drivenOff(std::hypot(x - x_, y - y_))) {
            g_drivenFrom = lot_, step_ = Step::done, until_ = 0;
            who_ = g_visitor;
            if (lot_ != kTower || !who_ || !sharedTower() || g_upTop || atSpots()) return;  // the lots say it (AtLots), or the game's own area
            say(o_enter), step_ = Step::said, next_ = now + 1000;
        } else if (step_ == Step::done) {  // the game has put the other car away by then, and what is ordered goes by the order again
            if (!until_ && !(lot_ == kTower ? atSpots() : lots::atSpaces(lot_, x, y, true))) until_ = now + 5000;
            if (until_ && now > until_) drop();
        }
    }
private:
    struct Car {  // a handle is two values
        uint64_t a = 0, b = 0;
        explicit operator bool() const { return a || b; }
        bool operator==(const Car& o) const { return a == o.a && b == o.b; }
    };
    enum class Step { waits, said, done };
    void drop() { lot_ = -1, step_ = Step::waits, until_ = 0, g_drivenFrom = -1; }
    static bool atSpots() {
        AcquireSRWLockShared(&g_towerLock);
        const bool in = std::any_of(std::begin(g_arrivals), std::end(g_arrivals), [](const Arrival& a) { return a.kind == kAtSpots && a.in; });
        ReleaseSRWLockShared(&g_towerLock);
        return in;
    }
    void say(Moved f) const { f(kAll[kTower].place, kAtSpots, who_, kTowerSpots); }
    static constexpr uint32_t kTowerSpots = 0xB37F4A02;  // the game's own area for it
    Car car_;  // the one the player is in
    float x_ = 0, y_ = 0;
    int lot_ = -1;
    Step step_ = Step::waits;
    uint32_t who_ = 0;
    ULONGLONG next_ = 0, until_ = 0;
};

// How many cars are stored in the garage of that property, by the game's pool of registered cars: +0 the records of 0x88 bytes, +0xC how
// many, +0x28 a mark for each, in use when it has all the bits of +0x30. A record has its garage's property at +0x70.
int storedCars(uint32_t item) {
    uint8_t *room = nullptr, *records = nullptr, *marks = nullptr;
    uint32_t count = 0, inUse = 0;
    if (!item || !copy(&room, g_base + kCarRoom, 8) || !room || !copy(&records, room, 8) || !copy(&count, room + 0xC, 4) || !copy(&marks, room + 0x28, 8) || !copy(&inUse, room + 0x30, 4) || count > 1000) return 0;
    int n = 0;
    for (uint32_t i = 0; i < count; i++) {
        uint32_t mark = 0, in = 0;
        n += copy(&mark, marks + size_t(i) * 4, 4) && (mark & inUse) == inUse && copy(&in, records + size_t(i) * 0x88 + 0x70, 4) && in == item;
    }
    return n;
}
}  // namespace
int carKeys(uint32_t* keys, int room) {
    uint8_t *pool = nullptr, *records = nullptr, *marks = nullptr;
    uint32_t count = 0, inUse = 0;
    if (!g_base || !copy(&pool, g_base + kCarRoom, 8) || !pool || !copy(&records, pool, 8) || !copy(&count, pool + 0xC, 4) || !copy(&marks, pool + 0x28, 8) || !copy(&inUse, pool + 0x30, 4) || count > 1000) return 0;
    int n = 0;
    for (uint32_t i = 0; i < count && n < room; i++) {
        uint32_t mark = 0, key = 0;
        if (copy(&mark, marks + size_t(i) * 4, 4) && (mark & inUse) == inUse && copy(&key, records + size_t(i) * 0x88 + 0x68, 4) && key) keys[n++] = key;
    }
    return n;
}
namespace {
// A garage of the game's by its row in the places table: +0 its id, +8 its property, +0x58 its points, 0x40 bytes each: +0x10 where, +0x24 the
// kind, one of them a stored car's space. metres: to the nearest of those.
struct Garage { uint32_t item = 0; float metres = 1e9f; };
Garage garageAt(uint32_t place, float x, float y) {
    Garage g;
    uint8_t* rows = nullptr;
    uint16_t n = 0;
    if (!copy(&rows, g_base + 0x7BD5BE8, 8) || !copy(&n, g_base + 0x7BD5BF0, 2) || n > 200) return g;
    for (int i = 0; i < n; i++) {
        uint8_t row[0x90], point[0x40];
        if (!copy(row, rows + size_t(i) * 0x90, sizeof(row)) || at<uint32_t>(row) != place) continue;
        g.item = at<uint32_t>(row + 8);
        for (int k = 0; k < at<uint16_t>(row + 0x60); k++)
            if (copy(point, at<uint8_t*>(row + 0x58) + size_t(k) * 0x40, sizeof(point)) && at<uint32_t>(point + 0x24) == 0x4A9327BF)
                g.metres = (std::min)(g.metres, std::hypot(at<float>(point + 0x10) - x, at<float>(point + 0x14) - y));
        break;
    }
    return g;
}

// A garage whose cars were moved about in the app while the player is near it: the game puts a garage's cars out on arrival only, so it hears that the
// player left and, a moment later, that they came. Not while the player sits in a vehicle: it could be one of those.
constexpr uint32_t kHome5 = 0x01C675FB;
class Refill {
public:
    void ask(uint32_t item) {
        if (std::find(asked_.begin(), asked_.end(), item) == asked_.end()) asked_.push_back(item);
    }
    void forget() { asked_.clear(), back_.clear(); }
    // atLot: does it for one of the lots without an area.
    template <class F> void look(ULONGLONG now, float x, float y, F&& atLot) {
        if (!back_.empty() && now >= when_) {
            for (const Said& s : back_) o_enter(s.place, s.kind, s.who, s.area);
            back_.clear();
        }
        if (asked_.empty() || !back_.empty() || !ours(kPlaces)) return;
        uint64_t half = 0, other = 0;
        const uint64_t player = call(0x6471F11FF69D8A77ull, {}, &half);       // PLAYER_PED_ID
        if (call(0xE5D157829F6B52FEull, {player, half, 0}, &other) || other) return;  // GET_VEHICLE_PED_IS_USING
        const uint32_t item = asked_.back();
        asked_.pop_back();
        const int lot = lots::byItem(item);
        if (lot >= 0 && lot != kTower) return atLot(lot);
        if (item == kAll[kTower].item || item == kHome5) {
            AcquireSRWLockShared(&g_towerLock);
            const uint32_t place = towerGarage();
            if ((place == kTowerPlace) == (item == kHome5))
                for (const Arrival& a : g_arrivals)
                    if (a.in) back_.push_back({place, a.kind, a.who, a.area});
            ReleaseSRWLockShared(&g_towerLock);
        }
        if (lot < 0) {
            Neighbour near_[8];
            for (int i = 0, n = neighbours(near_); i < n; i++)
                if (!near_[i].held && garageAt(near_[i].place, x, y).item == item) back_.push_back({near_[i].place, kNear, near_[i].who, near_[i].area});
        }
        for (size_t i = back_.size(); i-- > 0;) o_leave(back_[i].place, back_[i].kind, back_[i].who, back_[i].area);
        when_ = now + 700;
        if (!back_.empty()) game::logf("the cars of the garage %08X changed: put out anew", item);
    }
private:
    struct Said { uint32_t place, kind, who, area; };
    std::vector<uint32_t> asked_;
    std::vector<Said> back_;
    ULONGLONG when_ = 0;
} g_refill;

// The lots without an area on the map: says to the game what it says by itself at the tower, when the player comes and goes.
class AtLots {
public:
    // After a hot reload: the game goes by what the copy before told it, so this one goes on from there. Without that the game counts
    // the player as still at that lot and puts no car out there again. Windows keeps the text for as long as the game runs.
    void goOn() {
        char t[40] = "";
        if (!GetEnvironmentVariableA(kTold, t, sizeof(t)) || !at_.read(t)) return;
        if (!g_who) g_who = at_.who;
        if (told_ = at_.lot >= 0; told_) game::logf("the player was at the lot by home %d already", kAll[at_.lot].home);
    }
    void saveLoaded() { at_ = {}, told_ = false, remember(), forgetTower(), forgetNeighbours(); }
    void look(ULONGLONG now) {
        tellGame(now);
        remember();
    }
    void letGo() const {
        if (at_.lot >= 0 && told_) letCarsGo(at_.lot, at_.who);
        else letCarsGo(kTower, g_visitor);
    }
private:
    void tellGame(ULONGLONG now) {
        if (now < next_ || !ours(kPlaces)) return;
        next_ = now + 250;
        uint64_t half = 0, z = 0;
        const uint64_t player = call(0x6471F11FF69D8A77ull, {}, &half);              // PLAYER_PED_ID
        const uint64_t xy = call(0x6C660BB25792A0F9ull, {player, half, 0}, &z);  // GET_ENTITY_COORDS
        float p[2], height = 0;
        memcpy(p, &xy, sizeof(p));
        memcpy(&height, &z, sizeof(height));
        if (p[0] == 0 && p[1] == 0) return;
        changeFloors(lots::upTop(height, g_upTop));
        g_refill.look(now, p[0], p[1], [&](int lot) {
            if (at_.lot != lot) return;
            untell(at_.lot, at_.who);
            game::logf("the cars at the lot by home %d changed in the app: put out anew", kAll[lot].home);
            at_ = {};
        });
        int here = lots::nearLot(p[0], p[1], at_.lot);
        if (here >= 0 && !g_owned[here]) here = -1;
        // Who is played comes from the game, which says so at any place of its own. After a change of character the first one leaves.
        const lots::Visit::Say change = at_.look(here, g_who);
        if (change.left >= 0) {
            untell(change.left, change.by);
            at_.spots = false;
            game::logf("the player left the lot by home %d", kAll[change.left].home);
        }
        if (change.came >= 0) {
            g_stored[change.came] = 0;
            game::logf("the player is at the lot by home %d", kAll[change.came].home);
        }
        if (at_.lot < 0) return;
        if (const bool ours = oursFirst(p[0], p[1]); ours && !told_) {
            holdNeighbours(true);
            say(o_enter, kNear, at_.lot, at_.who), say(o_enter, kOnProperty, at_.lot, at_.who);
            if (at_.spots) say(o_enter, kAtSpots, at_.lot, at_.who);
            told_ = true;
        } else if (!ours && told_) {
            untell(at_.lot, at_.who);
        }
        if (const bool spots = lots::atSpaces(at_.lot, p[0], p[1], at_.spots); spots != at_.spots) {
            at_.spots = spots;
            if (told_) say(spots ? o_enter : o_leave, kAtSpots, at_.lot, at_.who);
        }
        // The game puts the stored cars out on arrival only. One stored since then needs another arrival, which the next look is.
        if (lots::putOutAnew(g_stored[at_.lot], now, at_.spots)) {
            untell(at_.lot, at_.who);
            game::logf("the cars at the lot by home %d changed: put out anew", kAll[at_.lot].home);
            at_ = {};
        }
    }
    void remember() {
        lots::Visit v = at_;
        v.who = g_who;
        if (!told_) v.lot = -1, v.spots = false;
        std::string t = v.text();
        if (t != text_) SetEnvironmentVariableA(kTold, t.c_str()), text_ = std::move(t);
    }
    // The game hears that the player left our lot, and then of its own garages near it again.
    void untell(int lot, uint32_t who) {
        if (!told_) return;
        if (at_.spots) say(o_leave, kAtSpots, lot, who);
        leave(lot, who);
        holdNeighbours(false);
        told_ = false;
    }
    // Whether our lot is the one to be filled, and not a garage of the game's the player is near too.
    bool oursFirst(float x, float y) {
        Neighbour near_[8];
        const int n = neighbours(near_);
        const float toOurs = lots::toSpaces(at_.lot, x, y);
        for (int i = 0; i < n; i++) {
            const Garage g = garageAt(near_[i].place, x, y);
            if (!lots::oursFirst(toOurs, g.metres, storedCars(kAll[at_.lot].item) > 0, near_[i].atSpots || near_[i].inside || storedCars(g.item) > 0, told_)) {
                if (told_) game::logf("the game's garage %08X is filled now, and not the lot by home %d: %.0f m to its spaces, %.0f m to ours", near_[i].place, kAll[at_.lot].home, g.metres, toOurs);
                return false;
            }
        }
        if (!told_ && n) game::logf("the lot by home %d is filled now, and not the game's garage %08X", kAll[at_.lot].home, near_[0].place);
        return true;
    }
    bool told_ = false;  // the game goes by our lot
    static constexpr const char* kTold = "ViceGarage-at";
    std::string text_;
    static void say(Moved f, uint32_t kind, int lot, uint32_t who) { f(kAll[lot].place, kind, who, kAll[lot].area); }
    static void leave(int lot, uint32_t who) { say(o_leave, kOnProperty, lot, who), say(o_leave, kNear, lot, who); }
    lots::Visit at_;
    ULONGLONG next_ = 0;
};

// The game's property list: which of our lots it knows, and which homes the player has. The story takes a home away again.
constexpr uint32_t kHomes[6] = {0, 0, 0x2BFC1C7D, 0x3BBF01DD, 0x5C9C70E7, 0x01C675FB};
struct Listed { int known = 0, home = 0; };
Listed listed() {
    Listed l;
    uint8_t* p = nullptr;
    uint16_t n = 0;
    if (!copy(&p, g_base + kList, 8) || !copy(&n, g_base + kList + 8, 2) || !p) return l;
    uint32_t r[kListStride / 4];
    bool has[6] = {};
    for (int i = 0; i < n; i++) {
        if (!copy(r, p + size_t(i) * kListStride, kListStride)) break;
        l.known += lots::byItem(r[0]) >= 0;
        for (int h = 2; h < 6; h++) has[h] |= r[0] == kHomes[h] && r[2] == 2;
    }
    l.home = lots::homeReached(has);
    return l;
}

}  // namespace

bool supported() { return host::gameBuild() == kBuild; }

bool start() {
    if (supported()) guardSaves();  // before anything that can take time
    lost_cars::start(), reserved::start();
    g_keeper = thread(keepRows);
    return g_keeper != nullptr;
}

void stop() {
    g_stop = true;
    if (!g_keeper) return;
    WaitForSingleObject(g_keeper, 2000);  // it takes our places out: before a newer copy puts its own in
    CloseHandle(g_keeper);
    g_keeper = nullptr;
    host::unlink();
}

void startEarly(uint8_t* gameBase, uint32_t build) {
    if (!gameBase || build != kBuild) return;
    if (const HANDLE h = CreateThread(nullptr, 0, earlyRoom, gameBase, 0, nullptr)) CloseHandle(h);
}

bool owned(int lot) { return ownsLot(lot); }
void carsChanged(uint32_t item) { g_refill.ask(item); }

void script() {
    for (bool told = false; !g_ready || !g_hooked; host::wait(0)) {
        family::keep(), names::speak();
        if (told || !g_off) continue;
        uint64_t half = 0;
        const uint64_t player = call(0x6471F11FF69D8A77ull, {}, &half);          // PLAYER_PED_ID
        if (!(call(0xD1F0E9882BD42914ull, {player, half}) & 0xFF)) continue;  // DOES_ENTITY_EXIST
        told = true;
        host::notify(TR("The garage is off. Cars parked in your lots are lost if the game saves now. Close the game without saving; vise.log says why."));
    }
    if (g_cars) game::logf("%d spots; %d kinds of cars fit in them", rules::kSpots, g_cars);
    if (!ours(kPlaces)) add(kPlaces);  // a hot reload mid-game: the older copy took ours out
    lots::HomeGate gate;
    bool noFlag[kLots] = {};
    AtLots at;
    Taken taken;
    at.goOn();
    int loads = g_loads, had = -1, homeWas = 0;
    ULONGLONG look = 0;
    ULONGLONG paintAgain = 0;  // when a picture may be tried again that VISE didn't take
    int starred[kLots] = {-1, -1, -1, -1};  // whether each lot's picture has the star
    for (;; host::wait(0)) {
        family::keep(), names::speak();
        favourites::keep();
        keepPlaces();
        if (loads != g_loads) {
            loads = g_loads;
            had = -1, homeWas = 0;
            for (auto& o : g_owned) o = false;
            for (auto& k : g_keep) k = true;
            menu::forget();
            look = 0;  // and which are owned now, at once
            gate.saveLoaded();
            for (bool& f : noFlag) f = false;
            at.saveLoaded();
            taken.forget();
            g_refill.forget(), cars::saveLoaded(), impound::saveLoaded(), place::saveLoaded(), icons::saveLoaded(), lost_cars::saveLoaded(), reserved::saveLoaded();
        }
        const ULONGLONG now = GetTickCount64();
        at.look(now);
        at.letGo();
        taken.look(now);
        if (gate.settled()) {
            bool own[kLots];
            for (int g = 0; g < kLots; g++) own[g] = g_owned[g];
            if (homeWas > 0) lost_cars::frame(g_base, {own, homeWas, ownsLot, giveBack});  // homeWas is only known once what is owned is
            if (homeWas > 0 && !lost_cars::bringing() && !cars::busy()) reserved::frame(g_base);
            cars::tick(g_base);
        }
        if (now < look) continue;
        look = now + 500;
        uint64_t half = 0;  // a handle is two values
        const uint64_t player = call(0x6471F11FF69D8A77ull, {}, &half);                        // PLAYER_PED_ID
        const bool playing = (call(0xD1F0E9882BD42914ull, {player, half}) & 0xFF) != 0 && ours(kPlaces);  // DOES_ENTITY_EXIST
        const Listed l = playing ? listed() : Listed{};
        const int home = gate.ask(now, playing, l.home);
        const bool sure = gate.settled();  // until then the game may still say what was owned in the save before
        if (!sure) had = -1;
        for (int g = 0; g < kLots; g++) {
            const bool was = g_owned[g];
            g_owned[g] = playing && ownsLot(g);
            if (had < 0 || was || !g_owned[g]) continue;  // had: those owned when the save was loaded are nothing new
            bool owned[kLots];
            for (int i = 0; i < kLots; i++) owned[i] = g_owned[i];
            lots::Settings s = settings::now();
            s.order = lots::bought(s.order, owned, g);
            settings::set(s);
        }
        for (int g = 0; g < kLots; g++) {
            g_keep[g] = !playing || g_owned[g];
        }
        if (!playing) continue;
        if (sure) {
            impound::keep(g_base, now);
            bool mine[kLots];
            for (int g = 0; g < kLots; g++) mine[g] = g_owned[g];
            place::keep(g_base, now, mine);
        }
        const unsigned lost = sure && ownedCount() < kLots ? lostLots(g_base) : 0;
        for (int g = 0; g < kLots; g++)
            if (sure && !menu::isDone(g) && (menu::wanted(g) || lost >> g & 1)) {  // free by the ini, or lost; sure: what is owned in this save is known
                const Can can = g_owned[g] ? Can::no : canGive();
                if (can == Can::soon) break;  // it stays wanted
                if (can == Can::yes && !menu::wanted(g)) game::logf("the lot by home %d was lost: it comes back", kAll[g].home);
                if (can == Can::yes) giveLot(g);
                else if (!g_owned[g]) game::logf("the lot by home %d not given: the game's type records were not found", kAll[g].home);
                menu::done(g);
                look = 0;
                break;
            }
        if (const int has = ownedCount(); sure && has != had) {
            had = has;
            game::logf("%d of %d lots owned, %d known to the game", has, kLots, l.known);
            for (int g = 0; g < kLots; g++)
                if (ownsLot(g)) game::logf("owned: the lot by home %d, %d spaces", kAll[g].home, kAll[g].count);
        }
        if (home && home != homeWas) {
            homeWas = home;
            game::logf("home %d reached", home);
        }
        bool owned[kLots];
        for (int g = 0; g < kLots; g++) owned[g] = g_owned[g];
        const lots::Order order = settings::now().order;
        for (int g = 0; g < kLots; g++)
            if (const int star = lots::rankOf(order, owned, g) == 1; star != starred[g] && now >= paintAgain) {
                if (pictures::show(g, star != 0)) starred[g] = star, realty::pictureChanged();
                else paintAgain = now + 30000;
                break;  // one at a time: it takes a moment
            }
        for (int g = 0; g < kLots; g++) icons::keep(g, home ? lots::iconFor(g_owned[g], lots::onSale(g, home)) : lots::iconFor(g_owned[g], false));
        for (int g = 0; g < kLots; g++) {
            if (!sure || !(lots::onSale(g, home) || g_owned[g])) continue;  // one got for free is in the app too
            if (listing::unlocked(g) < 0 && !noFlag[g]) {
                noFlag[g] = true;  // once for each save
                if (!listing::addFlag(g)) game::logf("the lot by home %d can't be in the app: the game's table of flags is not as expected", kAll[g].home);
            }
            if (listing::unlocked(g) == 0) {
                listing::unlock(g);
                game::logf("the lot by home %d is now in the app: %s", kAll[g].home, listing::unlocked(g) == 1 ? "yes" : "NO");
            }
        }
    }
}

}  // namespace property
