// The Cars tab in the ViceGarage app: moving cars between garages, and the file they are backed up to and restored from.
#pragma once
#include <cstdint>

namespace cars {
void join(const char* version);  // once, at the start, after the mod's own section
void tick(uint8_t* gameBase);    // script: every frame while a save is played
void saveLoaded();
void disk();  // the mod's own thread: reads and writes the file
}  // namespace cars
