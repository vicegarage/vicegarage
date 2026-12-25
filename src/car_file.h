// The file with the player's cars: text, one car a line, with a checksum at its end. Nothing of the game in here.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

#include "garage_rules.h"

namespace car_file {

// How a car looks, as the game keeps it: its paint and parts are the list.
struct Look {
    uint32_t flags[4] = {}, base = 0, second = 0;
    uint16_t seed = 0;
    char plate[8] = {};
    std::vector<uint32_t> parts;
};
struct File {
    std::string when;  // "23 Dec 2026, 14:32"
    garages::View view;  // the garages the cars are in, by name, and the cars
    std::vector<Look> looks;  // one for each car
};
// Only what belongs in it: cars of the player's own with a look, and the garages those are in.
std::string write(const File&);
// Null when it is whole, else what is wrong with it.
const char* read(const std::string& text, File& out);

}  // namespace car_file
