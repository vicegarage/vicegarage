#include "car_file.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace car_file {
namespace {

constexpr char kHead[] = "ViceGarage cars 1";

uint64_t sumOf(const std::string& s) {  // line ends don't count: an editor may change them
    uint64_t h = 0xCBF29CE484222325ull;
    for (const char c : s)
        if (c != '\r') h = (h ^ static_cast<uint8_t>(c)) * 0x100000001B3ull;
    return h;
}
std::string plain(const std::string& s) {
    std::string r;
    for (const char c : s) r += static_cast<uint8_t>(c) < 0x20 ? ' ' : c;
    return r;
}
std::string shown(const char (&plate)[8]) {
    std::string r;
    for (const char c : plate)
        if (c >= 0x20 && c < 0x7F) r += c;
    while (!r.empty() && r.back() == ' ') r.pop_back();
    return r;
}
// Reads a line's numbers, all hexadecimal, one after the other.
struct In {
    const char* p;
    bool ok = true;
    uint32_t next() {
        char* end = nullptr;
        const unsigned long v = strtoul(p, &end, 16);
        ok = ok && end != p;
        p = end;
        return static_cast<uint32_t>(v);
    }
    std::string rest() const { return *p == ' ' ? p + 1 : p; }
};

}  // namespace

std::string write(const File& f) {
    std::string t = std::string(kHead) + "\r\nsaved " + plain(f.when) + "\r\n", cars;
    std::vector<uint32_t> in;
    int n = 0;
    char b[200];
    for (size_t i = 0; i < f.view.cars.size() && i < f.looks.size(); i++) {
        const garages::Car& c = f.view.cars[i];
        const Look& l = f.looks[i];
        if (c.story || !c.number || !l.base || l.parts.empty()) continue;
        if (c.garage && std::find(in.begin(), in.end(), c.garage) == in.end()) in.push_back(c.garage);
        uint32_t plate[2];
        memcpy(plate, l.plate, 8);
        snprintf(b, sizeof(b), "car %08X %08X %08X %X %X %X %X %X %08X %08X %X %08X %08X %X", c.key, c.number, c.garage, c.space + 1, l.flags[0], l.flags[1], l.flags[2], l.flags[3], l.base, l.second, l.seed, plate[0], plate[1],
                 static_cast<unsigned>(l.parts.size()));
        cars += b;
        for (const uint32_t p : l.parts) snprintf(b, sizeof(b), " %X", p), cars += b;
        cars += " " + plain(c.name) + "\r\n", n++;
    }
    for (const uint32_t item : in) {
        const garages::Garage* g = f.view.garage(item);
        snprintf(b, sizeof(b), "garage %08X ", item), t += b;
        t += plain(g ? g->name : "a garage") + "\r\n";
    }
    t += cars;
    snprintf(b, sizeof(b), "end %X %016llX\r\n", n, static_cast<unsigned long long>(sumOf(t)));
    return t + b;
}

const char* read(const std::string& text, File& out) {
    out = {};
    // In the game's language where it is shown (car_pages.cpp): TR("it is damaged or was changed") TR("it is no list of cars of this version")
    constexpr const char* kDamaged = "it is damaged or was changed";
    if (text.compare(0, sizeof(kHead) - 1, kHead)) return "it is no list of cars of this version";
    const size_t end = text.rfind("\nend ");
    unsigned n = 0;
    unsigned long long sum = 0;
    if (end == std::string::npos || sscanf_s(text.c_str() + end + 1, "end %X %llX", &n, &sum) != 2 || sumOf(text.substr(0, end + 1)) != sum) return kDamaged;
    for (size_t from = 0; from < end;) {
        const size_t to = text.find('\n', from);
        std::string line = text.substr(from, to - from);
        from = to + 1;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (!line.compare(0, 6, "saved ")) out.when = line.substr(6);
        if (!line.compare(0, 7, "garage ")) {
            In in{line.c_str() + 7};
            garages::Garage g;
            g.item = in.next(), g.name = in.rest();
            if (!in.ok) return kDamaged;
            out.view.garages.push_back(g);
        }
        if (line.compare(0, 4, "car ")) continue;
        In in{line.c_str() + 4};
        garages::Car c;
        Look l;
        c.key = in.next(), c.number = in.next(), c.garage = in.next(), c.space = static_cast<int>(in.next()) - 1;
        for (uint32_t& f : l.flags) f = in.next();
        l.base = in.next(), l.second = in.next(), l.seed = static_cast<uint16_t>(in.next());
        const uint32_t plate[2] = {in.next(), in.next()};
        memcpy(l.plate, plate, 8);
        const uint32_t parts = in.next();
        if (!in.ok || !c.key || !c.number || !l.base || !parts || parts > 4000) return kDamaged;
        for (uint32_t k = 0; k < parts && in.ok; k++) l.parts.push_back(in.next());
        if (!in.ok) return kDamaged;
        c.name = in.rest(), c.plate = shown(l.plate);
        out.view.cars.push_back(c), out.looks.push_back(std::move(l));
    }
    return out.view.cars.size() == n && n ? nullptr : kDamaged;
}

}  // namespace car_file
