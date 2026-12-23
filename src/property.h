// Our own parking lots, in the game's own system: its realty app sells them, and the game counts their spots, parks the
// cars, saves them and offers them in its car delivery app. Nothing here spawns a car or draws a menu.
#pragma once
#include <windows.h>

#include <cstddef>
#include <cstdint>

namespace property {
bool supported();  // the game build is the one the mod was made for
bool start();      // when the loader starts the mod: the records must be there before a save loads
void stop();       // when VISE stops it
void script();     // puts the lots on sale as the player gets to the homes, and lets the stored cars drive

// Script only. A lot is numbered as in lots.h.
bool owned(int lot);
// For the app's list. The cars with a home space in a lot (parked there now or out with the player), in
// the order they got it; a car's home one space on (or back), and the car whose home that was takes its old one. From any thread.
struct LotCar {
    uint64_t car;
    int space;    // 0 on
    bool parked;  // false: out, its space kept for it
    char name[48];  // "" until it was seen at the lot
};
int lotCars(int lot, LotCar* out, int room);
void moveCar(int lot, uint64_t car, int step);
}  // namespace property
