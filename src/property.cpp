#include "property.h"

#include <algorithm>
#include <cmath>
#include <atomic>
#include <cfloat>
#include <cstdint>
#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <cwchar>
#include <initializer_list>
#include <string>
#include <vector>

#include "bays.h"
#include "game.h"
#include "host.h"
#include "listing.h"
#include "icons.h"
#include "lots.h"
#include "names.h"
#include "family.h"
#include "menu.h"
#include "pictures.h"
#include "property_rules.h"
#include "realty.h"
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
uint8_t* g_placesWere;   // the game's own places while ours are in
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
void pointsNow(int lot, const lots::Settings& s);  // below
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
    const lots::Settings s = settings::now();
    const bool noseIn = s.noseIn != 0;
    const int index = static_cast<int>(&lot - kAll);
    float was[3];
    memcpy(was, spot + 0x10, sizeof(was));
    int n = 0;
    for (int i = 0; i < lot.count; i++) {
        uint8_t* p = points + 0x40 * n++;
        memcpy(p, spot, 0x40);
        at<uint32_t>(p) = rules::spotName(i);
        if (i == 0) pointsNow(index, s);
        const Bay& b = bays[lots::bayOf(s, index, i)];  // The car slot stands in the space the player chose for it
        put(p, b.x, b.y, b.z);
        at<float>(p + 0x20) = lots::heading(b.heading, noseIn) * 0.01745329252f;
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
    if (l.count >= rules::kSpots) return true;
    auto* slots = reinterpret_cast<Slot*>(memory(rules::kSpots * sizeof(Slot)));
    if (!slots) return false;
    for (int i = 0; i < rules::kSpots; i++) slots[i] = {rules::spotName(i), 1, 0xFFFFFFFF};
    std::sort(slots, slots + rules::kSpots, [](const Slot& a, const Slot& b) { return a.name < b.name; });
    setList(layout + 0x18, slots, rules::kSpots);
    return true;
}

bool priceSlots(uint8_t* row) {
    uint8_t* entry = memory(0x30 + rules::kSpots * sizeof(PriceSlot));
    if (!entry) return false;
    List l;
    auto* slots = reinterpret_cast<PriceSlot*>(entry + 0x30);
    if (!copy(entry, at<void*>(row + 0x20), 0x30) || at<uint32_t>(entry) != kSlotItem || !copy(&l.at, entry + 0x18, 8)) return release(entry), false;
    const uint32_t had = at<uint32_t>(entry + 0x10);  // 2, or more when another mod came first
    if (had >= static_cast<uint32_t>(rules::kSpots)) return release(entry), true;
    if (had < 2 || !copy(slots, l.at, had * sizeof(PriceSlot))) return release(entry), false;
    int n = static_cast<int>(had), missing[rules::kSpots];
    uint32_t names[rules::kSpots];
    for (int i = 0; i < n; i++) names[i] = slots[i].name;
    const int more = rules::missingSlots(names, n, missing);
    if (more < 0) return release(entry), false;
    for (int i = 0; i < more; i++) slots[n++] = {rules::spotName(missing[i]) ^ kSlotItem, rules::spotName(missing[i]), 0, 1, {}};
    std::sort(slots, slots + n, [](const PriceSlot& a, const PriceSlot& b) { return a.hash < b.hash; });
    at<uint32_t>(entry + 0x10) = at<uint32_t>(entry + 0x14) = static_cast<uint32_t>(n);
    at<void*>(entry + 0x18) = slots;
    at<void*>(row + 0x20) = entry;
    return n == rules::kSpots;
}

int g_cars;  // layouts of cars that fit our slots
bool carSlots(const uint8_t* rows, int n, uint32_t stride) {
    constexpr int kMost = 64;
    std::vector<uint8_t*> layouts;
    for (int i = 0; i < n; i++) layouts.push_back(*reinterpret_cast<uint8_t* const*>(rows + size_t(i) * stride + 8));
    std::sort(layouts.begin(), layouts.end());
    layouts.erase(std::unique(layouts.begin(), layouts.end()), layouts.end());
    auto* out = reinterpret_cast<uint32_t*>(memory(layouts.size() * (kMost + rules::kSpots) * 4));
    if (!out) return false;
    g_cars = 0;
    for (uint8_t* layout : layouts) {
        List l;
        uint32_t fits[kMost + rules::kSpots];
        if (!layout || !copy(&l, layout + 0x28, sizeof(l)) || l.count < rules::kGameSlots || l.count > kMost + rules::kSpots || !copy(fits, l.at, l.count * size_t(4)) ||
            !rules::fitsCars(fits, l.count)) continue;
        g_cars++;
        if (l.count > kMost) continue;  // done before: a hot reload
        if (const int m = rules::addSlots(fits, l.count, out)) {
            setList(layout + 0x28, out, m);
            out += m;
        }
    }
    return g_cars > 0;
}

// Another mod that adds garages can put its own, shorter list of slots back when both start at the same moment.
void slotsStill(int i, uint8_t* rows, int n, uint32_t stride) {
    const int g = i == kItems || i == kPrices ? rules::find(rows, n, stride, kSlotItem, kSlotItem).src : -1;
    if (g >= 0) i == kPrices ? priceSlots(rows + size_t(g) * stride) : layoutSlots(at<uint8_t*>(rows + size_t(g) * stride + 8));
}

bool moreSlots(int i, uint8_t* rows, int n, uint32_t stride) {
    const int g = rules::find(rows, n, stride, kSlotItem, kSlotItem).src;
    if (g < 0) return false;
    uint8_t* row = rows + size_t(g) * stride;
    return i == kPrices ? priceSlots(row) : layoutSlots(at<uint8_t*>(row + 8)) && carSlots(rows, n, stride);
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

    if ((i == kItems || i == kPrices) && !tower && !moreSlots(i, a, n[0], t.stride)) return release(a), no("its garages or cars are not as expected");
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
        g_placesWere = rows;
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
    if (!g_placesWere || !ours(kPlaces)) return;
    uint8_t* h = g_base + kTables[kPlaces].global;
    LONG n;
    memcpy(&n, g_placesWereN, 4);
    InterlockedExchange(&at<LONG>(h + 8), n);  // the shorter count first
    InterlockedExchange64(&at<LONG64>(h), reinterpret_cast<LONG64>(g_placesWere));
    g_placesWere = nullptr;
}

