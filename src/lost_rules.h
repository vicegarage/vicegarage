// The list of the player's vehicles that lies in each story save, and what a save lost by it. The same file in ViceGarage (cars, lots) and ViceGarageBoats
// (boats, marinas). No calls of the game, of VISE or of Windows here.
#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace lost {

constexpr int kMost = 400, kWitnesses = 16;  // as many as the game keeps vehicles; and see List
constexpr size_t kPiece = 4096, kPieces = 2;  // VISE keeps that many bytes under a name: the list is cut into two
constexpr size_t kHead = 17;                  // what comes before the witnesses

struct Thing {
    uint32_t number = 0, model = 0;  // number: the vehicle's own, the same in every save
    uint32_t place = 0;              // its garage or marina; 0: none
    int space = -1;                  // 0 to 126, -1: none
    uint32_t look = 0;               // a checksum of how it looks
    bool missing = false;            // it was missing at an earlier load, and the player has not decided yet
};
struct List {
    std::vector<Thing> things;
    // The numbers of some other vehicles in the save, which a loss does not take: by them it is known again as the same story.
    std::vector<uint32_t> witnesses;
    uint8_t owned = 0;  // a bit for each lot or marina
    uint8_t homes = 0;  // how far the player's homes went
};

// The number says nothing about whose story it is: the game gives that vehicle the same one in every story. (0: it has none.)
// NOT a final list: the two numbers it knows are what the only two independent stories at hand had in common (105 saves, 2026-12-27). There may be more, so this alone
// must never decide that something is given back: the homes and the player's yes stand behind it. Another player's save: compare its numbers and add what is shared.
bool everyStory(uint32_t number);
// The list's witnesses anew, from the numbers of the vehicles that are not on it and that a save without the mods keeps. After the list has its things.
void witness(List&, const std::vector<uint32_t>& others);

// At most kPieces * kPiece bytes. Things over kMost are left out, none of the missing ones before the others.
std::string pack(const List&);
enum class Got { nothing, good, broken, newer };  // newer: a later version of the mod wrote it, so it must not be written over
Got unpack(const char* from, size_t size, List&);  // empty unless good

// Whether the list is this save's. numbers: of all vehicles the game has anywhere.
// yes: two numbers match, whatever the homes say (the story takes one away at times); with fewer than two witnesses one is enough, if no home is gone.
// no: none does, and homes are gone: another story or a new game. unsure: all else. Nothing is said then, and it can only be picked by hand.
enum class Fit { no, unsure, yes };
Fit fits(const List&, int homes, const std::vector<uint32_t>& numbers);
// Whether a list from the file may be offered to a save that has a good list of its own: this story's, or the save has no vehicle that could tell. The file is
// shared by all saves, and another story's vehicles are not this one's to have.
bool mayOffer(const List&, int homes, const std::vector<uint32_t>& numbers);
// The things that the game has nowhere, as places in things.
std::vector<int> missing(const List&, const std::vector<uint32_t>& numbers);

}  // namespace lost
