// What the game's realty app needs to sell a lot: a price, texts, and the mark that it is for sale in this save.
#pragma once
#include <cstdint>

namespace listing {

// The garage on sale whose price and texts ours are copied from, and its place.
constexpr uint32_t kLikeItem = 0x3CE76600, kLikePlace = 0x0F5C8469;

// Puts the rows of all lots in, again if the game has read its tables anew. True when they are in. Cheap when nothing changed.
bool add(uint8_t* gameBase);
bool setPrice(int lot, uint32_t dollars);

// What a vehicle costs, by its item. False: it has no price.
bool price(uint32_t item, uint32_t& dollars);
bool setPriceOf(uint32_t item, uint32_t dollars);

// -1: the game doesn't know the lot (yet). 0: not for sale in this save. 1: for sale, or bought.
int unlocked(int lot);
void unlock(int lot);
// For unlocked() == -1, once the save is there: the game made its table of flags before ours were in. False: it is not as expected.
bool addFlag(int lot);

}  // namespace listing
