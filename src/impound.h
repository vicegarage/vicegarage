// Takes a marker off the map that says a car is impounded when there is none: left by a car the save has lost.
#pragma once
#include <cstdint>

namespace impound {
void saveLoaded();
void keep(uint8_t* gameBase, uint64_t now);  // script only, each frame while playing; it looks every few seconds
}
