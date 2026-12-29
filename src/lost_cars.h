// Cars and lots that a save lost come back (B-085). The list of what the player has lies in each story save, how the cars look in a file beside the plugin; after a
// load the two are compared with what the game has, and what is missing is offered in the app's Cars tab. Nothing comes back without the player's yes.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

#include "lost_texts.h"

namespace lost_cars {

struct Lots {
    const bool* owned;      // by lot
    int home;               // the player's highest with a lot, 0: none yet
    bool (*owns)(int lot);  // asks the game
    int (*give)(int lot);   // for nothing. 1: given, 0: ask again next frame, -1: refused
};
void start();  // at the mod's start: asks VISE for the save's data
void disk();   // from the mod's own thread, again and again: reads and writes the file
// All below from the script.
void saveLoaded();
unsigned lostLots();  // that the save's list has and the game has not, a bit each; 0 until that is known
void frame(uint8_t* gameBase, const Lots&);  // only when it is certain what the player owns
bool news();  // missing(), bringing() or said() are others than when this was last asked
const lost_texts::Count& missing();
bool bringing();
std::string said();  // how the last press went, once
void bring();
// Lists from the file that have cars this save does not: only where the save can't keep its own list (Tequila's native mode) or has a damaged one.
struct Earlier { std::string when, what; lost_texts::Count missing; };
const std::vector<Earlier>& earlier();
void bringEarlier(size_t which);
void forget();

}  // namespace lost_cars
