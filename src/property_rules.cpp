#include "property_rules.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <cwctype>

namespace rules {

static uint32_t key(const uint8_t* p) {
    uint32_t k;
    memcpy(&k, p, 4);
    return k;
}

Place find(const uint8_t* rows, int n, uint32_t stride, uint32_t src, uint32_t dst) {
    Place p;
    p.at = n;
    uint32_t before = 0;
    for (int i = 0; i < n; i++) {
        const uint32_t k = key(rows + size_t(i) * stride);
        if (i && k <= before) p.sorted = false;
        before = k;
        if (k == dst) p.present = true;
        if (k == src) p.src = i;
        if (k > dst && p.at == n) p.at = i;
    }
    return p;
}

void insert(uint8_t* rows, int n, uint32_t stride, int at, const uint8_t* row) {
    uint8_t* p = rows + size_t(at) * stride;
    memmove(p + stride, p, size_t(n - at) * stride);
    memcpy(p, row, stride);
}

int swapKeys(uint8_t* p, size_t bytes, const Swap* s, int count) {
    int n = 0;
    for (size_t o = 0; o + 4 <= bytes; o += 4)
        for (int i = 0; i < count; i++)
            if (key(p + o) == s[i].from) {
                memcpy(p + o, &s[i].to, 4);
                n++;
                break;
            }
    return n;
}

uint32_t spotName(int i) {
    char name[32];
    snprintf(name, sizeof(name), "slotid_vehicle_%d", i);
    uint32_t h = 0;  // Jenkins one-at-a-time
    for (const char* c = name; *c; c++) {
        h += static_cast<uint8_t>(*c);
        h += h << 10;
        h ^= h >> 6;
    }
    h += h << 3;
    h ^= h >> 11;
    return h + (h << 15);
}

bool fitsCars(const uint32_t* list, int n) {
    int have = 0;
    for (int s = 0; s < kGameSlots; s++) have += std::binary_search(list, list + n, spotName(s));
    return have == kGameSlots;
}

int addSlots(const uint32_t* list, int n, uint32_t* out) {
    uint32_t ours[kSpots];
    int m = 0;
    for (int s = 0; s < kSpots; s++)
        if (!std::binary_search(list, list + n, spotName(s))) ours[m++] = spotName(s);
    if (!m) return 0;
    std::sort(ours, ours + m);
    std::merge(list, list + n, ours, ours + m, out);
    return n + m;
}

bool holds(const uint32_t* list, uint32_t n, uint32_t first, uint32_t count) {
    for (uint32_t i = 0; list && i < n; i++)
        if (list[i] - first < count) return true;
    return false;
}
uint32_t* sizeOf(SizeNode* const* lists, uint32_t n, uint32_t name) {
    if (!lists || !n) return nullptr;
    for (SizeNode* s = lists[name % n]; s; s = s->next)
        if (s->name == name) return &s->size;
    return nullptr;
}

uint64_t checksum(const uint8_t* p, size_t n) {
    uint64_t h = 0xCBF29CE484222325ull;
    for (size_t i = 0; i < n; ++i) h = (h ^ p[i]) * 0x100000001B3ull;
    return h;
}

bool Settled::ask(uint64_t nowMs, uint64_t rows, int count, int known) {
    if (count == known) return true;
    if (rows != rows_ || count != count_) rows_ = rows, count_ = count, next_ = nowMs + kCalm;
    return count > known && nowMs >= next_;
}

int missingSlots(const uint32_t* names, int n, int* out) {
    bool there[kSpots] = {};
    for (int k = 0; k < n; k++) {
        int i = 0;
        while (i < kSpots && spotName(i) != names[k]) i++;
        if (i < kSpots) there[i] = true;  // else another mod's
    }
    int m = 0;
    for (int i = 0; i < kSpots; i++)
        if (!there[i]) out[m++] = i;
    return m;
}

static bool parqIn(const std::filesystem::path& folder) {
    std::error_code e;
    for (std::filesystem::directory_iterator it(folder, e), end; !e && it != end; it.increment(e)) {
        std::wstring n = it->path().filename().wstring();
        for (wchar_t& ch : n) ch = static_cast<wchar_t>(std::towlower(ch));
        if (n.rfind(L"vise-parq-garage", 0) == 0 && n.size() > 4 && n.compare(n.size() - 4, 4, L".asi") == 0 && it->is_regular_file(e)) return true;
    }
    return false;
}
bool parqInstalled(const std::filesystem::path& plugins, const std::filesystem::path& packages) {
    if (parqIn(plugins)) return true;
    std::error_code e;
    for (std::filesystem::directory_iterator it(packages, e), end; !e && it != end; it.increment(e))
        if (it->path().filename().wstring().rfind(L".", 0) != 0 && it->is_directory(e) && parqIn(it->path() / L"plugins")) return true;
    return false;
}

uint32_t appListRoom(const uint8_t (&code)[kAppListCode]) {
    const auto at = [&](size_t o) { return static_cast<uint32_t>(code[o] | code[o + 1] << 8 | code[o + 2] << 16) | static_cast<uint32_t>(code[o + 3]) << 24; };
    if (code[0] != 0xB8 || code[0x17] != 0x41 || code[0x18] != 0xBA || code[0x21] != 0xB8) return 0;
    const uint32_t first = at(1), room = at(0x19), second = at(0x22);
    return room > 32 && room <= 0x10000 && first >= room * 8 && second >= room * 8 ? room : 0;
}

}  // namespace rules
