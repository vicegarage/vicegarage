// The player's garages, ours and the game's, and the cars in them: reading them, and putting a car somewhere else. Script only.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

#include "car_file.h"
#include "garage_rules.h"

namespace garages {

// The player's cars in short, and the numbers of all other vehicles. others: the story's cars, which every save keeps; known: boats, what goes in no garage, what has
// no look. Quick enough for twice a second.
struct Kept { uint32_t number, key, look, garage; int space; };  // space -1: it is out, impounded or in no garage
bool kept(uint8_t* gameBase, std::vector<Kept>& cars, std::vector<uint32_t>& others, std::vector<uint32_t>& known);
std::string nameOf(uint32_t key);  // of that kind of car, in the game's language
bool canBring(uint8_t* gameBase, uint32_t key);

// False when the game has none of it yet, as while a save loads.
bool read(uint8_t* gameBase, View& out);
// These take some frames, and need records::ask() to have said yes. False: the game refused, and nothing has changed.
bool carry(uint8_t* gameBase, const Step&);
// All steps, or none: what was done is undone when one is refused. The view is from before them.
bool carryAll(uint8_t* gameBase, const View&, const std::vector<Step>&);
// A car of the file, given to the player for nothing.
bool bring(uint8_t* gameBase, const Car&, const car_file::Look&, Spot to);

}  // namespace garages
