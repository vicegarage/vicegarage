// Keeps the records of the cars in our lots true: which garage and space they name (B-060).
#pragma once
#include <cstdint>

namespace place {
void saveLoaded();
void keep(uint8_t* gameBase, uint64_t now, const bool* ownedLots);  // script, while a save is played
}  // namespace place
