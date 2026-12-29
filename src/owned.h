// The vehicles the player has registered, read from the game's own inventories. Reading only: from any of the game's script threads.
#pragma once
#include <cstdint>
#include <vector>

namespace owned {

struct Vehicle {
    uint8_t* item;      // the game's item of it
    uint32_t idLo, idHi, key;  // key: the kind of vehicle
    uint32_t slot, garage, look, inUseBy, state;
    uint32_t inventory;
    bool amongUsed;     // it lies with the vehicles in use, whether it is one or not
    bool loose;         // it lies with those the game keeps without a garage
    bool empty() const { return !look && !state && !garage; }  // a leftover without a look, a state or a place: no vehicle can be made of it
    bool inUse() const { return (state & 0x800) != 0; }  // the one a character drives, not stored anywhere
};
constexpr uint32_t kInUse = 0x9D966C16, kNoGarage = 0xD74179C5;  // what holds the vehicles in use, and those that have no garage
constexpr int kMost = 400;
struct List {
    int count = 0;
    Vehicle all[kMost];
    const Vehicle* inUse(uint32_t who) const;
    const Vehicle* byLook(uint32_t look) const;
    const Vehicle* byId(uint32_t lo, uint32_t hi) const;
    const Vehicle* byNumber(uint32_t number) const;  // as the game writes it on the vehicle
};
// False when the inventories are not there, as while a save loads.
bool read(uint8_t* gameBase, List& out);

// Where each registered vehicle is by its own record, whatever holds it. More than read() finds: a car can hang on something that is no garage
// while its record names a garage and a space, and the game puts it out there.
struct Parked { uint32_t number, garage, slot; };
// False when a part of it can't be read: then nothing is known to be free.
bool parked(uint8_t* gameBase, std::vector<Parked>& out);
// All records of registered vehicles, whatever holds them, and how many of them are in the impound. False when any part can't be read.
// Whether the game has a vehicle with that number anywhere, also when that can't be told.
bool exists(uint8_t* gameBase, uint32_t number);
// Which of these awards the save notes as received, by either character. The note stays when what the award gave is gone. false: not readable.
bool received(uint8_t* base, const uint32_t* awards, int n, bool* had);
bool countImpounded(uint8_t* gameBase, int& all, int& impounded);

// The item that holds a garage's slots, for the player's own property. Its id: where a vehicle is moved to.
struct Holder { uint32_t idLo = 0, idHi = 0, taken[256] = {}; int count = 0; };
bool holderOf(uint8_t* gameBase, uint32_t property, Holder& out);
// Whether it lies in one of that property's spaces, whatever its own record says.
bool heldIn(const Vehicle&, uint32_t property);

// The character whose inventory that is, as the game writes it into the vehicle he or she uses.
constexpr uint32_t whoOf(uint32_t inventory) { return inventory == 0xC0000002 ? 0xD058819F : inventory == 0xC0000003 ? 0x072B3FF4 : 0; }

// The item that holds the vehicles in use, both characters', and the one for vehicles that have no garage. freeSlot: 0 when it is full.
enum class In { use, loose };
bool holderOf(uint8_t* gameBase, In, Holder& out);
uint32_t freeSlot(In, const Holder&);
constexpr uint32_t kInUseSlots[] = {0x1142580E, 0x2255FA35, 0xA772847C, 0xCBE84D67, 0xD6AA62EB};

// The money in the bank, which both share: the stacks it is in.
struct Stack { uint32_t idLo, idHi; uint64_t dollars; };
struct Money { Stack stacks[16]; int count = 0; uint64_t dollars = 0; };
bool money(uint8_t* gameBase, Money& out);

}  // namespace owned