using Fn = void* (*)(void*, void*, void*, void*);
Fn o_build, o_free, o_exit;
void* hkBuild(void* a, void* b, void* c, void* d) {
    uint16_t before = 0, after = 0;
    copy(&before, g_base + kList + 8, 2);
    const auto places = [] {
        const AddLock lock;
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
Fn o_load;
void* hkLoad(void* a, void* b, void* c, void* d) {
    if (g_hooked && !g_stop) {
        const AddLock lock;
        bool late = false, all = true;
        for (int i = 0; i < kPlaces; i++)
            if (!ours(i)) late = true, all &= add(i, true);
        static int said = -1;  // it comes by several times for one save
        if (const int what = !all ? 2 : late; what != said) said = what, game::logf(!all ? "a save is read without our garages" : late ? "our garages went in just before the save was read" : "our garages were in before the save was read");
    }
    return o_load(a, b, c, d);
}
void forgetGame();  // The game's own places the player was near belong to the save that goes
void* hkFree(void* a, void* b, void* c, void* d) { takePlacesOut(); forgetGame(); g_loads++; return o_free(a, b, c, d); }
void* hkExit(void* a, void* b, void* c, void* d) { takePlacesOut(); return o_exit(a, b, c, d); }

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
// How the lots' points stand: g_placed counts the changes of a lot's points, g_shown is the count the cars standing there were put
// out with, g_shownAt when.
std::atomic<int> g_placed[kLots], g_shown[kLots];
std::atomic<ULONGLONG> g_shownAt[kLots];
std::atomic<uint64_t> g_placedStored[kLots];  // what placeSpaces put in g_stored, so that a move of the cars can take it back
// The space of each car slot as the lot's points have it: where the game puts a slot's car out.
SRWLOCK g_spaceLock = SRWLOCK_INIT;
uint8_t g_pointSpace[kLots][lots::kArrangeMost];
bool g_spacesKnown = false;
void pointsNow(int lot, const lots::Settings& s) {
    AcquireSRWLockExclusive(&g_spaceLock);
    if (!g_spacesKnown) {
        for (int g = 0; g < kLots; g++)
            for (int k = 0; k < lots::kArrangeMost; k++) g_pointSpace[g][k] = static_cast<uint8_t>(k);
        g_spacesKnown = true;
    }
    memcpy(g_pointSpace[lot], s.space[lot], sizeof(g_pointSpace[lot]));
    ReleaseSRWLockExclusive(&g_spaceLock);
}
void cameOut(int lot) { g_shown[lot] = g_placed[lot].load(), g_shownAt[lot] = GetTickCount64(); }
int slotIn(const uint8_t* space, int n, int bay) {
    for (int k = 0; k < n; k++)
        if (space[k] == bay) return k;
    return bay;
}

// Every car has a home space in its lot, kept for good, also while the player drives it. The game still
// puts a car away into the first free car slot of the lot, so each slot's point goes where the home of the car in it is, and the free
// slots go to spaces no car has. A car is known by its id in the registered cars (+0x28 and +0x2C, the same in every session).
// A home holds its space while its car is in this save's registered cars and not kept in another garage: a sold or wrecked car's
// space, and those of other saves' cars, are free. Kept in ViceGarage-cars.txt beside the plugin, with the car's name.
struct Home {
    uint64_t car;
    int8_t lot, space;
    int64_t seen;  // when last in the lot (seconds since 1970): the oldest go first when the list is full
    char name[48];
};
constexpr int kHomeRoom = 256;
SRWLOCK g_homesLock = SRWLOCK_INIT;
Home g_homes[kHomeRoom];
int g_homeCount = 0;
std::atomic<bool> g_homesDirty{false}, g_rearrange{false};
// What the last look at the registered cars found: each car, its lot (-1: none of ours), its slot in it (-1: none) and whether it is
// kept in a garage at all (a slot of any garage).
struct Seen { uint64_t car; int lot, slot; bool kept; };
constexpr int kSeenMost = 400;
Seen g_seen[kSeenMost];
int g_seenCount = 0;
uint64_t g_slotCar[kLots][lots::kArrangeMost];  // the car in each slot of each lot, 0: none

Home* homeOf(uint64_t car) {  // under the lock
    for (int i = 0; i < g_homeCount; i++)
        if (g_homes[i].car == car) return &g_homes[i];
    return nullptr;
}
Home* newHome(uint64_t car) {  // under the lock; the one seen longest ago makes room
    if (g_homeCount < kHomeRoom) return &(g_homes[g_homeCount++] = Home{car, -1, -1, 0, ""});
    int old = 0;
    for (int i = 1; i < g_homeCount; i++)
        if (g_homes[i].seen < g_homes[old].seen) old = i;
    return &(g_homes[old] = Home{car, -1, -1, 0, ""});
}
const Seen* seenCar(uint64_t car) {
    for (int i = 0; i < g_seenCount; i++)
        if (g_seen[i].car == car) return &g_seen[i];
    return nullptr;
}
std::wstring homesFile() { return settings::folder() + L"\\ViceGarage-cars.txt"; }
void loadHomes() {
    FILE* f = nullptr;
    if (_wfopen_s(&f, homesFile().c_str(), L"rb") || !f) return;
    char line[200];
    AcquireSRWLockExclusive(&g_homesLock);
    while (fgets(line, sizeof(line), f) && g_homeCount < kHomeRoom) {
        unsigned long long car = 0;
        int home = 0, space = 0, at = 0;
        long long seen = 0;
        if (sscanf_s(line, "car %llx home %d space %d seen %lld name %n", &car, &home, &space, &seen, &at) != 4 || !car || home < 2 || home >= 2 + kLots ||
            space < 1 || space > lots::arranged(home - 2) || homeOf(car))
            continue;
        Home& h = g_homes[g_homeCount++] = Home{car, static_cast<int8_t>(home - 2), static_cast<int8_t>(space - 1), seen, ""};
        if (at > 0) {
            snprintf(h.name, sizeof(h.name), "%s", line + at);
            h.name[strcspn(h.name, "\r\n")] = 0;
        }
    }
    const int n = g_homeCount;
    ReleaseSRWLockExclusive(&g_homesLock);
    fclose(f);
    game::logf("%d cars with a home space known", n);
}
void saveHomes() {  // from the mod's own thread
    if (!g_homesDirty.exchange(false) || settings::folder().empty()) return;
    std::string text = "; ViceGarage: the home space of each car in your lots, by the car's id. Delete a line to free its space.\r\n";
    AcquireSRWLockShared(&g_homesLock);
    for (int i = 0; i < g_homeCount; i++) {
        const Home& h = g_homes[i];
        if (h.lot < 0) continue;
        char line[160];
        snprintf(line, sizeof(line), "car %016llX home %d space %d seen %lld name %s\r\n", static_cast<unsigned long long>(h.car), h.lot + 2, h.space + 1,
                 static_cast<long long>(h.seen), h.name);
        text += line;
    }
    ReleaseSRWLockShared(&g_homesLock);
    const std::wstring file = homesFile(), fresh = file + L".new";
    FILE* f = nullptr;
    if (_wfopen_s(&f, fresh.c_str(), L"wb") || !f) return;
    const bool whole = fwrite(text.data(), 1, text.size(), f) == text.size();
    if (fclose(f) == 0 && whole) MoveFileExW(fresh.c_str(), file.c_str(), MOVEFILE_REPLACE_EXISTING);
}

// Which car holds each space of a lot now (0: none): the homes of cars that are in this save and not kept in another garage.
void holders(int g, uint64_t (&held)[lots::kArrangeMost]) {  // under the lock
    for (uint64_t& h : held) h = 0;
    for (int i = 0; i < g_homeCount; i++) {
        const Home& h = g_homes[i];
        if (h.lot != g || h.space < 0) continue;
        const Seen* s = seenCar(h.car);
        if (!s || (s->kept && s->lot != g)) continue;
        if (!held[h.space]) held[h.space] = h.car;
    }
}

// From the last look at the registered cars: new cars get a home, cars kept elsewhere lose theirs, and each lot's slots go where
// the homes are. Script thread.
void arrangeLots(const bool (&owned)[kLots]) {
    lots::Settings s = settings::now();
    bool moved = false;
    const int64_t now = _time64(nullptr);
    AcquireSRWLockExclusive(&g_homesLock);
    for (int i = 0; i < g_homeCount; i++) {  // kept in another garage now: its space is free for good
        Home& h = g_homes[i];
        const Seen* c = h.lot >= 0 ? seenCar(h.car) : nullptr;
        if (c && c->kept && c->lot != h.lot) {
            game::logf("homes: a car of the lot by home %d is kept in another garage now: space %d is free", kAll[h.lot].home, h.space + 1);
            h.lot = h.space = -1, g_homesDirty = true;
        }
    }
    for (int g = 0; g < kLots; g++) {
        const int n = lots::arranged(g);
        if (!owned[g] || !n) continue;
        uint64_t held[lots::kArrangeMost];
        holders(g, held);
        // The cars in the lot without a home (or whose space another car holds): the space their slot stands in now, if free, else the
        // first free one.
        for (int slot = 0; slot < n; slot++) {
            const uint64_t car = g_slotCar[g][slot];
            if (!car) continue;
            Home* h = homeOf(car);
            if (h && h->lot == g && h->space >= 0 && held[h->space] == car) {
                if (h->seen != now) h->seen = now;
                continue;
            }
            int space = lots::bayOf(s, g, slot);
            if (held[space]) {
                space = -1;
                for (int b = 0; b < n && space < 0; b++)
                    if (!held[b]) space = b;
            }
            if (space < 0) continue;  // every space has a car: it stays where it is
            if (!h) h = newHome(car);
            h->lot = static_cast<int8_t>(g), h->space = static_cast<int8_t>(space), h->seen = now;
            held[space] = car, g_homesDirty = true;
            game::logf("homes: a car in the lot by home %d has space %d as its home", kAll[g].home, space + 1);
        }
        // The slots: a car's slot to its home, the free slots to the free spaces first, then to those of the cars that are out.
        uint8_t want[lots::kArrangeMost];
        bool used[lots::kArrangeMost] = {};
        bool done[lots::kArrangeMost] = {};
        for (int slot = 0; slot < n; slot++)
            if (const uint64_t car = g_slotCar[g][slot]) {
                const Home* h = homeOf(car);
                if (h && h->lot == g && h->space >= 0 && held[h->space] == car && !used[h->space])
                    want[slot] = static_cast<uint8_t>(h->space), used[h->space] = done[slot] = true;
            }
        for (int pass = 0; pass < 2; pass++)
            for (int slot = 0; slot < n; slot++) {
                if (done[slot] || (pass == 0 && g_slotCar[g][slot])) continue;  // the slots with a car of no home last
                for (int round = 0; round < 2 && !done[slot]; round++)
                    for (int b = 0; b < n && !done[slot]; b++)
                        if (!used[b] && (round == 1 || !held[b])) want[slot] = static_cast<uint8_t>(b), used[b] = done[slot] = true;
            }
        if (memcmp(want, s.space[g], size_t(n))) {
            memcpy(s.space[g], want, size_t(n)), moved = true;
            game::logf("homes: the slots of the lot by home %d go to their cars' homes", kAll[g].home);
        }
    }
    ReleaseSRWLockExclusive(&g_homesLock);
    if (moved) settings::set(s);
}
thread_local int t_from = -1;       // the lot the ordered car comes from, during the search for a spot
thread_local int t_to = -1;         // and where that search sends the other one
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
    return t_from < 0 || (kTestFull >> t_from & 1) ? lots::chooseLot(order, owned, room) : lots::putAway(order, owned, room, t_from);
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
struct Arrival { uint32_t kind, who, area; bool in; };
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
        if (a.kind == kind) a = {kind, who, area, f == o_enter};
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
void forgetTower() {
    AcquireSRWLockExclusive(&g_towerLock);
    for (Arrival& a : g_arrivals) a.in = false;
    ReleaseSRWLockExclusive(&g_towerLock);
}
constexpr uint32_t kGarageArea = 0x6622AA8C;  // the copied garage's inside, which our parking points still name
std::atomic<uint32_t> g_who{0};      // the character played, as the game last said for any place. 0: it has not said yet
std::atomic<uint32_t> g_visitor{0};  // the character near the tower, 0 for nobody. Not by its area: some bays lie outside it
// Which of the game's own places the player is near, as the game last said, to hand an arrival over.
constexpr int kGamePlaces = 8;
struct GameNear { uint32_t place = 0; Arrival in[4] = {{kNear}, {kOnProperty}, {kAtSpots}, {kInGarage}}; };
GameNear g_gameNear[kGamePlaces];
SRWLOCK g_gameLock = SRWLOCK_INIT;
void noteGame(uint32_t place, uint32_t kind, uint32_t who, uint32_t area, bool in) {
    if (place == kTowerPlace || lots::byPlace(place) >= 0) return;
    AcquireSRWLockExclusive(&g_gameLock);
    GameNear *slot = nullptr, *spare = nullptr;
    for (GameNear& g : g_gameNear) {
        bool any = false;
        for (const Arrival& a : g.in) any |= a.in;
        if (g.place == place) slot = &g;
        else if (!spare && !any) spare = &g;
    }
    if (!slot && in && spare) *spare = GameNear{}, spare->place = place, slot = spare;
    if (slot)
        for (Arrival& a : slot->in)
            if (a.kind == kind) a = {kind, who, area, in};
    ReleaseSRWLockExclusive(&g_gameLock);
}
int gameNear(GameNear (&out)[kGamePlaces]) {  // those the player is near
    int n = 0;
    AcquireSRWLockShared(&g_gameLock);
    for (const GameNear& g : g_gameNear)
        if (g.place && g.in[0].in) out[n++] = g;
    ReleaseSRWLockShared(&g_gameLock);
    return n;
}
void forgetGame() {
    AcquireSRWLockExclusive(&g_gameLock);
    for (GameNear& g : g_gameNear) g = GameNear{};
    ReleaseSRWLockExclusive(&g_gameLock);
}
void hkEnter(uint32_t place, uint32_t kind, uint32_t who, uint32_t area) {
    noteGame(place, kind, who, area, true);
    tell(o_enter, place, kind, who, area);
    if (kind == kNear) g_who = who;
    if (place == kTowerPlace) g_visitor = who;
}
void hkLeave(uint32_t place, uint32_t kind, uint32_t who, uint32_t area) {
    noteGame(place, kind, who, area, false);
    tell(o_leave, place, kind, who, area);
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
void (*o_makeCarRoom)();
void hkMakeCarRoom() {
    constexpr uint32_t kWanted = 400;  // the lots, the game's garages and those of other mods
    uint8_t* sizes = at<uint8_t*>(g_base + kSizes);
    uint32_t* size = sizes ? rules::sizeOf(at<rules::SizeNode**>(sizes + 8), at<uint32_t>(sizes + 0x10), kCarRoomName) : nullptr;
    const uint32_t had = size ? *size : 0;
    if (had && had < kWanted) *size = kWanted;
    o_makeCarRoom();
    uint8_t* room = at<uint8_t*>(g_base + kCarRoom);
    game::logf("the game has room for %u registered cars now, instead of %u", room ? at<uint32_t>(room + 0xC) : 0, had);
}
void moreCars() {
    uint8_t* room = nullptr;
    uint32_t n = 0;
    if (copy(&room, g_base + kCarRoom, 8) && room) {  // after a reload, or when we come too late
        if (copy(&n, room + 0xC, 4) && n < 400) game::logf("the game has room for only %u registered cars: ViceGarage has to be there when it starts", n);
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
        if (!copy(b, g_base + i.at, i.len) || rules::checksum(b, i.len) != i.sum)
            return game::logf("the delivery app's lists keep their room for 32: another mod uses the same game code (more than about 35 cars can crash it)");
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
    if (const char* why = free(kLoadItems) ? host::hook(kLoadItems.at, p(&hkLoad), reinterpret_cast<void**>(&o_load)) : "its code is not what was expected")
        game::logf("our garages may come too late for a save: %s", why);
    if (!free(kSetup) || !untouched(kMakeSetup) || !untouched(kGameMemory)) game::logf("only 8 stored cars can be put out at once: the game's code for it is not what was expected");
    else if (const char* why = host::hook(kSetup.at, p(&hkSetup), reinterpret_cast<void**>(&o_setup))) game::logf("only 8 stored cars can be put out at once: %s", why);
    if (const char* why = names::add(g_base)) game::logf("the lots have no names in the realty app: %s", why);
    if (const char* why = icons::answer(g_base)) game::logf("the app's buttons don't work for the lots: %s", why);
    else if (const char* no = icons::onMap(g_base)) game::logf("the map can't go to the lots: %s", no);
    if (const char* why = realty::add(g_base, isOwned, makeFirst)) game::logf("the realty app has no Set Priority: %s", why);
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
// Each car slot's point in the space of the car in it (its home, or a space no car has), the way round the player chose. The game
// looks there each time it puts a car out; the cars that stand in a lot already are put out anew once the player is away from its
// spaces, or moved there at once (Guard). Only the lots whose points changed.
void placeSpaces(const lots::Settings& s) {
    const Table& t = kTables[kPlaces];
    uint16_t n = 0;
    if (!copy(&n, holder(t) + t.count, 2)) return;
    for (int g = 0; g < kLots; g++)
        for (int i = 0; i < n; i++) {
            uint8_t* row = g_rows[kPlaces] + size_t(i) * t.stride;
            if (at<uint32_t>(row) != kAll[g].place) continue;
            uint8_t* points = at<uint8_t*>(row + 0x58);
            bool changed = false;
            for (int k = 0; k < kAll[g].count; k++) {
                uint8_t* p = points + k * 0x40;
                if (at<uint32_t>(p) != rules::spotName(k)) continue;
                const Bay& b = kAll[g].bays[lots::bayOf(s, g, k)];
                const float heading = lots::heading(b.heading, s.noseIn != 0) * 0.01745329252f;
                if (at<float>(p + 0x10) == b.x && at<float>(p + 0x14) == b.y && at<float>(p + 0x18) == b.z && at<float>(p + 0x20) == heading) continue;
                at<float>(p + 0x10) = at<float>(p + 0x1C) = b.x;
                at<float>(p + 0x14) = b.y;
                at<float>(p + 0x18) = b.z;
                at<float>(p + 0x20) = heading;
                changed = true;
            }
            pointsNow(g, s);
            if (!changed) continue;
            g_placed[g]++;
            const uint64_t stamp = GetTickCount64();
            g_placedStored[g] = stamp, g_stored[g] = stamp;
            game::logf("the spaces of the lot by home %d are set anew", kAll[g].home);
        }
}

DWORD WINAPI keepRows(void* module) {
    settings::load(module);
    loadHomes();
    while (!ended() && !(g_base = host::gameBase())) Sleep(10);
    if (g_base && host::gameBuild() == kBuild) {
        moreCars();  // first: the game does not wait
        widerAppLists();
        const bool parq = letParqGoFirst();
        g_hooked = hook();
        g_off = !g_hooked;
        if (g_hooked && parq) game::logf("Parq is here too: ours is in front of its hooks");
        if (!g_hooked) game::logf("another copy or mod is using the same game code, so the garage is off");
#ifdef VG_TEST_LATE  // a test build: this thread sleeps while the save is read
        while (g_hooked && !ended() && !ours(kItems)) Sleep(100);
#endif
        ULONGLONG waiting = GetTickCount64(), told = 0;  // since when, and when the log last said why
        bool noSave = false;  // the log said that the game has no tables yet, as at the title screen
        lots::Settings placed = settings::now();  // what the points stand by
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
            if (const lots::Settings s = settings::now(); ours(kPlaces) && (s.noseIn != placed.noseIn || memcmp(s.space, placed.space, sizeof(s.space))))
                placeSpaces(s), placed = s;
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
            saveHomes();
            Sleep(5);
        }
        settings::save();
        saveHomes();
        g_ready = false;
        giveRowsBack();
        takePlacesOut();  // VISE takes our hooks out itself, and keeps the module loaded
    }
    FreeLibraryAndExitThread(static_cast<HMODULE>(module), 0);
}

// ---- handing it out ----
uint64_t call(uint64_t id, std::initializer_list<uint64_t> args, uint64_t* second = nullptr) { return host::native(id, args, second); }
uint64_t s32(int32_t v) { return static_cast<uint64_t>(static_cast<int64_t>(v)); }
// How many cars stand in each lot, from the game's pool of registered cars (made at 0x5D19040 with 0x16CBE00: +0 the records, 0x88
// bytes each, +0xC how many, +0x28 a mark for each record: in use when it has all the bits of +0x30; a free one keeps what its car had).
// A record of a car kept in a lot has the lot's item at +0x70 (and at +0x54 the car slot it is in); the
// car's id is at +0x24 (0x80000000, then the id's low and high half).
void countCars(int (&n)[kLots]) {
    for (int& k : n) k = 0;
    static Seen seen[kSeenMost];
    int seenN = 0;
    uint64_t slotCar[kLots][lots::kArrangeMost] = {};
    uint8_t* room = nullptr;
    if (!copy(&room, g_base + kCarRoom, 8) || !room) return;
    uint8_t* records = nullptr;
    uint8_t* marks = nullptr;
    uint32_t size = 0, count = 0, inUse = 0;
    if (!copy(&records, room, 8) || !copy(&size, room + 8, 4) || !copy(&count, room + 0xC, 4) || !copy(&marks, room + 0x28, 8) ||
        !copy(&inUse, room + 0x30, 4) || !records || !marks || !inUse || size != 0x88 || count > 1000)
        return;
    for (uint32_t i = 0; i < count; i++) {
        uint32_t mark = 0;
        if (!copy(&mark, marks + size_t(i) * 4, 4)) break;
        if ((mark & inUse) != inUse) continue;  // a free record: of a car that was taken out, sold or put elsewhere
        uint32_t r[0x88 / 4];
        if (!copy(r, records + size_t(i) * 0x88, sizeof(r))) break;
        const uint64_t car = r[0x24 / 4] == 0x80000000u ? (uint64_t(r[0x2C / 4]) << 32 | r[0x28 / 4]) : 0;  // the car's id
        int carLot = -1, carSlot = -1;
        for (int g = 0; g < kLots; g++)
            if (r[0x70 / 4] == kAll[g].item) carLot = g;
        if (carLot >= 0)
            for (int k = 0; k < lots::kArrangeMost && carSlot < 0; k++)
                if (r[0x54 / 4] == rules::spotName(k)) carSlot = k;
        if (car && seenN < kSeenMost) {
            bool dup = false;
            for (int k = 0; k < seenN && !dup; k++) dup = seen[k].car == car;
            if (!dup) seen[seenN++] = {car, carLot, carSlot, r[0x54 / 4] != 0};
        }
        if (car && carLot >= 0 && carSlot >= 0 && carSlot < lots::arranged(carLot)) slotCar[carLot][carSlot] = car;
        if (carLot >= 0) n[carLot]++;
    }
    AcquireSRWLockExclusive(&g_homesLock);
    memcpy(g_seen, seen, size_t(seenN) * sizeof(Seen)), g_seenCount = seenN;
    for (int g = 0; g < kLots; g++)
        for (int k = 0; k < lots::kArrangeMost; k++) {
            if (g_slotCar[g][k] != slotCar[g][k] && slotCar[g][k])
                game::logf("homes: lot by home %d, car slot %d: car %016llX", kAll[g].home, k, static_cast<unsigned long long>(slotCar[g][k]));
            g_slotCar[g][k] = slotCar[g][k];
        }
    ReleaseSRWLockExclusive(&g_homesLock);
}
bool ownsLot(int g) {
    for (int32_t who : {kOwnerA, kOwnerB})
        if (static_cast<int>(call(0x0368842118780FA2ull, {s32(who), kAll[g].item, 1})) > 0) return true;
    return false;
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

// The game puts the stored cars out frozen, and lets them go when it hears that the player came into the garage itself. The tower
// has no such area, so we say it when the player gets into a frozen car there. And that they left again as soon as the car is
// free: until then the game makes the player drive slowly, as in its own garages.
bool inFrozenCar() {
    uint64_t half = 0, carHalf = 0;
    const uint64_t player = call(0x6471F11FF69D8A77ull, {}, &half);                         // PLAYER_PED_ID
    const uint64_t car = call(0xE5D157829F6B52FEull, {player, half, 0}, &carHalf);      // GET_VEHICLE_PED_IS_USING
    return (car || carHalf) && (call(0xA848BFF0F7C2B682ull, {car, carHalf}) & 0xFF) != 0;  // _IS_ENTITY_FROZEN
}
void letCarsGo(uint32_t place, uint32_t who) {
    static ULONGLONG next = 0;
    if (!who || GetTickCount64() < next) return;
    next = GetTickCount64() + 100;
    if (!ours(kPlaces) || !inFrozenCar()) return;
    o_enter(place, kInGarage, who, kGarageArea);
    bool frozen = true;
    for (const ULONGLONG end = GetTickCount64() + 2000; frozen && GetTickCount64() < end; frozen = inFrozenCar()) host::wait(0);
    o_leave(place, kInGarage, who, kGarageArea);
    game::logf(frozen ? "the game did not let the stored car go" : "the stored cars can be driven");
    if (frozen) next = GetTickCount64() + 5000;
}

// The lots without an area on the map: says to the game what it says by itself at the tower, when the player comes and goes.
class AtLots {
public:
    // After a hot reload: the game goes by what the copy before told it, so this one goes on from there. Without that the game counts
    // the player as still at that lot and puts no car out there again. Windows keeps the text for as long as the game runs.
    void goOn() {
        char t[40] = "";
        if (!GetEnvironmentVariableA(kTold, t, sizeof(t)) || !at_.read(t)) return;
        if (!g_who) g_who = at_.who;
        if (at_.lot >= 0) game::logf("the player was at the lot by home %d already", kAll[at_.lot].home);
    }
    void saveLoaded() { at_ = {}, remember(), forgetTower(), ours_ = false, reclaim_ = false, gameWas_ = 0; }
    void look(ULONGLONG now) {
        tellGame(now);
        remember();
    }
    void letGo() const {
        if (at_.lot >= 0) letCarsGo(kAll[at_.lot].place, at_.who);
        else letCarsGo(kAll[kTower].place, g_visitor);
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
        int here = lots::nearLot(p[0], p[1], at_.lot);
        if (here >= 0 && !g_owned[here]) here = -1;
        // Who is played comes from the game, which says so at any place of its own. After a change of character the first one leaves.
        const lots::Visit::Say change = at_.look(here, g_who);
        if (change.left >= 0) {
            if (at_.spots) say(o_leave, kAtSpots, change.left, change.by), sayInGarage(false, change.left, change.by);
            leave(change.left, change.by);
            at_.spots = false;
            game::logf("the player left the lot by home %d", kAll[change.left].home);
        }
        if (change.left >= 0 || change.came >= 0) step_ = 0;
        if (change.came >= 0) {
            g_stored[change.came] = 0;
            cameOut(change.came);
            say(o_enter, kNear, change.came, at_.who);
            say(o_enter, kOnProperty, change.came, at_.who);
            game::logf("the player is at the lot by home %d, %.0f m from its nearest space", kAll[change.came].home, toNearestSpace(change.came, p[0], p[1]));
            GameNear close[kGamePlaces];
            // A garage of the game's the player is near already keeps the arrival, and ours is left empty. So is ours when the player
            // stands in its spaces (a save loaded there): the game puts no car where the player is. Both are put right once away from them.
            gameWas_ = gameNear(close);
            ours_ = gameWas_ == 0 && !lots::atSpaces(change.came, p[0], p[1], true);
        }
        if (at_.lot < 0) return;
        if (const bool spots = lots::atSpaces(at_.lot, p[0], p[1], at_.spots); spots != at_.spots) {
            at_.spots = spots;
            if (step_ != 1 && step_ != 3) {  // else the game hears it when ours comes
                say(spots ? o_enter : o_leave, kAtSpots, at_.lot, at_.who);
                // Among the spaces counts as in the garage, as walking into one of the game's: the game then
                // marks the parked cars on the minimap (a car with a P) and lets them go.
                sayInGarage(spots, at_.lot, at_.who);
            }
        }
        steps(now);
        // A garage of the game's the player comes near after ours was told takes the arrival from ours. It is taken back as when the
        // game's came first, also among the spaces.
        if (GameNear close[kGamePlaces]; step_ == 0) {
            const int near_ = gameNear(close);
            if (ours_ && near_ > gameWas_) {
                ours_ = false, reclaim_ = true;
                game::logf("a garage of the game's took the arrival after the lot by home %d had it: taken back", kAll[at_.lot].home);
            }
            gameWas_ = near_;
        }
        if (const float d = toNearestSpace(at_.lot, p[0], p[1]); step_) {
        } else if (!ours_ && (reclaim_ || !at_.spots) && d < kTakeOverM) {
            ours_ = hand(true, now);
            if (ours_) reclaim_ = false;
        }
        else if (ours_ && d > kGiveBackM && hand(false, now)) ours_ = false;
        // The game puts the stored cars out on arrival only. One stored since then needs another arrival, which the next look is.
        if (lots::putOutAnew(g_stored[at_.lot], now, at_.spots)) {
            leave(at_.lot, at_.who);
            game::logf("the cars at the lot by home %d changed: put out anew", kAll[at_.lot].home);
            cameOut(at_.lot);
            at_ = {};
        }
    }
    void remember() {
        lots::Visit v = at_;
        v.who = g_who;
        std::string t = v.text();
        if (t != told_) SetEnvironmentVariableA(kTold, t.c_str()), told_ = std::move(t);
    }
    int gameWas_ = 0;        // how many garages of the game's the player was near when last looked
    bool reclaim_ = false;   // one of those took the arrival from ours: take it back, also among the spaces
    static constexpr const char* kTold = "ViceGarage-at";
    std::string told_;
    static void say(Moved f, uint32_t kind, int lot, uint32_t who) { f(kAll[lot].place, kind, who, kAll[lot].area); }
    static void sayInGarage(bool in, int lot, uint32_t who) { (in ? o_enter : o_leave)(kAll[lot].place, kInGarage, who, kGarageArea); }
    static void leave(int lot, uint32_t who) { say(o_leave, kOnProperty, lot, who), say(o_leave, kNear, lot, who); }
    static float toNearestSpace(int lot, float x, float y) {
        float least = 1e9f;
        for (int i = 0; i < kAll[lot].count; i++) least = (std::min)(least, std::hypot(kAll[lot].bays[i].x - x, kAll[lot].bays[i].y - y));
        return least;
    }
    // The game sets up one garage at a time (as at the tower, issue #4). A garage of its own close to one of our lots (home 2's own
    // garage, 118 m from the Taco Bomb lot) that the player came near first, as when a save loads at home, keeps the arrival, and ours
    // stays empty; so does one the player comes near after ours. So near our spaces ours takes it over, and gives it back further away.
    static constexpr float kTakeOverM = 110, kGiveBackM = 125;  // home 2's house is 118 to 127 m from the Taco Bomb lot's spaces
    // In steps, as when it worked by driving away: the game first hears that the player left both, then, once it has let go of its own,
    // that they came to the one that should have it, and only after that the other again (the game keeps the one it set up first).
    static constexpr ULONGLONG kLetGoMs = 2000, kSettleMs = 4000;
    bool hand(bool toOurs, ULONGLONG now) {  // whether it was begun
        snapN_ = gameNear(snap_);
        if (!snapN_ && !toOurs) return false;
        const int lot = at_.lot;
        const uint32_t who = at_.who;
        for (int g = 0; g < snapN_; g++)
            for (int i = 3; i >= 0; i--)
                if (snap_[g].in[i].in) o_leave(snap_[g].place, snap_[g].in[i].kind, snap_[g].in[i].who, snap_[g].in[i].area);
        if (at_.spots) say(o_leave, kAtSpots, lot, who), sayInGarage(false, lot, who);
        leave(lot, who);
        step_ = toOurs ? 1 : 3, stepAt_ = now + kLetGoMs, stepLot_ = lot;
        if (!snapN_) game::logf("the lot by home %d was left empty: its cars are put out in %llu s", kAll[lot].home, kLetGoMs / 1000);
        else game::logf(toOurs ? "the lot by home %d takes the arrival over from the game's garage %08X: its cars are put out in %llu s" : "the lot by home %d gives the arrival back to the game's garage %08X", kAll[lot].home, snap_[0].place, kLetGoMs / 1000);
        return true;
    }
    void sayOurs() {
        say(o_enter, kNear, at_.lot, at_.who), say(o_enter, kOnProperty, at_.lot, at_.who);
        if (at_.spots) say(o_enter, kAtSpots, at_.lot, at_.who), sayInGarage(true, at_.lot, at_.who);
    }
    void sayTheirs() const {
        for (int g = 0; g < snapN_; g++)
            for (const Arrival& a : snap_[g].in)
                if (a.in) o_enter(snap_[g].place, a.kind, a.who, a.area);
    }
    void steps(ULONGLONG now) {  // 1: ours comes, 2: then theirs again. 3: theirs comes, 4: then ours again
        if (!step_ || now < stepAt_) return;
        if (at_.lot != stepLot_) { step_ = 0; return; }  // the player left that lot meanwhile
        switch (step_) {
            case 1: sayOurs(), game::logf("the game was told the player came to the lot by home %d", kAll[at_.lot].home); break;
            case 2: sayTheirs(); break;
            case 3: sayTheirs(); break;
            case 4: sayOurs(); break;
        }
        step_ = step_ == 1 || step_ == 3 ? step_ + 1 : 0, stepAt_ = now + kSettleMs;
    }
    GameNear snap_[kGamePlaces];
    int snapN_ = 0, step_ = 0, stepLot_ = -1;
    ULONGLONG stepAt_ = 0;
    lots::Visit at_;
    ULONGLONG next_ = 0;
    bool ours_ = false;  // whether the game set up our lot, and not a garage of its own the player is near too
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

bool owned(int lot) { return ownsLot(lot); }
int lotCars(int lot, LotCar* out, int room) {
    int n = 0;
    if (lot < 0 || lot >= kLots) return 0;
    AcquireSRWLockShared(&g_homesLock);
    for (int i = 0; i < g_homeCount && n < room; i++) {  // in the order the cars got their homes: a row stays with its car
        const Home& h = g_homes[i];
        if (h.lot != lot || h.space < 0) continue;
        const Seen* s = seenCar(h.car);
        if (!s || (s->kept && s->lot != lot)) continue;
        LotCar& c = out[n++];
        c.car = h.car, c.space = h.space, c.parked = s->lot == lot && s->slot >= 0;
        snprintf(c.name, sizeof(c.name), "%s", h.name);
    }
    ReleaseSRWLockShared(&g_homesLock);
    return n;
}
void moveCar(int lot, uint64_t car, int step) {
    const int n = lots::arranged(lot);
    if (!n) return;
    AcquireSRWLockExclusive(&g_homesLock);
    Home* h = homeOf(car);
    if (h && h->lot == lot && h->space >= 0) {
        uint64_t held[lots::kArrangeMost];
        holders(lot, held);
        const int to = (h->space + step + n) % n;
        if (held[to])
            if (Home* other = homeOf(held[to])) other->space = h->space;
        h->space = static_cast<int8_t>(to);
        g_homesDirty = true, g_rearrange = true;
    }
    ReleaseSRWLockExclusive(&g_homesLock);
}

// The cars that stand in an owned lot can't be damaged or pushed: all but the player's active car, the one they drove last. Doors,
// the trunk and the radio still work. A car the player takes the wheel of is free; the one before is held again. The game finds a car
// on each space; one with someone at its wheel that is not the player is left alone. Each car is known (its id in the registered cars)
// from when the lot puts it out, or by its name when the player drove it in, and goes to its home space when the app says so.
class Guard {
public:
    void saveLoaded() { kept_ = 0, tags_ = driven_ = pins_ = 0, lot_ = -1, lastDriven_ = {}, driving_ = {}; }
    // Every frame: the cars the player drove before, held again (the game sets up its car in use anew, it seems).
    void everyFrame(ULONGLONG now) {
        if (lot_ < 0) return;
        for (int k = 0; k < driven_; k++) {
            const Car& c = drivenList_[k].car;
            if (c == lastDriven_ || c == driving_) continue;
            uint64_t dh = 0;
            if (call(0x8F49AC9944BF22DDull, {c.a, c.b, s32(-1)}, &dh) || dh) continue;  // GET_PED_IN_VEHICLE_SEAT: someone at the wheel
            float q[3];
            if (!where(c, q)) continue;
            hold(c);
        }
    }
    void look(ULONGLONG now, const bool (&owned)[kLots]) {
        if (now < next_) return;
        next_ = now + 400;
        uint64_t half = 0, z = 0;
        const uint64_t player = call(0x6471F11FF69D8A77ull, {}, &half);              // PLAYER_PED_ID
        const uint64_t xy = call(0x6C660BB25792A0F9ull, {player, half, 0}, &z);  // GET_ENTITY_COORDS
        float p[2];
        memcpy(p, &xy, sizeof(p));
        if (p[0] == 0 && p[1] == 0) return;
        int lot = -1;
        for (int g = 0; g < kLots && lot < 0; g++) {
            if (!owned[g] || g == kTower) continue;
            for (int i = 0; i < kAll[g].count && lot < 0; i++) {
                const float dx = kAll[g].bays[i].x - p[0], dy = kAll[g].bays[i].y - p[1];
                if (dx * dx + dy * dy < kNearM * kNearM) lot = g;
            }
        }
        if (lot != lot_) {
            lot_ = lot, kept_ = 0, tags_ = pins_ = 0;  // the cars the player drove are kept: they may come back with them
            saidUnknown_ = false;
            if (lot >= 0) game::logf("guard: at the lot by home %d", kAll[lot].home);
            else game::logf("guard: away from the lots");
        }
        if (lot < 0) return;
        // The car the player drives is never held, nor the one they drove last (it stands where they left it, it is no stored car).
        {
            Car mine{}, driving{};
            mine.a = call(0xE5D157829F6B52FEull, {player, half, 0}, &mine.b);  // GET_VEHICLE_PED_IS_USING
            if (mine.a || mine.b) {
                uint64_t dh = 0;
                const uint64_t driver = call(0x8F49AC9944BF22DDull, {mine.a, mine.b, s32(-1)}, &dh);  // GET_PED_IN_VEHICLE_SEAT: the wheel
                if (driver == player && dh == half) {
                    driving = mine;
                    if (!(mine == lastDriven_)) lastDriven_ = mine, letGo(mine);  // the active car now
                }
            }
            // Out of a car the player drove: where they left it in the lot is its home now (a car whose home that was gets this one's
            // old home). Left off the spaces, it stays where it is until the app gives it another home.
            if ((driving_.a || driving_.b) && !(driving == driving_)) leftByHand(lot, driving_);
            driving_ = driving;
        }
        if (const int shown = g_shown[lot]; shown != shown_) shown_ = shown, tags_ = 0;  // put out anew: other cars, known anew
        forgetGone();
        for (int k = 0; k < driven_; k++) {  // a car the player drove that is not known yet: by its name, now that more cars are known
            float q[3];
            if (!drivenList_[k].id && where(drivenList_[k].car, q)) drivenList_[k].id = byName(drivenList_[k].car, true);
        }
        Car seen[kMost], onBay[kMost] = {};
        int n = 0;
        for (int i = 0; i < kAll[lot].count && i < kMost; i++) {
            const Bay& b = kAll[lot].bays[i];
            Car car{};
            car.a = call(0xC9BAE7E4AD0BA2FCull, {two(b.x, b.y), two(b.z, 0), f32(kOnSpaceM), 0, kFlags}, &car.b);  // GET_CLOSEST_VEHICLE
            if (!car.a && !car.b) continue;
            bool dup = false;
            for (int k = 0; k < n; k++) dup |= seen[k] == car;
            if (dup) continue;
            seen[n++] = car;
            if (car == lastDriven_) continue;  // the player's active car: the only one free
            uint64_t dh = 0;
            const uint64_t driver = call(0x8F49AC9944BF22DDull, {car.a, car.b, s32(-1)}, &dh);  // GET_PED_IN_VEHICLE_SEAT: the wheel
            if (driver || dh) {
                if (driver == player && dh == half) letGo(car);
                continue;
            }
            hold(car);
            // The space it stands in: the nearest, within 2 m (the search above also finds a neighbour's car).
            const int bay = bayOf(lot, car);
            if (bay < 0 || bay >= kMost || onBay[bay].a || onBay[bay].b) continue;
            onBay[bay] = car;
            // Which car it is: told once, by the car slot whose point is this space, while the cars stand where the game put them out
            // and the points have not changed since. From then on the car is known by its handle, wherever it is moved.
            bool driven = false;  // a car the player drove stands where they left it: not known by its space
            for (int k = 0; k < driven_ && !driven; k++) driven = drivenList_[k].car == car;
            if (!driven && !tagOf(car) && g_shown[lot] == g_placed[lot] && now - g_shownAt[lot] > 3000) tag(lot, bay, car);
        }
        for (int k = 0; k < driven_; k++) {  // a car driven before, left in the lot off its spaces: held as well
            const Car& c = drivenList_[k].car;
            float q[3];
            uint64_t dh = 0;
            if (c == lastDriven_ || !where(c, q) || call(0x8F49AC9944BF22DDull, {c.a, c.b, s32(-1)}, &dh) || dh) continue;
            hold(c);
        }
        if (n != kept_) {
            kept_ = n;
            game::logf("guard: %d parked cars held at the lot by home %d", n, kAll[lot].home);
        }
        moveCars(lot, onBay);
    }
private:
    struct Car {
        uint64_t a, b;
        bool operator==(const Car& o) const { return a == o.a && b == o.b; }
    };
    static constexpr int kMost = 32;
    static constexpr float kNearM = 150, kOnSpaceM = 3, kOverlapSideM = 2.2f, kOverlapAlongM = 5;
    static constexpr float kInSpaceSideM = 1.5f, kInSpaceAlongM = 3.2f;     // a car's middle in a space
    static constexpr float kRepairAwayM = 4, kInLotM = 12;                  // the player away from a car for a repair; a car in the lot
    static constexpr float kPlayerInSpaceSideM = 1.4f, kPlayerInSpaceAlongM = 2.8f;  // the player standing where a car would go
    static constexpr uint64_t kFlags = 2;  // the flags that see the parked cars (tried, 2026-12-22): 0 sees none of them
    static uint64_t two(float x, float y) {
        uint32_t u, v;
        memcpy(&u, &x, 4), memcpy(&v, &y, 4);
        return u | uint64_t(v) << 32;
    }
    static uint64_t f32(float x) {
        uint32_t u;
        memcpy(&u, &x, 4);
        return u;
    }
    // The cars go to their home spaces at once when the player arranges them while at the lot (the game would put them out
    // there only after the player has been away from the spaces). Each known car to its own home; one whose home has another car in it
    // (the one in use, say) waits, and goes as soon as the space is free.
    struct Tag { Car car; uint64_t id; uint64_t model = 0; };  // model: of a car the player drove, to know its handle is still that car
    static bool where(const Car& c, float (&p)[3]) {
        uint64_t z = 0;
        const uint64_t xy = call(0x6C660BB25792A0F9ull, {c.a, c.b, 0}, &z);  // GET_ENTITY_COORDS
        memcpy(p, &xy, 8), memcpy(p + 2, &z, 4);
        return p[0] != 0 || p[1] != 0;
    }
    // Where a point is in a space: sideways and along it, in metres from its middle.
    static void inSpace(const Bay& b, const float* q, float& side, float& along) {
        const float h = b.heading * 0.01745329252f, dx = q[0] - b.x, dy = q[1] - b.y;
        side = dx * std::cos(h) + dy * std::sin(h), along = -dx * std::sin(h) + dy * std::cos(h);
    }
    static int bayOf(int lot, const Car& c) {  // the space a car stands in (its middle within the space's outline), -1: none
        float p[3];
        if (!where(c, p)) return -1;
        int best = -1;
        float least = 1e9f;
        for (int i = 0; i < kAll[lot].count; i++) {
            float side, along;
            inSpace(kAll[lot].bays[i], p, side, along);
            if (std::fabs(side) > kInSpaceSideM || std::fabs(along) > kInSpaceAlongM) continue;
            if (const float d = side * side + along * along; d < least) least = d, best = i;
        }
        return best;
    }
    const Tag* tagOf(const Car& c) const {
        for (int k = 0; k < tags_; k++)
            if (tagList_[k].car == c) return &tagList_[k];
        for (int k = 0; k < driven_; k++)
            if (drivenList_[k].car == c && drivenList_[k].id) return &drivenList_[k];
        return nullptr;
    }
    void tag(int lot, int space, const Car& car) {
        AcquireSRWLockShared(&g_spaceLock);
        const int slot = g_spacesKnown ? slotIn(g_pointSpace[lot], lots::arranged(lot), space) : space;
        ReleaseSRWLockShared(&g_spaceLock);
        if (slot < 0 || slot >= lots::kArrangeMost || tags_ >= kMost) return;
        AcquireSRWLockShared(&g_homesLock);
        const uint64_t id = g_slotCar[lot][slot];
        ReleaseSRWLockShared(&g_homesLock);
        if (!id) return;
        tagList_[tags_++] = {car, id};
        sayName(lot, space, car, id);
    }
    // The plan: all known cars of the lot, the player's active car among them once nobody is in it, each to its home. A car goes into
    // an empty space nothing stands in, into the space of a car that leaves it now (a chain), or round a ring of cars that change
    // places. The player standing in a space, or a car someone is in, or one that is none of ours, keeps a car out of that space.
    struct Move { Car car; int at, to; bool held, goes; float p[3]; };
    struct Pin { Car car; int home; };
    // A car turned to a heading (degrees, as the spaces have it) and set on its wheels. A held one is let go for that, and held again.
    // SET_ENTITY_HEADING takes radians here, from -pi to pi, and does nothing with a number outside them (found 2026-12-22).
    static void face(const Car& car, float heading, bool onWheels) {
        float r = heading * 0.01745329252f;
        while (r > 3.14159265f) r -= 6.28318531f;
        while (r < -3.14159265f) r += 6.28318531f;
        if (!onWheels) call(0x294E68AB82610485ull, {car.a, car.b, 0});  // FREEZE_ENTITY_POSITION: off
        call(0xBA3B9AE430D463F9ull, {car.a, car.b, f32(r)});           // SET_ENTITY_HEADING
        call(0xFE1F80AD8D9CCCDAull, {car.a, car.b, 0, 0, 0});          // SET_VEHICLE_ON_GROUND_PROPERLY
        if (!onWheels) call(0x294E68AB82610485ull, {car.a, car.b, 1});  // FREEZE_ENTITY_POSITION: on again
    }
    void leftByHand(int lot, const Car& c) {
        const Tag* t = tagOf(c);
        if (!t) return;
        const uint64_t id = t->id;
        const int bay = bayOf(lot, c);
        AcquireSRWLockExclusive(&g_homesLock);
        Home* h = homeOf(id);
        int home = h && h->lot == lot ? h->space : -1;
        if (h && h->lot == lot && bay >= 0 && bay != h->space) {
            uint64_t held[lots::kArrangeMost];
            holders(lot, held);
            if (held[bay] && held[bay] != id)
                if (Home* o = homeOf(held[bay])) o->space = h->space;
            h->space = static_cast<int8_t>(bay), home = bay;
            g_homesDirty = true, g_rearrange = true;
        }
        ReleaseSRWLockExclusive(&g_homesLock);
        for (int k = 0; k < pins_; k++)
            if (pinList_[k].car == c) pinList_[k] = pinList_[--pins_], k--;
        if (bay < 0 && home >= 0 && pins_ < kMost) pinList_[pins_++] = {c, home};
        if (bay >= 0) game::logf("guard: the player parked a car in space %d of the lot by home %d: its home now", bay + 1, kAll[lot].home);
        else game::logf("guard: the player left a car off the spaces of the lot by home %d: it stays there", kAll[lot].home);
    }
    bool pinned(const Car& c, int home) {  // left off the spaces by hand, and its home not changed since
        for (int k = 0; k < pins_; k++)
            if (pinList_[k].car == c) {
                if (pinList_[k].home == home) return true;
                pinList_[k] = pinList_[--pins_];
                return false;
            }
        return false;
    }
    void moveCars(int lot, const Car (&onBay)[kMost]) {
        const int n = lots::arranged(lot);
        if (!n) return;
        Move m[kMost * 2];
        int count = 0;
        uint64_t half = 0;
        Car me{};
        me.a = call(0x6471F11FF69D8A77ull, {}, &half), me.b = half;  // PLAYER_PED_ID
        float mine[3] = {};
        where(me, mine);
        const Car using_ = driving_;  // the car the player is at the wheel of, if any
        auto add = [&](const Tag& t) {
            if (count >= kMost * 2 || t.car == using_) return;
            for (int k = 0; k < count; k++)
                if (m[k].car == t.car) return;
            Move x{t.car, -1, -1, !(t.car == lastDriven_), false, {}};
            if (!where(t.car, x.p)) return;  // gone
            uint64_t dh = 0;
            if (call(0x8F49AC9944BF22DDull, {t.car.a, t.car.b, s32(-1)}, &dh) || dh) return;  // GET_PED_IN_VEHICLE_SEAT: someone at the wheel
            AcquireSRWLockShared(&g_homesLock);
            const Home* h = homeOf(t.id);
            x.to = h && h->lot == lot ? h->space : -1;
            ReleaseSRWLockShared(&g_homesLock);
            if (x.to < 0 || x.to >= n || pinned(t.car, x.to)) return;
            bool inLot = false;  // a car is moved only inside the lot: near one of its spaces
            for (int b = 0; b < kAll[lot].count && !inLot; b++) {
                const float dx = kAll[lot].bays[b].x - x.p[0], dy = kAll[lot].bays[b].y - x.p[1];
                inLot = dx * dx + dy * dy < kInLotM * kInLotM;
            }
            if (!inLot) return;
            x.at = bayOf(lot, t.car);
            m[count++] = x;
        };
        for (int k = 0; k < tags_; k++) add(tagList_[k]);
        for (int k = 0; k < driven_; k++) add(drivenList_[k]);
        if ((lastDriven_.a || lastDriven_.b) && !tagOf(lastDriven_) && !saidUnknown_) {
            saidUnknown_ = true;
            game::logf("guard: the active car is not known to the lot: it is held when another is driven, but moved only once it is put away and out again");
        }
        int occ[kMost];
        for (int& o : occ) o = -1;
        bool any = false;
        for (int i = 0; i < count; i++) {
            if (m[i].at >= 0 && m[i].at < kMost && occ[m[i].at] < 0) occ[m[i].at] = i;
            any |= m[i].at != m[i].to;
        }
        if (!any) {  // every known car at its home: they stand by the points, no need to put them out anew
            if (g_shown[lot] != g_placed[lot]) {
                bool unknown = false;
                for (int b = 0; b < n && b < kMost; b++) unknown |= (onBay[b].a || onBay[b].b) && !tagOf(onBay[b]);
                if (!unknown) {
                    g_shown[lot] = g_placed[lot].load(), shown_ = g_shown[lot];
                    uint64_t stamp = g_placedStored[lot];
                    g_stored[lot].compare_exchange_strong(stamp, 0);
                }
            }
            if (waiting_) waiting_ = 0;
            return;
        }
        auto overlaps = [&](const float (&q)[3], const Bay& there) {
            const float h = there.heading * 0.01745329252f, dx = q[0] - there.x, dy = q[1] - there.y;
            const float side = dx * std::cos(h) + dy * std::sin(h), along = -dx * std::sin(h) + dy * std::cos(h);
            return std::fabs(side) < kOverlapSideM && std::fabs(along) < kOverlapAlongM;
        };
        auto playerOff = [&](int to) {  // the player does not stand in it, and the car the player is in is not over it
            const Bay& there = kAll[lot].bays[to];
            float side, along;
            inSpace(there, mine, side, along);
            if (std::fabs(side) < kPlayerInSpaceSideM && std::fabs(along) < kPlayerInSpaceAlongM) return false;
            float q[3];
            return !((using_.a || using_.b) && where(using_, q) && overlaps(q, there));
        };
        auto clear = [&](int to) {  // empty: and no other car over it
            if (!playerOff(to)) return false;
            const Bay& there = kAll[lot].bays[to];
            Car other{};
            other.a = call(0xC9BAE7E4AD0BA2FCull, {two(there.x, there.y), two(there.z, 0), f32(kOnSpaceM), 0, kFlags}, &other.b);  // GET_CLOSEST_VEHICLE
            if (!other.a && !other.b) return true;
            for (int k = 0; k < count; k++)
                if (m[k].car == other) return true;  // ours: it stands where the plan says
            float q[3];
            return !(where(other, q) && overlaps(q, there));
        };
        for (bool more = true; more;) {
            more = false;
            for (int i = 0; i < count; i++) {
                if (m[i].goes || m[i].at == m[i].to) continue;
                const int j = occ[m[i].to];
                if (j < 0 ? clear(m[i].to) : (j != i && m[j].goes && playerOff(m[i].to))) m[i].goes = more = true;
            }
        }
        for (int i = 0; i < count; i++) {  // rings
            if (m[i].goes || m[i].at == m[i].to || m[i].at < 0) continue;
            int k = i, steps = 0;
            bool ring = false, ok = true;
            while (steps++ < count) {
                ok &= playerOff(m[k].to);
                const int j = occ[m[k].to];
                if (j < 0 || m[j].at == m[j].to) break;
                if (j == i) {
                    ring = true;
                    break;
                }
                k = j;
            }
            if (!ring || !ok) continue;
            for (int s = 0, at = i; s < steps; s++, at = occ[m[at].to]) m[at].goes = true;
        }
        const bool noseIn = settings::now().noseIn != 0;
        int moved = 0, waiting = 0;
        // The player's active car first (it stands on its wheels and could be pushed), then the held ones, which no car moves.
        for (int pass = 0; pass < 2; pass++)
            for (int i = 0; i < count; i++) {
                if (m[i].held != (pass == 1)) continue;
                if (m[i].at == m[i].to) continue;
                if (!m[i].goes) {
                    waiting++;
                    continue;
                }
                const Car& car = m[i].car;
                const Bay& there = kAll[lot].bays[m[i].to];
                float up = 0.5f;
                if (m[i].at >= 0) {
                    const float d = m[i].p[2] - kAll[lot].bays[m[i].at].z;
                    if (d > -1 && d < 2) up = d;
                }
                call(0x53E25C7ADC65CCAEull, {car.a, car.b, two(there.x, there.y), two(there.z + up, 0), 0, 0, 0, 0});  // SET_ENTITY_COORDS_NO_OFFSET
                face(car, lots::heading(there.heading, noseIn), !m[i].held);
                moved++;
            }
        if (moved || waiting != waiting_) {
            waiting_ = waiting;
            game::logf("guard: %d cars moved to their home spaces at the lot by home %d, %d wait for a clear space", moved, kAll[lot].home, waiting);
        }
    }
    static void set(const Car& c, bool held) {
        call(0x294E68AB82610485ull, {c.a, c.b, held});   // FREEZE_ENTITY_POSITION
        call(0x3BD903475A3C78C9ull, {c.a, c.b, held});   // SET_ENTITY_INVINCIBLE
        call(0x17EEABE3B407ECE5ull, {c.a, c.b, !held});  // SET_VEHICLE_CAN_BE_VISIBLY_DAMAGED
        call(0xDD0FC4180A6C4582ull, {c.a, c.b, held});   // _SET_VEHICLE_DEFORMATION_DISABLED
        call(0xCAEF901A142F5B16ull, {c.a, c.b, !held});  // SET_VEHICLE_TYRES_CAN_BURST
        call(0x9076F4470511F663ull, {c.a, c.b, held ? 0xFFFFu : 0u, 0});  // SET_ENTITY_PROOFS: bullets, fire, blasts, hits... (the glass too)
        call(0x763A381E2860FF6Bull, {c.a, c.b, !held});  // _SET_VEHICLE_PART_CAN_BE_DAMAGED: windows, doors, bumpers
    }
    void hold(const Car& c) {
        set(c, true);
        // The glass breaks whatever the car's proofs say: put right (the car itself takes no damage while held). Only broken glass: an
        // open door or trunk counts as a window gone for the game, and the repair shuts them. Once in 3 s at most for a car.
        if (call(0x21198AC5880B28ACull, {c.a, c.b}) & 0xFF) return;  // _ARE_ALL_VEHICLE_WINDOWS_UNBROKEN
        // The repair shuts every door and the trunk: so it waits until they are shut and the player is a few metres away.
        for (int door = 0; door < 6; door++)
            if (call(0xC3856EF8851E6EEBull, {c.a, c.b, static_cast<uint64_t>(door)}) & 0xFF) return;  // IS_VEHICLE_DOOR_FULLY_OPEN
        {
            uint64_t half = 0;
            Car me{};
            me.a = call(0x6471F11FF69D8A77ull, {}, &half), me.b = half;  // PLAYER_PED_ID
            float a[3], b[3];
            if (where(me, a) && where(c, b) && (a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) < kRepairAwayM * kRepairAwayM) return;
        }
        const ULONGLONG now = GetTickCount64();
        int slot = -1;
        for (int k = 0; k < kMost && slot < 0; k++)
            if (fixed_[k].car == c) slot = k;
        if (slot >= 0 && now < fixed_[slot].at + 3000) return;
        if (slot < 0) slot = static_cast<int>(fixedNext_++ % kMost);
        fixed_[slot] = {c, now};
        call(0x562E51A9867EED7Dull, {c.a, c.b});  // SET_VEHICLE_FIXED
        set(c, true);                             // held again at once: no jump
        game::logf("guard: a held car's broken glass put right");
    }
    void letGo(const Car& c) {
        forgetGone();  // first: a gone car must not keep the name of the one now driven
        set(c, false);
        int at = -1;
        for (int k = 0; k < driven_; k++)
            if (drivenList_[k].car == c) at = k;
        uint64_t id = 0;
        if (const Tag* t = tagOf(c); t && t->id) id = t->id;
        else id = byName(c);
        uint64_t mh = 0;
        const uint64_t model = call(0x6DEF2C9A2589560Cull, {c.a, c.b}, &mh);  // GET_ENTITY_MODEL
        if (at < 0 && driven_ < kMost) drivenList_[driven_++] = {c, id, model};  // remembered wherever it goes, held again once another is driven
        else if (at >= 0) drivenList_[at].model = model;
        else if (at >= 0 && !drivenList_[at].id) drivenList_[at].id = id;
        game::logf("guard: the player took the wheel of a car%s: it is their active car, free; the one before is held again",
                   id ? "" : " the lot does not know");
    }
    // The cars the player drove that are gone (put away, wrecked, too far): forgotten. The game gives their handles to other cars
    // later, so one whose handle has another model now is gone as well.
    void forgetGone() {
        for (int k = 0; k < driven_; k++) {
            const Tag& d = drivenList_[k];
            uint64_t mh = 0;
            const bool there = (call(0xD1F0E9882BD42914ull, {d.car.a, d.car.b}) & 0xFF) != 0;  // DOES_ENTITY_EXIST
            if (there && (!d.model || call(0x6DEF2C9A2589560Cull, {d.car.a, d.car.b}, &mh) == d.model)) continue;  // GET_ENTITY_MODEL
            if (d.car == lastDriven_) lastDriven_ = {};
            drivenList_[k--] = drivenList_[--driven_];
        }
    }
    // A car the lot did not put out in this visit: which car of the lot it is, by its name. Only when one car with a home in this lot
    // has that name and no other car here is known as it. 0: not known.
    uint64_t byName(const Car& c, bool quiet = false) {
        if (lot_ < 0) return 0;
        uint64_t mh = 0;
        const uint64_t model = call(0x6DEF2C9A2589560Cull, {c.a, c.b}, &mh);                    // GET_ENTITY_MODEL
        const uint32_t key = static_cast<uint32_t>(call(0x18E48FD30685E9FAull, {model}));  // GET_DISPLAY_NAME_FROM_VEHICLE_MODEL
        char name[64] = "";
        if (!names::text(key, name, sizeof(name))) return 0;
        uint64_t id = 0;
        int found = 0;
        AcquireSRWLockShared(&g_homesLock);
        for (int i = 0; i < g_homeCount; i++) {
            const Home& h = g_homes[i];
            if (h.lot != lot_ || h.space < 0 || strcmp(h.name, name)) continue;
            bool taken = false;
            for (int k = 0; k < tags_ && !taken; k++) taken = tagList_[k].id == h.car && !(tagList_[k].car == c);
            for (int k = 0; k < driven_ && !taken; k++) taken = drivenList_[k].id == h.car && !(drivenList_[k].car == c);
            if (!taken) id = h.car, found++;
        }
        ReleaseSRWLockShared(&g_homesLock);
        if (!quiet || found == 1)
            game::logf("guard: a car the lot did not put out, %s: %s", name, found == 1 ? "known by its name" : found ? "more than one car of the lot has that name" : "no car of the lot has that name");
        return found == 1 ? id : 0;
    }
    void sayName(int lot, int space, const Car& c, uint64_t id) {
        uint64_t mh = 0;
        const uint64_t model = call(0x6DEF2C9A2589560Cull, {c.a, c.b}, &mh);                    // GET_ENTITY_MODEL
        const uint32_t key = static_cast<uint32_t>(call(0x18E48FD30685E9FAull, {model}));  // GET_DISPLAY_NAME_FROM_VEHICLE_MODEL
        char name[64] = "";
        const bool has = names::text(key, name, sizeof(name));
        game::logf("guard: lot by home %d, space %d: car %016llX, %s", kAll[lot].home, space + 1, static_cast<unsigned long long>(id), has ? name : "?");
        if (!has) return;
        AcquireSRWLockExclusive(&g_homesLock);
        if (Home* h = homeOf(id); h && strcmp(h->name, name)) snprintf(h->name, sizeof(h->name), "%s", name), g_homesDirty = true;
        ReleaseSRWLockExclusive(&g_homesLock);
    }
    int kept_ = 0, lot_ = -1, shown_ = -1, tags_ = 0, waiting_ = 0;
    bool saidUnknown_ = false;
    Car lastDriven_{};
    Tag tagList_[kMost], drivenList_[kMost];
    int driven_ = 0, pins_ = 0;
    Pin pinList_[kMost];
    struct Fixed { Car car; ULONGLONG at; };
    Fixed fixed_[kMost] = {};
    unsigned fixedNext_ = 0;
    Car driving_{};
    ULONGLONG next_ = 0;
};

void script() {
    for (bool told = false; !g_ready || !g_hooked; host::wait(0)) {
        family::keep();
        if (told || !g_off) continue;
        uint64_t half = 0;
        const uint64_t player = call(0x6471F11FF69D8A77ull, {}, &half);          // PLAYER_PED_ID
        if (!(call(0xD1F0E9882BD42914ull, {player, half}) & 0xFF)) continue;  // DOES_ENTITY_EXIST
        told = true;
        host::notify("The garage is off. Cars parked in your lots are lost if the game saves now. Close the game without saving; vise.log says why.");
    }
    if (g_cars) game::logf("%d spots; %d kinds of cars fit in them", rules::kSpots, g_cars);
    if (!ours(kPlaces)) add(kPlaces);  // a hot reload mid-game: the older copy took ours out
    lots::HomeGate gate;
    bool noFlag[kLots] = {};
    AtLots at;
    at.goOn();
    Guard guard;
    int loads = g_loads, had = -1, homeWas = 0;
    ULONGLONG countAt = 0;
    int carsWere[kLots] = {-1, -1, -1, -1};
    ULONGLONG look = 0;
    ULONGLONG paintAgain = 0;  // when a picture may be tried again that VISE didn't take
    int starred[kLots] = {-1, -1, -1, -1};  // whether each lot's picture has the star
    for (;; host::wait(0)) {
        family::keep();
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
            guard.saveLoaded();
            countAt = 0;
            for (int& c : carsWere) c = -1;
        }
        const ULONGLONG now = GetTickCount64();
        at.look(now);
        at.letGo();
        guard.everyFrame(now);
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
        for (int g = 0; g < kLots; g++)
            menu::set(g, !sure ? menu::State::unknown : g_owned[g] ? menu::State::owned : lots::onSale(g, home) ? menu::State::forSale : menu::State::notYet);
        if (!playing) continue;
        for (int g = 0; g < kLots; g++)
            if (menu::wanted(g)) {  // for free, from the menu
                const Can can = g_owned[g] ? Can::no : canGive();
                if (can == Can::soon) break;  // it stays wanted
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
        guard.look(now, owned);
        if (now >= countAt) {  // how many cars each lot has: the number on its icon
            countAt = now + 3000;
            int n[kLots];
            countCars(n);
            for (int g = 0; g < kLots; g++) {
                if (!g_owned[g]) n[g] = 0;
                if (n[g] != carsWere[g]) carsWere[g] = n[g], game::logf("the lot by home %d has %d cars", kAll[g].home, n[g]);
                icons::setCars(g, n[g]);
            }
            if (sure) g_rearrange = true;
        }
        if (sure && g_rearrange.exchange(false)) arrangeLots(owned);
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
