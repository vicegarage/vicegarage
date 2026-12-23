// The game's records of how the registered cars look. Script only.
#pragma once
#include <cstdint>

#include "car_file.h"

namespace looks {
bool read(uint8_t* gameBase, uint32_t key, car_file::Look& out);
// A new record that looks like that, made as the game makes one. Its key; 0: it can't be made.
uint32_t make(uint8_t* gameBase, const car_file::Look&);
}  // namespace looks
