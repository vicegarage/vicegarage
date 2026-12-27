// Our own parking lots, in the game's own system: its realty app sells them, and the game counts their spots, parks the
// cars, saves them and offers them in its car delivery app. Nothing here spawns a car or draws a menu.
#pragma once
#include <windows.h>

#include <cstdint>

namespace property {
// As soon as the game is in memory, seconds before start(): VISE 1.0.0 and later. Nothing can be logged yet.
void startEarly(uint8_t* gameBase, uint32_t build);
bool supported();  // the game build is the one the mod was made for
bool start();      // when the loader starts the mod: the records must be there before a save loads
void stop();       // when VISE stops it
void script();     // puts the lots on sale as the player gets to the homes, and lets the stored cars drive

// Script only. A lot is numbered as in lots.h.
bool owned(int lot);
// The keys of the registered cars, as the game's pool has them now. How many; never more than room.
int carKeys(uint32_t* keys, int room);
// Script only. Cars came to that garage, ours or the game's, or left it, by way of the app: if the player is near, it is filled anew.
void carsChanged(uint32_t property);
}  // namespace property
