// The file with how the player's cars look, so that one a save lost can be made again: beside the plugin, for all saves together. Text, one car a line, with a
// checksum at its end. Nothing of the game in here.
#pragma once
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "car_file.h"

namespace car_looks {

using car_file::Look;
constexpr uint32_t kMostParts = 4000;
// Never 0.
inline uint32_t sumOf(const Look& l) {
    uint32_t h = 2166136261u;
    const auto add = [&h](const void* p, size_t n) {
        for (size_t i = 0; i < n; i++) h = (h ^ static_cast<const uint8_t*>(p)[i]) * 16777619u;
    };
    add(&l.base, 4), add(&l.second, 4), add(&l.seed, 2), add(l.plate, 8);
    if (!l.parts.empty()) add(l.parts.data(), l.parts.size() * 4);
    return h ? h : 1;
}

// number: the car's own; sum: of its look; key: the number of its look in the game, by which its picture is found; seen: when, in seconds since 1970
struct Entry {
    uint32_t number = 0, sum = 0, key = 0, seen = 0;
    std::string name;
    Look look;
};
constexpr size_t kMostEntries = 2000;

// That look of that car; when there is none like it, the one of the car that was seen last. Null: the car is not known.
inline const Entry* find(const std::vector<Entry>& all, uint32_t number, uint32_t sum) {
    const Entry* best = nullptr;
    for (const Entry& e : all) {
        if (e.number != number || !number) continue;
        if (e.sum == sum) return &e;
        if (!best || e.seen > best->seen) best = &e;
    }
    return best;
}
// A car was seen looking like that. True: the file has to be written. A day's difference in when is not worth it.
inline bool note(std::vector<Entry>& all, Entry e) {
    if (!e.number || !e.look.base || e.look.parts.empty() || e.look.parts.size() > kMostParts) return false;
    e.sum = sumOf(e.look);
    for (Entry& o : all)
        if (o.number == e.number && o.sum == e.sum) {
            const bool changed = o.key != e.key || e.seen > o.seen + 86400;
            if (changed) o = std::move(e);
            return changed;
        }
    if (all.size() >= kMostEntries) all.erase(std::min_element(all.begin(), all.end(), [](const Entry& a, const Entry& b) { return a.seen < b.seen; }));
    all.push_back(std::move(e));
    return true;
}

namespace detail {
inline constexpr char kHead[] = "ViceGarage cars automatic 1";
inline uint64_t textSum(const std::string& s) {  // line ends don't count: an editor may change them
    uint64_t h = 0xCBF29CE484222325ull;
    for (const char c : s)
        if (c != '\r') h = (h ^ static_cast<uint8_t>(c)) * 0x100000001B3ull;
    return h;
}
}  // namespace detail

// A list of the cars (lost_rules.h, packed) as it was at some time, for where a save can't keep its own. since: the play it is of, from one load to the next.
struct Kept { uint32_t since = 0, when = 0; uint64_t dollars = 0; std::string list; };
constexpr size_t kMostLists = 10;
// The list as it is now. The play before keeps its own; the same list twice is of no use, the older one goes.
inline void note(std::vector<Kept>& all, Kept k) {
    all.erase(std::remove_if(all.begin(), all.end(), [&](const Kept& o) { return o.since == k.since || o.list == k.list; }), all.end());
    all.push_back(std::move(k));
    std::stable_sort(all.begin(), all.end(), [](const Kept& a, const Kept& b) { return a.when > b.when; });
    if (all.size() > kMostLists) all.resize(kMostLists);
}

inline std::string write(const std::vector<Entry>& all, const std::vector<Kept>& lists = {}) {
    std::string t = std::string(detail::kHead) + "\r\n";
    char b[240];
    for (const Entry& e : all) {
        uint32_t plate[2];
        memcpy(plate, e.look.plate, 8);
        const Look& l = e.look;
        snprintf(b, sizeof(b), "car %08X %08X %08X %X %X %X %X %X %08X %08X %X %08X %08X %X", e.number, e.sum, e.key, e.seen, l.flags[0], l.flags[1], l.flags[2], l.flags[3], l.base, l.second, l.seed, plate[0], plate[1],
                 static_cast<unsigned>(l.parts.size()));
        t += b;
        for (const uint32_t p : l.parts) snprintf(b, sizeof(b), " %X", p), t += b;
        t += ' ';
        for (const char c : e.name) t += static_cast<uint8_t>(c) < 0x20 ? ' ' : c;
        t += "\r\n";
    }
    for (const Kept& k : lists) {
        snprintf(b, sizeof(b), "list %08X %08X %llX ", k.since, k.when, static_cast<unsigned long long>(k.dollars)), t += b;
        for (const char c : k.list) snprintf(b, sizeof(b), "%02X", static_cast<uint8_t>(c)), t += b;
        t += "\r\n";
    }
    snprintf(b, sizeof(b), "end %X %016llX\r\n", static_cast<unsigned>(all.size()), static_cast<unsigned long long>(detail::textSum(t)));
    return t + b;
}
// False: it is not whole, or from another version; out is empty then.
inline bool read(const std::string& text, std::vector<Entry>& out, std::vector<Kept>* lists = nullptr) {
    out.clear();
    if (lists) lists->clear();
    if (text.compare(0, sizeof(detail::kHead) - 1, detail::kHead)) return false;
    const size_t end = text.rfind("\nend ");
    unsigned n = 0;
    unsigned long long sum = 0;
    if (end == std::string::npos || sscanf_s(text.c_str() + end + 1, "end %X %llX", &n, &sum) != 2 || detail::textSum(text.substr(0, end + 1)) != sum) return false;
    std::vector<Entry> all;
    for (size_t from = 0; from < end;) {
        const size_t to = text.find('\n', from);
        std::string line = text.substr(from, to - from);
        from = to + 1;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (lists && !line.compare(0, 5, "list ")) {
            Kept k;
            unsigned long long dollars = 0;
            int at = 0;
            if (sscanf_s(line.c_str(), "list %X %X %llX %n", &k.since, &k.when, &dollars, &at) != 3 || !at) continue;
            k.dollars = dollars;
            for (size_t i = at; i + 1 < line.size(); i += 2) k.list += static_cast<char>(strtoul(line.substr(i, 2).c_str(), nullptr, 16));
            lists->push_back(std::move(k));
        }
        if (line.compare(0, 4, "car ")) continue;
        const char* p = line.c_str() + 4;
        bool ok = true;
        const auto next = [&] {
            char* e = nullptr;
            const unsigned long v = strtoul(p, &e, 16);
            ok = ok && e != p, p = e;
            return static_cast<uint32_t>(v);
        };
        Entry e;
        e.number = next(), e.sum = next(), e.key = next(), e.seen = next();
        for (uint32_t& f : e.look.flags) f = next();
        e.look.base = next(), e.look.second = next(), e.look.seed = static_cast<uint16_t>(next());
        const uint32_t plate0 = next(), plate1 = next(), parts = next();
        memcpy(e.look.plate, &plate0, 4), memcpy(e.look.plate + 4, &plate1, 4);
        if (!ok || !e.number || !e.look.base || !parts || parts > kMostParts) return false;
        for (uint32_t k = 0; k < parts && ok; k++) e.look.parts.push_back(next());
        if (!ok || sumOf(e.look) != e.sum) return false;
        e.name = *p == ' ' ? p + 1 : p;
        all.push_back(std::move(e));
    }
    if (all.size() != n) return false;
    return out = std::move(all), true;
}

}  // namespace car_looks
