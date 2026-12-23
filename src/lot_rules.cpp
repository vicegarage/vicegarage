#include "lots.h"

#include <cstring>
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace lots {

int homeReached(const bool (&ownsHome)[6]) {
    for (int home = 5; home >= 2; home--)
        if (ownsHome[home]) return home;
    return 0;
}

int HomeGate::ask(uint64_t nowMs, bool playing, int home) {
    if (!playing) since_ = 0;
    else if (!since_ || home != home_) since_ = nowMs, home_ = home;
    settled_ = since_ && nowMs - since_ >= 3000;
    return settled_ ? home_ : 0;
}

float toSpaces(int lot, float x, float y) {
    float least = 1e9f;
    for (int i = 0; i < kAll[lot].count; i++) least = std::min(least, std::hypot(kAll[lot].bays[i].x - x, kAll[lot].bays[i].y - y));
    return least;
}

int nearLot(float x, float y, int before) {
    if (before >= 0 && toSpaces(before, x, y) < 230) return before;
    for (int lot = 0; lot < kTower; lot++)
        if (toSpaces(lot, x, y) < 200) return lot;
    return -1;
}

Visit::Say Visit::look(int here, uint32_t now) {
    Say say;
    if (here == lot && (lot < 0 || !now || now == who)) return say;
    if (lot >= 0) say.left = lot, say.by = who;
    lot = now ? here : -1;
    who = now;
    say.came = lot;
    return say;
}

std::string Visit::text() const {
    char t[40];
    snprintf(t, sizeof(t), "%d %u %d", lot, who, spots ? 1 : 0);
    return t;
}
bool Visit::read(const char* text) {
    int l = 0, s = 0;
    unsigned w = 0;
    if (sscanf_s(text, "%d %u %d", &l, &w, &s) != 3 || l < -1 || l >= kTower || !w) return false;
    lot = l, who = w, spots = s != 0;
    return true;
}

bool atSpaces(int lot, float x, float y, bool before) { return toSpaces(lot, x, y) < (before ? 25 : 15); }

bool drivenOff(float metres) { return metres > 10; }

bool upTop(float z, bool before) { return before ? z >= 90 : z > 110; }

int lotOfSpace(float x, float y, float z) {
    const auto is = [&](const Bay& b) { return std::hypot(b.x - x, b.y - y, b.z - z) < 1; };
    for (int lot = 0; lot < kTower; lot++)
        if (std::any_of(kAll[lot].bays, kAll[lot].bays + kAll[lot].count, is)) return lot;
    return is(kHandicap) ? 1 : -1;
}

bool mayHoldSpaces(float x, float y) {
    for (int lot = 0; lot < kTower; lot++)
        if (toSpaces(lot, x, y) < 80) return true;
    return false;
}

bool onSale(int lot, int home) { return home >= lot + 2; }

FlagRow flagRow(const uint8_t* rows, uint32_t room, uint32_t count, uint32_t key) {
    if (!rows || !key || !room || (room & (room - 1))) return {};
    for (uint32_t i = key & (room - 1), n = 0; n < room; i = (i + 1) & (room - 1), n++) {
        uint32_t k;
        memcpy(&k, rows + size_t(i) * 16, 4);
        if (k == key) return {static_cast<int>(i), true};
        if (!k) return {count < room / 4 * 3 ? static_cast<int>(i) : -1, false};
    }
    return {};
}

static Order putAt(const Order& order, int lot, int where) {  // where: how many of the others come before it
    Order o{};
    int n = 0;
    for (int other : order.lot) {
        if (other == lot) continue;
        if (n == where) o.lot[n++] = lot;
        o.lot[n++] = other;
    }
    if (n < kLots) o.lot[n] = lot;
    return o;
}
Order first(const Order& order, int lot) { return putAt(order, lot, 0); }
Order bought(const Order& order, const bool (&owned)[kLots], int lot) {
    int where = 0, n = 0;
    for (int other : order.lot) {
        if (other == lot) continue;
        n++;
        if (other > lot && owned[other]) where = n;
    }
    return putAt(order, lot, where);
}
int rankOf(const Order& order, const bool (&owned)[kLots], int lot) {
    int n = 0;
    for (int other : order.lot) {
        n += owned[other];
        if (other == lot) return owned[lot] ? n : 0;
    }
    return 0;
}

int chooseLot(const Order& order, const bool (&owned)[kLots], const int (&freeSpaces)[kLots]) {
    for (int lot : order.lot)
        if (owned[lot] && freeSpaces[lot] > 0) return lot;
    return -1;
}

int putAway(const Order& order, const bool (&owned)[kLots], const int (&freeSpaces)[kLots], int orderedFrom, bool drivenOut) {
    if (drivenOut) return orderedFrom;
    for (int lot : order.lot)
        if (lot == orderedFrom || (owned[lot] && freeSpaces[lot] > 0)) return lot;
    return orderedFrom;
}

}  // namespace lots

namespace lots {
uint32_t otherPrice(uint32_t dollars, int way) {
    const uint32_t from = way < 0 && dollars ? dollars - 1 : dollars;  // down from a border: the steps below it
    const uint32_t step = from < 20000 ? 500 : from < 200000 ? 5000 : from < 2000000 ? 50000 : 500000;
    if (way < 0) return dollars ? from / step * step : 0;
    const uint32_t up = (dollars / step + 1) * step;
    return up < kMostDollars ? up : kMostDollars;
}
int32_t pricePlace(uint32_t dollars) {
    int32_t below = 0, all = 0;  // the steps up to the price, and up to the most
    for (uint32_t p = 0; p < kMostDollars; p = otherPrice(p, 1), all++)
        if (p < dollars) below++;
    return (below * 10 + all / 2) / all;
}
}  // namespace lots
