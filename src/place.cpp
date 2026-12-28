#include "place.h"

#include "game.h"
#include "lots.h"
#include "owned.h"
#include "place_rules.h"
#include "rows.h"

namespace place {
namespace {
constexpr uint64_t kEvery = 1000;  // ms
Watch g_watch;
uint64_t g_next = 0;
owned::List g_all;
}  // namespace

void saveLoaded() { g_watch.forget(), g_next = 0; }

void keep(uint8_t* base, uint64_t now, const bool* ownedLots) {
    if (now < g_next) return;
    g_next = now + kEvery;
    if (!owned::read(base, g_all)) return g_watch.forget();
    for (int i = 0; i < g_all.count; i++) {
        const owned::Vehicle& v = g_all.all[i];
        Seen s;
        for (int g = 0; g < lots::kLots && !s.lot; g++)
            if (ownedLots[g] && owned::heldIn(v, lots::kAll[g].item)) s.lot = lots::kAll[g].item;
        if (!s.lot || !rows::copy(&s.number, v.item + 0x5C, 4) || !rows::copy(&s.space, v.item + 0x54, 4)) continue;
        s.slot = v.slot, s.garage = v.garage, s.state = v.state, s.usedBy = v.inUseBy;
        if (!g_watch.look(s, now)) continue;
        const bool ok = rows::copy(v.item + 0x54, &s.slot, 4) && rows::copy(v.item + 0x70, &s.lot, 4);
        game::logf("%08X (%08X) lies in %08X, its record said %08X space %08X: %s", v.key, s.number, s.lot, s.garage, s.space, ok ? "put right" : "it could not be put right");
    }
}

}  // namespace place
