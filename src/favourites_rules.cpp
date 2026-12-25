#include "favourites_rules.h"

#include <algorithm>
#include <cstring>

namespace favourites_rules {

namespace {
constexpr char kMark[4] = {'V', 'G', 'F', '1'};
}

bool has(const std::vector<uint32_t>& favs, uint32_t key) { return key && std::find(favs.begin(), favs.end(), key) != favs.end(); }

std::vector<uint32_t> order(const std::vector<uint32_t>& keys, const std::vector<uint32_t>& favs) {
    std::vector<uint32_t> r;
    std::vector<bool> taken(keys.size(), false);
    r.reserve(keys.size());
    for (const uint32_t f : favs)
        for (uint32_t i = 0; f && i < keys.size(); i++)
            if (keys[i] == f && !taken[i]) {
                taken[i] = true, r.push_back(i);
                break;
            }
    for (uint32_t i = 0; i < keys.size(); i++)
        if (!taken[i]) r.push_back(i);
    return r;
}

std::vector<uint32_t> present(const std::vector<uint32_t>& favs, const std::vector<uint32_t>& allKeys) {
    std::vector<uint32_t> r;
    for (const uint32_t f : favs)
        if (has(allKeys, f) && !has(r, f)) r.push_back(f);
    return r;
}

bool toggle(std::vector<uint32_t>& favs, uint32_t key) {
    const auto at = std::find(favs.begin(), favs.end(), key);
    if (at != favs.end()) return favs.erase(at), false;
    if (!key || favs.size() >= kRoom) return false;
    favs.push_back(key);
    return true;
}

std::string pack(const std::vector<uint32_t>& favs) {
    std::string s(kMark, sizeof(kMark));
    for (const uint32_t k : favs)
        for (int b = 0; b < 4; b++) s.push_back(static_cast<char>(k >> (8 * b) & 0xFF));
    return s;
}

std::vector<uint32_t> unpack(const char* data, size_t size) {
    std::vector<uint32_t> r;
    if (!data || size < sizeof(kMark) || memcmp(data, kMark, sizeof(kMark)) || (size - sizeof(kMark)) % 4 || (size - sizeof(kMark)) / 4 > kRoom) return r;
    for (size_t i = sizeof(kMark); i < size; i += 4) {
        uint32_t k = 0;
        for (int b = 0; b < 4; b++) k |= static_cast<uint32_t>(static_cast<uint8_t>(data[i + b])) << (8 * b);
        if (k && !has(r, k)) r.push_back(k);
    }
    return r;
}

}  // namespace favourites_rules
