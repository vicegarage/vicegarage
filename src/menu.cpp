#include "menu.h"

#include <atomic>
#include <cstdio>
#include <cstring>

#include "family.h"
#include "lots.h"
#include "settings.h"

namespace menu {
namespace {

std::atomic<State> g_state[lots::kLots];
std::atomic<bool> g_want[lots::kLots];
constexpr int kCars = lots::kLots, kWhere = kCars + 1, kAllFree = kWhere + 1, kDefaults = kAllFree + 1;  // the rows below the lots

void dollars(char (&to)[32], uint32_t n) {  // $1,000,000
    if (n >= 1000000) snprintf(to, sizeof(to), "$%u,%03u,%03u", n / 1000000, n / 1000 % 1000, n % 1000);
    else if (n >= 1000) snprintf(to, sizeof(to), "$%u,%03u", n / 1000, n % 1000);
    else snprintf(to, sizeof(to), "$%u", n);
}

// A lot that can still be given: not owned, not on its way already, and its state known.
bool canGive(int g) {
    const State is = g_state[g];
    return !g_want[g] && is != State::owned && is != State::unknown;
}

int32_t rows(family::Row* out, int32_t room) {
    if (room <= kDefaults) return 0;
    const lots::Settings s = settings::now();
    for (int g = 0; g < lots::kLots; g++) {
        family::Row& r = out[g] = {sizeof(family::Row), family::kCanChange | family::kSlider};
        r.place = lots::pricePlace(s.dollars[g]);
        const State is = g_state[g];
        const bool coming = g_want[g] && is != State::owned;
        snprintf(r.label, sizeof(r.label), "%s", lots::kAll[g].name);
        // "|": the app's list shows what follows in the price's place
        snprintf(r.state, sizeof(r.state), "%d spaces%s", lots::kAll[g].count, coming ? "|Yours soon" : is == State::owned ? "|Owned" : is == State::forSale ? "  \u00b7  For sale" : is == State::notYet ? "  \u00b7  Not on sale yet" : "");
        dollars(r.value, s.dollars[g]);
        if (coming) snprintf(r.note, sizeof(r.note), "Yours as soon as you are back in the game.");
        else if (is == State::owned) snprintf(r.note, sizeof(r.note), "Yours in this save. The price counts for your other saves.");
        else if (is == State::notYet) snprintf(r.note, sizeof(r.note), "In the realty app from home %d on. One price for all saves.", lots::kAll[g].home);
        else snprintf(r.note, sizeof(r.note), "For sale in the realty app. One price for all saves.");
        if (coming || is == State::owned || is == State::unknown) continue;
        r.does |= family::kCanSelect;
        snprintf(r.select, sizeof(r.select), "get it free");
        snprintf(r.ask, sizeof(r.ask), "Get %s for free? It will be yours in this save, as if you had bought it.", lots::kAll[g].name);
    }
    family::Row& c = out[kCars] = {sizeof(family::Row), family::kCanChange};
    snprintf(c.label, sizeof(c.label), "Cars are parked");
    snprintf(c.value, sizeof(c.value), "%s", s.noseIn ? "Nose in" : "Nose out");
    snprintf(c.options, sizeof(c.options), "Nose out|Nose in");
    snprintf(c.note, sizeof(c.note), "Which way cars stand in your lots. Parked cars turn round when you next arrive.");
    family::Row& w = out[kWhere] = {sizeof(family::Row), family::kCanChange};
    snprintf(w.label, sizeof(w.label), "Cars put away go to");
    snprintf(w.value, sizeof(w.value), "%s", s.nearest ? "Nearest garage" : "Your lots first");
    snprintf(w.options, sizeof(w.options), "Your lots first|Nearest garage");
    snprintf(w.note, sizeof(w.note), "%s", s.nearest ? "A car you put away goes to the nearest garage with room, yours or the game's." : "A car you put away goes to your lots first, the Set Priority one before the others.");
    family::Row& a = out[kAllFree] = {sizeof(family::Row), 0};
    int left = 0;
    for (int g = 0; g < lots::kLots; g++) left += canGive(g);
    snprintf(a.label, sizeof(a.label), "Get all lots for free");
    if (left) {
        a.does = family::kCanSelect;
        snprintf(a.note, sizeof(a.note), "Every lot you don't own yet becomes yours in this save. Prices stay as they are.");
        snprintf(a.select, sizeof(a.select), "get them free");
        if (left == 1) snprintf(a.ask, sizeof(a.ask), "Get the one lot you don't own yet for free? It will be yours in this save.");
        else snprintf(a.ask, sizeof(a.ask), "Get the %d lots you don't own yet for free? They will be yours in this save.", left);
    } else {
        bool known = true;
        for (int g = 0; g < lots::kLots; g++) known &= g_state[g] != State::unknown;
        snprintf(a.note, sizeof(a.note), "%s", known ? "All four lots are yours in this save, or on their way." : "Load a story save first.");
    }
    family::Row& r = out[kDefaults] = {sizeof(family::Row), family::kCanSelect};
    snprintf(r.label, sizeof(r.label), "Restore default prices");
    snprintf(r.note, sizeof(r.note), "Puts all four prices back to what they were.");
    snprintf(r.select, sizeof(r.select), "restore");
    snprintf(r.ask, sizeof(r.ask), "Put all four prices back to the defaults?");
    return kDefaults + 1;
}

void press(int32_t row, int32_t key) {
    if (row < 0 || row > kDefaults) return;
    lots::Settings s = settings::now();
    if (row == kDefaults) {
        memcpy(s.dollars, lots::defaults().dollars, sizeof(s.dollars));
    } else if (row == kCars) {
        if (key == family::kSelect) return;
        s.noseIn = !s.noseIn;
    } else if (row == kAllFree) {
        if (key != family::kSelect) return;
        for (int g = 0; g < lots::kLots; g++)
            if (canGive(g)) g_want[g] = true;
        return;
    } else if (row == kWhere) {
        if (key == family::kSelect) return;
        s.nearest = !s.nearest;
    } else if (key == family::kSelect) {
        g_want[row] = true;
        return;
    } else {
        s.dollars[row] = lots::otherPrice(s.dollars[row], key == family::kRight ? 1 : -1);
    }
    settings::set(s);
}

family::Section g_section{sizeof(family::Section), -2, "ViceGarage", "", rows, press};

}  // namespace

void join(const char* version) {
    snprintf(g_section.version, sizeof(g_section.version), "%s", version);
    family::join(&g_section);
}
void set(int lot, State s) { g_state[lot] = s; }
bool wanted(int lot) { return g_want[lot]; }
void done(int lot) { g_want[lot] = false; }
void forget() {
    for (int g = 0; g < lots::kLots; g++) g_want[g] = false, g_state[g] = State::unknown;
}

}  // namespace menu
