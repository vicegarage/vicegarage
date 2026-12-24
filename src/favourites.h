// Favourites in the game's car delivery app: a stored car's lines get "Add to Favorites", and favourites come first among the stored cars, with a star.
#pragma once
#include <cstdint>

namespace favourites {
void add(uint8_t* gameBase);  // once, when the mod's other hooks are in
void keep();                  // from the mod's script, every frame: goes into the app when it can, and keeps the favourites in the save
// A message of the phone's screen that the app's script is about to get. True when it was a press on our line: it says "has the focus" now.
bool message(uint32_t* out);
constexpr uint32_t kAddText = 0x71229E16, kRemoveText = 0x522191EB;  // texts the game has none for
const char* words(uint32_t text);  // our line's words for a text the game asks for, or null
}  // namespace favourites
