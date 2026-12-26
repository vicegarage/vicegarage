// The player's garages and cars as the app shows them, and what moving and restoring does. Nothing of the game in here.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace garages {

// A car of the player's. number: the game's own for it, the same in every save the car is in.
struct Car {
    uint32_t idLo = 0, idHi = 0, key = 0, number = 0, look = 0;
    uint32_t garage = 0;  // 0: it is out, or kept without a garage
    int space = -1;       // from 0
    bool loose = false;   // the game keeps it in a list of its own, for cars that have no garage
    bool story = false;   // the story keeps it where it is
    std::string name, plate;
};
struct Garage {
    uint32_t item = 0;
    int spaces = 0;
    std::string name;
};
struct Spot {
    uint32_t garage = 0;
    int space = -1;
    explicit operator bool() const { return garage && space >= 0; }
    bool operator==(const Spot& o) const { return garage == o.garage && space == o.space; }
};
struct View {  // the garages the player owns, in the order they are shown
    std::vector<Garage> garages;
    std::vector<Car> cars;
    std::vector<Spot> others;  // where a vehicle stands that carAt does not find: one that is held elsewhere than in the garage, for instance
    const Garage* garage(uint32_t item) const;
    int carAt(uint32_t garage, int space) const;  // -1: none
    int byNumber(uint32_t number) const;
    bool usable(Spot) const;  // it is there and none of the others stands there. One of the cars may
    bool other(Spot) const;
    int taken(uint32_t garage) const;
    int firstFree(uint32_t garage) const;  // -1: full
};

// One step: that car into that space. No spot: into the game's list for cars without a garage.
struct Step { uint32_t number = 0; Spot to; };
// What it takes to get the car there. Empty: it can't be. One without a garage goes to an empty space only. Two cars change places by way of a free space, so that a save made meanwhile has both.
std::vector<Step> move(const View&, uint32_t number, Spot to);

// What is restored from a file with these cars, and where to. files: the garages by name, as the file has them.
struct Restore {
    std::vector<std::string> missing;  // garages of cars in the file that the player doesn't own
    int noSpace = 0;                   // how many more free spaces it takes
    struct One { int car; Spot to; };
    std::vector<One> cars;  // those the save doesn't have
    bool possible() const { return missing.empty() && !noSpace && !cars.empty(); }
};
Restore restore(const View& save, const View& file);

}  // namespace garages
