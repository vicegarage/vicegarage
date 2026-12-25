// Favourites in the delivery app, the part that needs no game: the order of the stored cars, the list of favourites, how it is kept in a save.
#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace favourites_rules {

constexpr size_t kRoom = 400;  // favourites at most: the game has room for 400 registered cars, and a save's blob for 4096 bytes

// Where each stored car goes: order[i] is the place in `keys` of the car that comes i-th. Favourites that are in `keys` first, in the order of `favs`,
// then the others as they were.
std::vector<uint32_t> order(const std::vector<uint32_t>& keys, const std::vector<uint32_t>& favs);
// favs without the cars that are in no list any more (sold, lost).
std::vector<uint32_t> present(const std::vector<uint32_t>& favs, const std::vector<uint32_t>& allKeys);
// Marks or unmarks. True when the car is a favourite now. A new one over kRoom, or key 0, is refused: favs stay as they are.
bool toggle(std::vector<uint32_t>& favs, uint32_t key);
bool has(const std::vector<uint32_t>& favs, uint32_t key);

std::string pack(const std::vector<uint32_t>& favs);          // "VGF1", then 4 bytes a key, low byte first
std::vector<uint32_t> unpack(const char* data, size_t size);  // anything but a whole blob of ours: none

// A list of the app as the game keeps it: its count, its room and the size of an element. Only one that looks as expected is ever touched.
constexpr bool carList(uint32_t count, uint32_t room, uint32_t elementSize) { return elementSize == 0x40 && count <= room && room <= 512; }

}  // namespace favourites_rules
