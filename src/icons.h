// The lots' icons on the minimap and the map.
#pragma once
#include <cstdint>
#include "lot_rules.h"

namespace icons {
// Makes the lot's icon what it should be. For the script, now and then: the game drops icons when a save is loaded.
void keep(int lot, lots::Icon icon);
// How many cars stand in the lot. Its icon then has the game's own number badge, 1 to 20 (20: 20 or more).
void setCars(int lot, int cars);
// The game's questions about our places' icons and positions get an answer. Null when it is in, otherwise why not.
const char* answer(uint8_t* gameBase);
// Puts the lots among the places the map can go to ("View on map"). After answer.
const char* onMap(uint8_t* gameBase);
}  // namespace icons
