#include "icons.h"

#include <atomic>
#include <initializer_list>
#include <cstdint>
#include <cstdio>
#include <cstring>

#include "game.h"
#include "host.h"
#include "lots.h"
#include "property_rules.h"
#include "rows.h"

namespace icons {
namespace {

// The game's styles for a garage on sale and for the player's own, and the picture both have.
constexpr uint32_t kForSale = 0xE87FC040, kOwned = 0x493FE1FE, kGarage = 0x79B23F08;

struct Made { std::atomic<int32_t> id; lots::Icon icon; };  // the id is read by the game's scripts too
Made g_made[lots::kLots];

uint64_t two(float x, float y) {
    uint32_t a, b;
    memcpy(&a, &x, 4), memcpy(&b, &y, 4);
    return a | uint64_t(b) << 32;
}
bool exists(int32_t id) { return id && (host::native(0xBF7F4C4E327D05E8ull, {static_cast<uint32_t>(id)}) & 0xFF); }  // DOES_BLIP_EXIST

// The game's number badges 1 to 20: modifier styles that each add a badge sprite with that number (found on the map, 2026-12-22).
constexpr uint32_t kNumberBadge[20] = {0xE345A582, 0xF48FC816, 0xCEFBFCEF, 0xD2290349, 0x3E51DB99, 0x4F877E04, 0x199C122E,
                                       0x2BD6B6A3, 0x515E81AE, 0x8DDC99FB, 0x9F823D46, 0x73F1E636, 0x62AC43AB, 0x581F2E91,
                                       0x45E48A1C, 0xC9C991E4, 0xBF8F7D70, 0xAE5CDB0B, 0x831B8489, 0xA7724C0E};
std::atomic<int> g_cars[lots::kLots];
uint32_t g_badge[lots::kLots];  // the badge on that icon, 0: none
int32_t g_badged[lots::kLots];  // the icon that has the badge, 0: none


// What the realty app asks for "Set destination" and "View on map": a place's icon, and its position.
// The game looks these up among its own places only. Never answer its other question, which place an icon is of (0x2F6A7C0):
// the code that makes the route then looks that place up in the game's own table without a check, and the game crashes.
struct Hook { uint32_t at, len; uint64_t sum; };
constexpr Hook kIconOf{0x3CE31F0, 14, 0x5A8443D29068FD4Eull}, kPositionOf{0x2F6A0D0, 15, 0x5CB4BEEB2A6B5657ull};
int32_t (*o_iconOf)(uint32_t place, int32_t which);
float* (*o_positionOf)(float* out, uint32_t place, uint64_t, uint64_t);

int32_t hkIconOf(uint32_t place, int32_t which) {
    const int lot = lots::byPlace(place);
    return lot < 0 ? o_iconOf(place, which) : which > 0 ? 0 : g_made[lot].id.load();  // -1: whichever it has
}
float* hkPositionOf(float* out, uint32_t place, uint64_t a, uint64_t b) {
    float* r = o_positionOf(out, place, a, b);
    const int lot = lots::byPlace(place);
    if (lot < 0) return r;
    const auto& at = lots::kAll[lot].at;
    out[0] = at.x, out[1] = at.y, out[2] = at.z, out[3] = at.x;  // the game has x there once more
    return r;
}

// "View on map": the map goes to a place only when it finds it among the places of its groups. This is the group with the
// game's garages; ours are put behind them, in a copy of the list.
// The garages the player owns are in a second group as well, and the way up from one of those leads there.
constexpr uint32_t kGarages = 0xD5DA9DC6, kOwnedGarages = 0xC2AEC813;
uint32_t g_sentToOwned = 0;  // of ours, the one whose way was given last, if that led to the second group
struct Entry { uint32_t place, set; uint64_t unused; float x, y, z, x2; };
struct Entries { const Entry* first; uint32_t count, size; };
static_assert(sizeof(Entry) == 0x20 && sizeof(Entries) == 0x10);
constexpr Hook kEntries{0x3E94A10, 14, 0x6DD41EF8E6A64A84ull};
Entries* (*o_entries)(Entries* out, uint32_t group, uint8_t* found);
Entries* hkEntries(Entries* out, uint32_t group, uint8_t* found) {  // only the game's scripts ask this
    Entries* r = o_entries(out, group, found);
    constexpr uint32_t kRoom = 64;
    static Entry all[kRoom];
    if ((group != kGarages && group != kOwnedGarages) || !out->first || out->size != sizeof(Entry) || out->count > kRoom - lots::kLots) return r;
    if (!rows::copy(all, out->first, out->count * sizeof(Entry))) return r;
    uint32_t n = out->count;
    for (int i = 0; i < lots::kLots; i++) {
        const lots::Lot& l = lots::kAll[i];
        if (g_made[i].id && (group == kGarages || g_made[i].icon == lots::Icon::owned || l.place == g_sentToOwned)) all[n++] = {l.place, 1, 0, l.at.x, l.at.y, l.at.z, l.at.x};
    }
    out->first = all, out->count = n;
    return r;
}

// What the map asks about each of those places. The game has no such records for ours, and every garage of its own gives the
// same answers, so for ours it is asked about one of those. All of these only read.
constexpr uint32_t kGameGarage = 0x0F5C8469;
struct Call { uint64_t* args; uint64_t* ret; int32_t argc, retc; };
using Native = void (*)(Call*);
constexpr Hook kAbout[] = {{0x3CD2080, 16, 0x27A4359B9BD3264ull},    // the type of a place
                           {0x3CD1190, 16, 0x53B60073D4E4836Full},   // its state
                           {0x4509C50, 16, 0x5396FA73D4C9C8AEull},   // how it is shown
                           {0x3CD3380, 16, 0x53B21A73D4E0C6C6ull},   // its special type
                           {0x4509BF0, 16, 0x53A7F873D4D8387Bull}};  // its category
constexpr int kAbouts = sizeof(kAbout) / sizeof(kAbout[0]), kShown = 2;
Native o_about[kAbouts];
template <int I> void hkAbout(Call* c) {
    if (c->argc < 1 || c->argc > 4 || lots::byPlace(static_cast<uint32_t>(c->args[0])) < 0) return o_about[I](c);
    uint64_t args[4] = {};
    memcpy(args, c->args, c->argc * sizeof(args[0]));
    args[0] = kGameGarage;
    Call ours{args, c->ret, c->argc, c->retc};
    o_about[I](&ours);
    if (I != kShown || c->argc < 3) return;
    uint32_t shown[3];  // the third is the text of its name: a place's own id
    uint32_t* const out = reinterpret_cast<uint32_t*>(args[2]);
    if (rows::copy(shown, out, sizeof(shown)) && shown[2] == kGameGarage) out[2] = static_cast<uint32_t>(c->args[0]);
}
constexpr Native kOurs[kAbouts] = {&hkAbout<0>, &hkAbout<1>, &hkAbout<2>, &hkAbout<3>, &hkAbout<4>};

// Which place an icon on the map is of, as the map's script asks it when the cursor is on an icon
// (_FIND_BLIP_LOCATION and _FIND_BLIP_LOCATION_AND_INDEX). The game knows none for ours, so the map showed nothing about the lot.
// With its place, the map shows the lot as it shows the game's garages: its card lists the cars in it. Only these two natives,
// never the game's own lookup (see above: the route).
constexpr Hook kBlipPlace[] = {{0x3CD0560, 16, 0x27A4359B9BD3264ull}, {0x3CD0510, 16, 0x53B8F673D4E6A848ull}};
constexpr int kBlipPlaces = sizeof(kBlipPlace) / sizeof(kBlipPlace[0]);
Native o_blipPlace[kBlipPlaces];
template <int I> void hkBlipPlace(Call* c) {
    o_blipPlace[I](c);
    if (!c || c->argc < 1 || !c->ret || c->retc < 1 || c->ret[0] != 0) return;
    const int32_t id = static_cast<int32_t>(c->args[0]);
    if (!id) return;
    for (int i = 0; i < lots::kLots; i++)
        if (g_made[i].id.load() == id) {
            c->ret[0] = lots::kAll[i].place;
            return;
        }
}
constexpr Native kOursBlipPlace[kBlipPlaces] = {&hkBlipPlace<0>, &hkBlipPlace<1>};

// The way from a place up to the top of the map's groups, the place itself first: the map opens the groups on it one by one.
// Ours are in no group, so theirs is the way of one of the game's garages, with our place at its start: of one the player owns
// for an owned one of ours, else of one that is for sale.
struct Path { uint32_t room, count; uint32_t* at; };
static_assert(sizeof(Path) == 0x10);
constexpr Hook kPath{0x2B12EE0, 16, 0xC56A17BD3CE11589ull};
bool (*o_path)(const uint32_t* place, Path* out);
uint32_t likeOurs(bool owned) {
    constexpr uint32_t kRoom = 64;
    static Entry all[kRoom], mine[kRoom];
    Entries a{}, m{};
    uint8_t found[16] = {};
    const auto get = [&](uint32_t group, Entries& e, Entry* to) {
        o_entries(&e, group, found);
        if (!e.first || e.size != sizeof(Entry) || e.count > kRoom || !rows::copy(to, e.first, e.count * sizeof(Entry))) e.count = 0;
    };
    get(kOwnedGarages, m, mine);
    if (owned) return m.count ? mine[0].place : kGameGarage;
    get(kGarages, a, all);
    for (uint32_t i = 0; i < a.count; i++) {
        bool his = false;
        for (uint32_t k = 0; k < m.count; k++) his |= mine[k].place == all[i].place;
        if (!his) return all[i].place;
    }
    return kGameGarage;
}
bool hkPath(const uint32_t* place, Path* out) {  // one caller: the native the map's script asks
    const int lot = lots::byPlace(*place);
    if (lot < 0 || !g_made[lot].id) return o_path(place, out);
    const uint32_t ours = *place;
    const uint32_t like = likeOurs(g_made[lot].icon == lots::Icon::owned);
    const bool r = o_path(&like, out);
    if (out->count && out->at) out->at[0] = ours;
    g_sentToOwned = out->count > 1 && out->at && out->at[1] == kOwnedGarages ? ours : 0;
    return r;
}

bool untouched(uint8_t* gameBase, const Hook& h) {
    uint8_t code[16];
    return rows::copy(code, gameBase + h.at, h.len) && rules::checksum(code, h.len) == h.sum;
}

}  // namespace

const char* onMap(uint8_t* gameBase) {
    bool clean = untouched(gameBase, kEntries) && untouched(gameBase, kPath);
    for (const Hook& h : kAbout) clean &= untouched(gameBase, h);
    bool cards = true;
    for (const Hook& h : kBlipPlace) cards &= untouched(gameBase, h);
    if (!clean) return "another mod uses the same game code";
    for (int i = 0; i < kAbouts; i++)
        if (const char* why = host::hook(kAbout[i].at, reinterpret_cast<void*>(kOurs[i]), reinterpret_cast<void**>(&o_about[i]))) return why;
    if (const char* why = host::hook(kEntries.at, reinterpret_cast<void*>(&hkEntries), reinterpret_cast<void**>(&o_entries))) return why;
    if (!cards) game::logf("the map shows no cards for the lots: another mod uses the same game code");
    else
        for (int i = 0; i < kBlipPlaces; i++)
            if (const char* why = host::hook(kBlipPlace[i].at, reinterpret_cast<void*>(kOursBlipPlace[i]), reinterpret_cast<void**>(&o_blipPlace[i]))) {
                game::logf("the map shows no cards for the lots: %s", why);
                break;
            }
    return host::hook(kPath.at, reinterpret_cast<void*>(&hkPath), reinterpret_cast<void**>(&o_path));  // last: the map looks for ours only when the rest is in
}

const char* answer(uint8_t* gameBase) {
    for (const Hook& h : {kIconOf, kPositionOf}) {
        if (!untouched(gameBase, h)) return "another mod uses the same game code";
    }
    const char* why = host::hook(kIconOf.at, reinterpret_cast<void*>(&hkIconOf), reinterpret_cast<void**>(&o_iconOf));
    return why ? why : host::hook(kPositionOf.at, reinterpret_cast<void*>(&hkPositionOf), reinterpret_cast<void**>(&o_positionOf));
}

// Puts the number badge on the lot's icon, or takes it off, as the cars in the lot say.
void badge(int lot) {
    const Made& m = g_made[lot];
    const int32_t id = m.id;
    const int cars = g_cars[lot];
    const uint32_t want = id && m.icon == lots::Icon::owned && cars > 0 ? kNumberBadge[(cars > 20 ? 20 : cars) - 1] : 0;
    if (g_badged[lot] != id) g_badged[lot] = 0, g_badge[lot] = 0;  // a new icon has none
    if (want == g_badge[lot]) return;
    if (g_badge[lot] && exists(id)) host::native(0xC2873E904FA62842ull, {static_cast<uint32_t>(id), g_badge[lot]});  // BLIP_REMOVE_MODIFIER
    g_badge[lot] = 0;
    if (want && host::native(0x40E921D099D2C9B5ull, {static_cast<uint32_t>(id), want}) & 0xFF) g_badge[lot] = want;  // BLIP_ADD_MODIFIER
    g_badged[lot] = id;
}

void setCars(int lot, int cars) { g_cars[lot] = cars; }

void keep(int lot, lots::Icon icon) {
    Made& m = g_made[lot];
    const int32_t old = m.id;
    const bool there = exists(old);
    if (there && m.icon == icon) return badge(lot);
    if (there) {
        m.id = 0;
        alignas(16) int32_t id[4] = {old};
        host::native(0xB8555AB50D3C3625ull, {reinterpret_cast<uint64_t>(id)});  // REMOVE_BLIP
    }
    m.id = 0, m.icon = icon;
    if (icon == lots::Icon::none) return;
    const lots::Lot& l = lots::kAll[lot];
    const int32_t made = static_cast<int32_t>(host::native(0x09692FFDAAB262ACull, {icon == lots::Icon::owned ? kOwned : kForSale, two(l.at.x, l.at.y), two(l.at.z, 0)}));  // BLIP_ADD_FOR_COORDS
    if (!made) return;
    const uint32_t id = static_cast<uint32_t>(made);
    host::native(0xF812ADA38B08B2CDull, {id, kGarage, 0});  // SET_BLIP_SPRITE
    host::native(0xDDBB343E2839E45Eull, {id, l.place});     // _BLIP_SET_TEXT_BY_HASH: the lot's name
    m.id = made;
    badge(lot);
}

}  // namespace icons
