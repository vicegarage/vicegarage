// The lots' icons on the minimap and the map.
#pragma once
#include <cstdint>
#include "lot_rules.h"

namespace icons {
// Makes the lot's icon what it should be. For the script, now and then: the game drops icons when a save is loaded.
void keep(int lot, lots::Icon icon);
void saveLoaded();
// The game's questions about our places' icons and positions get an answer. Null when it is in, otherwise why not.
const char* answer(uint8_t* gameBase);
// Puts the lots among the places the map can go to ("View on map"). After answer.
const char* onMap(uint8_t* gameBase);
}  // namespace icons
