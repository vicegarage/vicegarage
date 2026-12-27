// Spaces in the mod's lots that are kept for one car (B-100): the player reserves them in the app's Cars tab. The game puts cars away as it likes; what does not fit
// the reservations is put right a moment later, whatever the way was. They lie in the save, and in a file where a save can't keep them (Tequila's native mode).
#pragma once
#include <cstdint>
#include <vector>

#include "garage_rules.h"

namespace reserved {
void start();  // at the mod's start: asks VISE for the save's data
void disk();   // from the mod's own thread, again and again
// All below from the script.
void saveLoaded();
void frame(uint8_t* gameBase);  // only when it is certain what the player owns, and nothing else moves cars
bool news();                    // cars were put elsewhere, or a reservation ended, since this was last asked
std::vector<garages::Reserved> all();
void set(uint32_t number, garages::Spot);
void release(uint32_t number);
}  // namespace reserved
