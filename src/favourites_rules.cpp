#include "favourites_rules.h"

#include <algorithm>
#include <cstdio>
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

std::string fileText(const std::vector<uint32_t>& favs, const std::vector<uint32_t>& ahead) {
    std::string s = "; ViceGarage: your favorite cars. Used when they can't be kept in the save.\r\n";
    char line[16];
    for (const uint32_t k : favs) snprintf(line, sizeof(line), "%08X\r\n", k), s += line;
    for (const uint32_t k : ahead) snprintf(line, sizeof(line), "*%08X\r\n", k), s += line;
    return s;
}

std::vector<uint32_t> fileRead(const std::string& text, char before) {
    std::vector<uint32_t> r;
    for (size_t from = 0; from < text.size() && r.size() < 10 * kRoom;) {
        const size_t to = std::min(text.find('\n', from), text.size());
        if (before && from < to && text[from] == before) from++;
        else if (before) {
            from = to + 1;
            continue;
        }
        uint32_t k = 0;
        size_t i = from;
        for (; i < to && i < from + 8; i++) {
            const char c = text[i];
            const int d = c >= '0' && c <= '9' ? c - '0' : c >= 'A' && c <= 'F' ? c - 'A' + 10 : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
            if (d < 0) break;
            k = k << 4 | static_cast<uint32_t>(d);
        }
        if (i == from + 8 && (i == to || text[i] == '\r') && k && !has(r, k)) r.push_back(k);
        from = to + 1;
    }
    return r;
}

void follow(std::vector<uint32_t>& list, const std::vector<uint32_t>& changed, const std::vector<uint32_t>& now) {
    for (const uint32_t k : changed) {
        const auto at = std::find(list.begin(), list.end(), k);
        if (has(now, k)) {
            if (at == list.end()) list.push_back(k);
        } else if (at != list.end()) list.erase(at);
    }
}

}  // namespace favourites_rules
