// What the player chose, the same for all saves: the order in which the lots get cars, their prices, and which way the cars stand. Kept in ViceGarage.ini beside the plugin.
#pragma once
#include <cstdint>
#include <string>

#include "lot_rules.h"

namespace lots {

constexpr int kArrangeMost = 40;  // The spaces that can be arranged in a lot. Not the tower's

struct Settings {
    Order order;
    uint32_t dollars[kLots];
    uint32_t noseIn;  // 1: the cars stand with the nose away from the lane
    uint32_t nearest;  // 1: a car put away goes to the nearest garage, ours or the game's, as without the mod; 0: our lots first, in their order
    uint8_t space[kLots][kArrangeMost];  // The space (0 on) each car slot of a lot stands in, as the player arranged them
};
// Where a lot's car slot stands, and which slot stands in a space. The tower's are never arranged.
int bayOf(const Settings&, int lot, int slot);
int slotAt(const Settings&, int lot, int bay);
int arranged(int lot);  // how many of its spaces can be arranged, 0: none
// The two spaces change their cars.
Settings swapBays(Settings, int lot, int bayA, int bayB);
Settings defaults();
Settings read(const std::string& text);  // a line that makes no sense counts as not there
std::string write(const Settings&);

}  // namespace lots

namespace settings {
void load(void* module);  // once, at the start
const std::wstring& folder();  // the plugins folder, once loaded
lots::Settings now();     // from any thread
void set(const lots::Settings&);
void save();              // when something changed. Touches the disk: from the mod's own thread only
}  // namespace settings
