// What the player chose, the same for all saves: the order in which the lots get cars, their prices, which of them are handed out for free, and which way the cars
// stand. Kept in ViceGarage.ini beside the plugin. Prices and free lots are set there only, with the game closed: the phone app has no buying in it.
#pragma once
#include <cstdint>
#include <string>

#include "lot_rules.h"

namespace lots {

struct Settings {
    Order order;
    uint32_t dollars[kLots];
    uint32_t noseIn;  // 1: the cars stand with the nose away from the lane
    uint32_t give;    // bit per lot: handed out for free in every save played, as soon as the save is loaded
    uint32_t nearest;  // 1: a car put away goes to the nearest garage, ours or the game's, as without the mod; 0: our lots first, in their order
};
Settings defaults();
Settings read(const std::string& text);  // a line that makes no sense counts as not there
std::string write(const Settings&);
// Handed out without buying: named in give, or priced 0 (the realty app does not list a lot that costs nothing).
bool isFree(const Settings&, int lot);

}  // namespace lots

namespace settings {
void load(void* module);  // once, at the start
const std::wstring& folder();  // the plugins folder, once loaded
lots::Settings now();     // from any thread
void set(const lots::Settings&);
void save();              // when something changed. Touches the disk: from the mod's own thread only
}  // namespace settings
