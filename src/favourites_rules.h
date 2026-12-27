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

// The file beside the mod, for where VISE can't keep anything in the save (Tequila's native version): a car's number in a line, of all saves together.
// The numbers are the game's own, by chance, so those of another save do no harm.
// `ahead`, in lines with a "*" before the number: cars that were marked or unmarked where only the file could have it. For those the file goes before a save,
// until the player presses them where the save works.
std::string fileText(const std::vector<uint32_t>& favs, const std::vector<uint32_t>& ahead = {});
std::vector<uint32_t> fileRead(const std::string& text, char before = 0);  // the lines with that sign before the number; what is no number is left out
// What the player changed since: each car in `changed` is in `list` afterwards when it is in `now`, and not when it isn't.
void follow(std::vector<uint32_t>& list, const std::vector<uint32_t>& changed, const std::vector<uint32_t>& now);

// A list of the app as the game keeps it: its count, its room and the size of an element. Only one that looks as expected is ever touched.
constexpr bool carList(uint32_t count, uint32_t room, uint32_t elementSize) { return elementSize == 0x40 && count <= room && room <= 512; }

}  // namespace favourites_rules
