// The lots' names. The game shows a place by the text whose number is the place's own, and has none for ours.
#pragma once
#include <cstddef>
#include <cstdint>

namespace names {
// Null when the game finds our names from now on, otherwise why not. host::unhook takes it back.
const char* add(uint8_t* gameBase);
// The game's text for a key (a car's display name, say) into out. False when the game has none, or
// hasn't looked up a text yet.
bool text(uint32_t key, char* out, size_t room);
}  // namespace names
