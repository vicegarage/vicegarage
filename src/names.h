// The lots' names. The game shows a place by the text whose number is the place's own, and has none for ours.
#pragma once
#include <cstdint>

namespace names {
// Null when the game finds our names from now on, otherwise why not. host::unhook takes it back.
const char* add(uint8_t* gameBase);
void speak();  // "Set Priority" in the game's language, from the mod's script
}  // namespace names
