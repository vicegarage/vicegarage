#include "garage_rules.h"

#include <algorithm>

namespace garages {

const Garage* View::garage(uint32_t item) const {
    for (const Garage& g : garages)
        if (g.item == item) return &g;
    return nullptr;
}
int View::carAt(uint32_t garage, int space) const {
    for (size_t i = 0; i < cars.size(); i++)
        if (garage && space >= 0 && cars[i].garage == garage && cars[i].space == space) return static_cast<int>(i);
    return -1;
}
int View::byNumber(uint32_t number) const {
    for (size_t i = 0; i < cars.size(); i++)
        if (number && cars[i].number == number) return static_cast<int>(i);
    return -1;
}
bool View::other(Spot s) const { return std::find(others.begin(), others.end(), s) != others.end(); }
bool View::usable(Spot s) const {
    const Garage* g = garage(s.garage);
    return g && s.space >= 0 && s.space < g->spaces && !other(s);
}
int View::taken(uint32_t garage) const {
    return static_cast<int>(std::count_if(cars.begin(), cars.end(), [&](const Car& c) { return c.garage == garage && c.space >= 0; }) +
                            std::count_if(others.begin(), others.end(), [&](const Spot& s) { return s.garage == garage && carAt(s.garage, s.space) < 0; }));
}
int View::firstFree(uint32_t garage) const {
    const Garage* g = this->garage(garage);
    for (int s = 0; g && s < g->spaces; s++)
        if (usable({garage, s}) && carAt(garage, s) < 0 && !reservation({garage, s})) return s;
    return -1;
}
const Reserved* View::reservation(Spot s) const {
    for (const Reserved& r : reserved)
        if (r.at == s) return &r;
    return nullptr;
}
const Reserved* View::reservationOf(uint32_t number) const {
    for (const Reserved& r : reserved)
        if (number && r.number == number) return &r;
    return nullptr;
}

namespace {
std::vector<Step> bring(const View& v, uint32_t number, Spot to) {
    const int i = v.byNumber(number);
    if (i < 0 || !v.usable(to)) return {};
    const Car& c = v.cars[i];
    const Spot from{c.garage, c.space};
    if ((!from && !c.loose) || c.story || from == to) return {};
    const int other = v.carAt(to.garage, to.space);
    if (other < 0) return {{number, to}};
    if (!v.usable(from) || v.cars[other].story || !v.cars[other].number) return {};
    Spot by;
    for (const Garage& free : v.garages)
        if (const int s = by ? -1 : v.firstFree(free.item); s >= 0) by = {free.item, s};
    return {{number, by}, {v.cars[other].number, from}, {number, to}};
}
}  // namespace
std::vector<Step> move(const View& v, uint32_t number, Spot to) {
    const Reserved* r = v.reservation(to);
    return r && r->number != number ? std::vector<Step>{} : bring(v, number, to);
}
std::vector<Step> keepReserved(const View& v) {
    for (const Reserved& r : v.reserved) {
        const int c = v.byNumber(r.number), on = v.carAt(r.at.garage, r.at.space);
        if (!v.usable(r.at) || (c >= 0 && c == on)) continue;
        const Spot is = c < 0 ? Spot{} : Spot{v.cars[c].garage, v.cars[c].space};
        if (is && v.garage(is.garage)) {
            if (std::vector<Step> s = bring(v, r.number, r.at); !s.empty()) return s;
        } else if (on >= 0 && !v.cars[on].story && v.cars[on].number) {
            for (const Garage& g : v.garages)
                if (const int free = v.firstFree(g.item); free >= 0) return {{v.cars[on].number, {g.item, free}}};
        }
    }
    return {};
}

Restore restore(const View& save, const View& file) {
    Restore r;
    std::vector<uint32_t> asked, numbers;
    std::vector<Spot> used;
    const auto free = [&](Spot s) {
        return save.usable(s) && save.carAt(s.garage, s.space) < 0 && !save.reservation(s) && std::find(used.begin(), used.end(), s) == used.end();
    };
    std::vector<int> homeless;
    for (size_t i = 0; i < file.cars.size(); i++) {
        const Car& c = file.cars[i];
        if (c.story) continue;
        if (c.garage && std::find(asked.begin(), asked.end(), c.garage) == asked.end()) {
            asked.push_back(c.garage);
            const Garage* g = file.garage(c.garage);
            if (!save.garage(c.garage)) r.missing.push_back(g ? g->name : "a garage");
        }
        if (save.byNumber(c.number) >= 0 || std::find(numbers.begin(), numbers.end(), c.number) != numbers.end()) continue;
        numbers.push_back(c.number);
        if (const Spot old{c.garage, c.space}; free(old)) used.push_back(old), r.cars.push_back({static_cast<int>(i), old});
        else homeless.push_back(static_cast<int>(i));
    }
    for (const int i : homeless) {
        Spot to;
        const auto look = [&](uint32_t garage, int spaces) {
            for (int s = 0; !to && s < spaces; s++)
                if (free({garage, s})) to = {garage, s};
        };
        if (const Garage* g = save.garage(file.cars[i].garage)) look(g->item, g->spaces);
        for (const Garage& g : save.garages) look(g.item, g.spaces);
        if (to) used.push_back(to), r.cars.push_back({i, to});
        else r.noSpace++;
    }
    std::sort(r.cars.begin(), r.cars.end(), [](const Restore::One& a, const Restore::One& b) { return a.car < b.car; });
    return r;
}

}  // namespace garages
