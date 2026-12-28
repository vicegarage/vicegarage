// The reserved spaces as they lie in a save, and when a reservation ends because its car was sold. Nothing of the game in here.
#pragma once
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <map>
#include <string>
#include <vector>

#include "garage_rules.h"

namespace reserved_list {

using garages::Reserved;
using garages::Spot;
constexpr size_t kMost = 300;

inline void end(std::vector<Reserved>& all, uint32_t number) {
    all.erase(std::remove_if(all.begin(), all.end(), [&](const Reserved& r) { return r.number == number; }), all.end());
}
// One car has one space, and one space one car.
inline void set(std::vector<Reserved>& all, uint32_t number, Spot at) {
    all.erase(std::remove_if(all.begin(), all.end(), [&](const Reserved& r) { return r.number == number || r.at == at; }), all.end());
    if (number && at && all.size() < kMost) all.push_back({number, at});
}

// What the file has for the cars of this save, for a save that never had a list of its own: it was played where saves can't keep one. How many were taken over.
template <class There> int takeOver(std::vector<Reserved>& all, const std::vector<Reserved>& file, There&& there) {
    int n = 0;
    for (const Reserved& r : file) {
        const bool has = std::any_of(all.begin(), all.end(), [&](const Reserved& o) { return o.number == r.number || o.at == r.at; });
        if (!has && r.number && r.at && all.size() < kMost && there(r.number)) all.push_back(r), n++;
    }
    return n;
}

// A version, a checksum, then 9 bytes for each: the car's number, the garage, the space.
inline std::string pack(const std::vector<Reserved>& all) {
    std::string s;
    for (const Reserved& r : all) {
        const uint8_t space = static_cast<uint8_t>(r.at.space);
        s.append(reinterpret_cast<const char*>(&r.number), 4), s.append(reinterpret_cast<const char*>(&r.at.garage), 4), s.append(reinterpret_cast<const char*>(&space), 1);
    }
    uint32_t sum = 2166136261u;
    for (const char c : s) sum = (sum ^ static_cast<uint8_t>(c)) * 16777619u;
    return std::string("\1", 1) + std::string(reinterpret_cast<const char*>(&sum), 4) + s;
}
// False: it is not whole. Nothing at all is no reservations.
inline bool unpack(const char* from, size_t size, std::vector<Reserved>& out) {
    out.clear();
    if (!size) return true;
    if (size < 5 || from[0] != 1 || (size - 5) % 9) return false;
    std::vector<Reserved> all;
    for (size_t i = 5; i < size; i += 9) {
        Reserved r;
        memcpy(&r.number, from + i, 4), memcpy(&r.at.garage, from + i + 4, 4), r.at.space = static_cast<uint8_t>(from[i + 8]);
        set(all, r.number, r.at);
    }
    if (pack(all) != std::string(from, size)) return false;
    return out = std::move(all), true;
}

// A car that was there in this play and then is nowhere for a while was sold. One that was not seen since the save was loaded may be lost with an older save, and can
// come back: its space waits.
class Sold {
public:
    static constexpr uint64_t kWhile = 3000;
    void saveLoaded() { cars_.clear(); }
    bool look(uint64_t now, uint32_t number, bool there) {
        if (there) return cars_[number] = 0, false;
        const auto it = cars_.find(number);
        if (it == cars_.end()) return false;
        if (!it->second) it->second = now ? now : 1;
        if (now - it->second < kWhile) return false;
        return cars_.erase(it), true;
    }
private:
    std::map<uint32_t, uint64_t> cars_;  // seen in this play: since when it is gone, 0: it is there
};

}  // namespace reserved_list
