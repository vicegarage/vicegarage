// The parking lots: their ids, prices and spaces. The ids are in people's saves: never change them.
// Not to be used again: 0x7647A501 to 505, 0x7647A5A1 to 5A5 and 0x7647A5F1 to 5F5, from early test versions.
#pragma once
#include <string>
#include <cstdint>

#include "lot_bays.h"
#include "lot_rules.h"

namespace lots {

// The game's way to make a number of a text's name (joaat).
constexpr uint32_t textKey(const char* s) {
    uint32_t h = 0;
    for (; *s; s++) h += static_cast<uint8_t>(*s), h += h << 10, h ^= h >> 6;
    h += h << 3, h ^= h >> 11;
    return h + (h << 15);
}

struct Lot {
    uint32_t item, award, place;
    int home;          // goes on sale with this home
    uint32_t dollars;
    const Bay* bays;
    int count;
    uint32_t area;     // the map area its place names. The tower's is the game's own; the others are ours and on no map
    const char* name;
    uint32_t region;   // the game's text for the part of the map it is in, as the realty app shows it
    struct { float x, y, z; } at;  // its icon on the map: in the lane by the spaces
};
// Which way a car stands in a space: its nose to the lane, as the spaces are written down, or away from it.
constexpr float heading(float toLane, bool noseIn) { return !noseIn ? toLane : toLane < 180 ? toLane + 180 : toLane - 180; }
template <int N> constexpr int countOf(const Bay (&)[N]) { return N; }
inline constexpr Lot kAll[kLots] = {
    {0x7647A512, 0x7647A5B2, 0x7647A5E2, 2, 7500, kHome2Bays, countOf(kHome2Bays), 0x7647A5D2,
     "Taco Bomb Lot", textKey("region_port_gellhorn_name"), {-5240.0f, 3508.3f, 64.6f}},
    {0x7647A513, 0x7647A5B3, 0x7647A5E3, 3, 85000, kHome3Bays, countOf(kHome3Bays), 0x7647A5D3,
     "Crescent Apartment Lot", textKey("region_bayside_name"), {-397.0f, 1266.0f, 10.8f}},
    {0x7647A514, 0x7647A5B4, 0x7647A5E4, 4, 350000, kHome4Bays, countOf(kHome4Bays), 0x7647A5D4,
     "The Y Parking Lot", textKey("region_ocean_beach_name"), {1941.0f, 1517.0f, 5.0f}},
    {0x7647A500, 0x7647A5A0, 0x7647A5F0, 5, 1000000, kTowerBays, countOf(kTowerBays), 0x44379F32,
     "Pegassi Tower", textKey("region_tequesta_retreat_name"), {-40.0f, -950.0f, 12.5f}},
};
constexpr int kTower = 3;

// Which lot an item or a place is. -1: none of ours.
constexpr int byItem(uint32_t item) {
    for (int i = 0; i < kLots; i++)
        if (kAll[i].item == item) return i;
    return -1;
}
constexpr int byPlace(uint32_t place) {
    for (int i = 0; i < kLots; i++)
        if (kAll[i].place == place) return i;
    return -1;
}

// Which lot's cars should be out, for a player at x, y: within 200 m of one of its spaces, and then until 230 m
// away. That far, because the game puts no car out where the player is looking. before: the
// answer so far. -1: none. Never the tower: the game has an area of its own there.
int nearLot(float x, float y, int before);
// The lot the player is at, and as whom. look says what to tell the game: the character by left lot left (-1: nobody), and the one
// played now came to lot came. here: nearLot's answer, now: the character played, 0 as long as that isn't known.
struct Visit {
    struct Say { int left = -1; uint32_t by = 0; int came = -1; };
    int lot = -1;
    uint32_t who = 0;
    bool spots = false;  // at its spaces themselves
    Say look(int here, uint32_t now);
    // For a newer copy of the mod, loaded while the game runs: what the game was told last. read changes nothing when it isn't that.
    std::string text() const;
    bool read(const char* text);
};
// Whether to have the cars of the lot the player is at taken in and put out anew, as one was stored there at that time (0: none).
constexpr bool putOutAnew(uint64_t storedMs, uint64_t nowMs, bool atSpaces) { return storedMs && nowMs >= storedMs + 2000 && !atSpaces; }
// How far it is to the nearest space of that lot.
float toSpaces(int lot, float x, float y);
// The game fills one garage at a time: whether that is to be our lot, and not a garage of its own near it. The nearer one, by its spaces; one
// without cars never keeps the other empty. before: the answer so far, kept until the other is clearly nearer.
constexpr bool oursFirst(float toOurs, float toTheirs, bool oursHas, bool theirsHas, bool before) {
    if (!theirsHas) return true;
    if (!oursHas) return false;
    return before ? toOurs < toTheirs + 5 : toOurs + 5 < toTheirs;
}
// At the spaces of that lot themselves: within 15 m of one, and then until 25 m away.
bool atSpaces(int lot, float x, float y, bool before);
// At the tower: up at the game's own garage there (the sky garage, z 163), not down at ours (z 12 to 29). The game sets up one garage at a
// time, so the tower's arrivals go to one of the two: ours from below 90, the game's own from above 110. before: the answer so far.
bool upTop(float z, bool before);

// The lot a space at that position belongs to, -1: none. Once it is owned the game's own cars have to stay away from there. Also the
// handicap space between those of home 3's lot, where no car of the player's goes either. Not the tower's: that is a car park of its own.
inline constexpr Bay kHandicap{-406.159f, 1270.867f, 10.120f, 0};
int lotOfSpace(float x, float y, float z);
// Whether two records of the realty app's list are of one kind, by what they start with: the address of their kind. Where that lies
// changes with every load of a save, so no particular one can be asked for.
constexpr bool sameKind(uint64_t one, uint64_t other) { return one == other && !(one & 7) && one >= 0x10000 && one < 1ull << 47; }
// Whether a car park with its middle there can have such spaces.
bool mayHoldSpaces(float x, float y);

// The game's table of which items are unlocked: rows of 16 bytes {key, unused, where the flag is}, room a power of two, each key at its own
// place or the next free one after it. Where the key is, or where it would go; -1 when the table is nothing like that or too full to add to.
struct FlagRow { int at = -1; bool there = false; };
FlagRow flagRow(const uint8_t* rows, uint32_t room, uint32_t count, uint32_t key);

}  // namespace lots
