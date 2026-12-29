#include "menu.h"

#include <atomic>
#include <cstdio>
#include <cstring>

#include "family.h"
#include "lots.h"
#include "settings.h"
#include "words.h"

namespace menu {
namespace {

std::atomic<bool> g_done[lots::kLots];
constexpr int kCars = 0, kWhere = 1, kRows = 2;

int32_t rows(family::Row* out, int32_t room) {
    if (room < kRows) return 0;
    const lots::Settings s = settings::now();
    family::Row& c = out[kCars] = {sizeof(family::Row), family::kCanChange};
    words::fill(c.label, TR("Cars are parked"));
    words::fill(c.value, s.noseIn ? TR("Nose in") : TR("Nose out"));
    words::fill(c.options, "{a}|{b}", {{"a", TR("Nose out")}, {"b", TR("Nose in")}});
    words::fill(c.note, TR("Which way cars stand in your lots. Parked cars turn round when you next arrive."));
    family::Row& w = out[kWhere] = {sizeof(family::Row), family::kCanChange};
    words::fill(w.label, TR("Cars put away go to"));
    words::fill(w.value, s.nearest ? TR("Nearest garage") : TR("Your lots first"));
    words::fill(w.options, "{a}|{b}", {{"a", TR("Your lots first")}, {"b", TR("Nearest garage")}});
    words::fill(w.note, s.nearest ? TR("A car you put away goes to the nearest garage with room, yours or the game's.") : TR("A car you put away goes to your lots first, the Set Priority one before the others."));
    return kRows;
}

void press(int32_t row, int32_t key) {
    if (row < 0 || row >= kRows || key == family::kSelect) return;
    lots::Settings s = settings::now();
    if (row == kCars) s.noseIn = !s.noseIn;
    else s.nearest = !s.nearest;
    settings::set(s);
}

family::Section g_section{sizeof(family::Section), -2, "ViceGarage", "", rows, press};

}  // namespace

void join(const char* version) {
    snprintf(g_section.version, sizeof(g_section.version), "%s", version);
    family::join(&g_section);
}
bool wanted(int lot) { return !g_done[lot] && lots::isFree(settings::now(), lot); }
bool isDone(int lot) { return g_done[lot]; }
void done(int lot) { g_done[lot] = true; }
void forget() {
    for (int g = 0; g < lots::kLots; g++) g_done[g] = false;
}

}  // namespace menu
