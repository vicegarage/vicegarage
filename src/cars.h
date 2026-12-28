// The Cars tab in the ViceGarage app: moving cars between garages, and the file they are backed up to and restored from.
#pragma once
#include <cstdint>
#include <vector>

#include "garage_rules.h"

namespace cars {
void join(const char* version);  // once, at the start, after the mod's own section
void tick(uint8_t* gameBase);    // script: every frame while a save is played
void saveLoaded();
bool busy();                     // a car is being moved or restored
bool sitsIn(const std::vector<garages::Step>&);  // the player, in one of these cars: it can't be taken from under them
void disk();  // the mod's own thread: reads and writes the file
}  // namespace cars
