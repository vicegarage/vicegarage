// "Set Priority" in the game's realty app: the line above "Set destination" and "View on map" of a lot that's the player's own.
#pragma once
#include <cstdint>

namespace realty {
// Null when it is in, otherwise why not. owned and first are asked and told from the game's scripts.
const char* add(uint8_t* gameBase, bool (*owned)(int lot), void (*first)(int lot));
bool priorityLine();          // whether the app's "Buy" line is ours now
void changed(uint8_t* field);  // tells the phone's screen that what it shows from there is another now. From the game's scripts only
void pictureChanged();        // a lot has another picture: an open app shows it
constexpr uint32_t kBuyText = 0x4DC9F8C8;
}  // namespace realty
