#include "impound.h"

#include "game.h"
#include "host.h"
#include "impound_rules.h"
#include "owned.h"

namespace impound {
namespace {

// The spots of the game's eleven impound lots, two each. As places on the map they are all called "Tracked Vehicle" and are shown while they are
// "discovered", which the save keeps apart from the cars.
constexpr uint32_t kSpots[] = {0xF1FF0DF6, 0xDB4C121C, 0x0E981A77, 0x21752675, 0x712D2F32, 0xE9164D0F, 0xBB674DE5, 0x41C75223, 0x92EC72B0, 0x4B2E79E7, 0x007287F0,
                               0x8EA59A90, 0x02D9AFAB, 0x9D6CB579, 0x3360B556, 0xF6A3B889, 0x8871D224, 0x8C48E3D5, 0x6F46E597, 0xC930E978, 0x0D82F689, 0x9EA3FE88};
constexpr uint64_t kEvery = 5000;  // ms

Watch g_watch;
uint64_t g_next = 0;

bool marked(uint32_t spot) { return (host::native(0xABB2FEE2751F2952ull, {spot}) & 0xFF) != 0; }  // _IS_DISCOVERED_CONTENT_LOCATION
void unmark(uint32_t spot) { host::native(0xC663AE0D5D968A80ull, {spot, 0}); }                    // _CLEAR_STATE_FLAG_OF_CONTENT_LOCATION: number 0 is "discovered"

Seen look(uint8_t* base) {
    Seen s;
    s.complete = owned::countImpounded(base, s.cars, s.impounded);
    if (s.complete && s.cars > 0 && s.impounded == 0)
        for (const uint32_t p : kSpots) s.marked += marked(p);
    return s;
}

}  // namespace

void saveLoaded() { g_watch.forget(), g_next = 0; }

void keep(uint8_t* base, uint64_t now) {
    if (now < g_next) return;
    g_next = now + kEvery;
    if (!g_watch.clear(look(base), now)) return;
    int cars = 0, impounded = 0;  // once more, right before: nothing is taken away from a car that just came there
    if (!owned::countImpounded(base, cars, impounded) || cars <= 0 || impounded != 0) return;
    for (const uint32_t p : kSpots)
        if (marked(p)) unmark(p), game::logf("impound spot %08X: its marker was left over, none of the %d cars is impounded; %s", p, cars, marked(p) ? "it stays" : "taken off the map");
}

}  // namespace impound
