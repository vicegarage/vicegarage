// The game's own requests for the player's things: buying, moving and removing a vehicle. Script only, once records::ask() said yes; each takes
// some frames. False when the game refuses, and then nothing has changed.
#pragma once
#include <cstdint>

#include "owned.h"

namespace deal {

// One such item into that slot of the parent item. The game takes the item's price from the player by itself.
bool buy(uint32_t inventory, const owned::Money&, uint32_t item, const owned::Holder& parent, uint32_t slot);
// The vehicle's item into that slot of the parent item.
bool move(uint32_t inventory, const owned::Vehicle&, const owned::Holder& parent, uint32_t slot);
// The vehicle is registered no longer. Nothing is paid for it.
bool remove(uint32_t inventory, const owned::Vehicle&);

}  // namespace deal
