// The game's type records that its requests about the player's things have to point to. They are in its memory, found by their ids.
#pragma once
#include <cstdint>

namespace records {

enum Kind { kAward, kInfo, kMove, kBuy, kPayment, kStacks, kRemove, kKinds };

// Whether they are there. soon: the search is going on, ask again. The script never waits for it: cars arrive at the lots meanwhile.
enum class Can { no, soon, yes };
// needed: how many of the kinds, from the first. A search that didn't find them all is not made again until another save is loaded.
Can ask(int needed = kKinds);  // script only
void saveLoaded();
uint64_t at(Kind);         // the record's address, once ask() said yes
uint64_t head(Kind);   // and its first number
void stop();                     // the mod is stopping: a search that is going on ends

}  // namespace records
