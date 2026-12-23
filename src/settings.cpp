#include "settings.h"

#include <windows.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "lots.h"

namespace lots {

Settings defaults() {
    Settings s{kHighestFirst, {}, 0, 0, {}};
    for (int i = 0; i < kLots; i++) s.dollars[i] = kAll[i].dollars;
    for (int g = 0; g < kLots; g++)
        for (int k = 0; k < kArrangeMost; k++) s.space[g][k] = static_cast<uint8_t>(k);
    return s;
}

int arranged(int lot) { return lot < 0 || lot >= kLots || lot == kTower ? 0 : kAll[lot].count < kArrangeMost ? kAll[lot].count : kArrangeMost; }
int bayOf(const Settings& s, int lot, int slot) { return slot >= 0 && slot < arranged(lot) ? s.space[lot][slot] : slot; }
int slotAt(const Settings& s, int lot, int bay) {
    for (int k = 0; k < arranged(lot); k++)
        if (s.space[lot][k] == bay) return k;
    return bay;
}
Settings swapBays(Settings s, int lot, int a, int b) {
    const int n = arranged(lot);
    if (a < 0 || b < 0 || a >= n || b >= n || a == b) return s;
    const int sa = slotAt(s, lot, a), sb = slotAt(s, lot, b);
    s.space[lot][sa] = static_cast<uint8_t>(b), s.space[lot][sb] = static_cast<uint8_t>(a);
    return s;
}

// The file speaks of homes, 2 to 5, as the player knows them.
Settings read(const std::string& text) {
    Settings s = defaults();
    for (size_t from = 0; from < text.size();) {
        size_t to = text.find('\n', from);
        if (to == std::string::npos) to = text.size();
        const std::string line = text.substr(from, to - from);
        from = to + 1;
        int h[kLots], home;
        long long dollars;
        if (sscanf_s(line.c_str(), " priority = %d , %d , %d , %d", &h[0], &h[1], &h[2], &h[3]) == 4) {
            Order o{};
            int seen = 0;
            for (int i = 0; i < kLots; i++) {
                if (h[i] < 2 || h[i] >= 2 + kLots) break;
                o.lot[i] = h[i] - 2, seen |= 1 << o.lot[i];
            }
            if (seen == (1 << kLots) - 1) s.order = o;
        } else if (sscanf_s(line.c_str(), " price home %d = %lld", &home, &dollars) == 2 && home >= 2 && home < 2 + kLots && dollars >= 0 && dollars <= kMostDollars) {
            s.dollars[home - 2] = static_cast<uint32_t>(dollars);
        } else if (char way[8]; sscanf_s(line.c_str(), " cars = nose %7s", way, static_cast<unsigned>(sizeof(way))) == 1) {
            if (!strcmp(way, "in") || !strcmp(way, "out")) s.noseIn = way[0] == 'i';
        } else if (char goes[16]; sscanf_s(line.c_str(), " cars go to = %15[^\r\n]", goes, static_cast<unsigned>(sizeof(goes))) == 1) {
            if (!strcmp(goes, "nearest garage") || !strcmp(goes, "lots first")) s.nearest = goes[0] == 'n';
        } else if (int at = 0; sscanf_s(line.c_str(), " spaces home %d =%n", &home, &at) == 1 && at > 0 && home >= 2 && home < 2 + kLots) {
            // "spaces home 2 = 3, 1, 2, ...": the space of each car slot, 1 on. Only a whole shuffle of all its spaces counts.
            const int g = home - 2, n = arranged(g);
            uint8_t space[kArrangeMost];
            uint64_t seen = 0;
            int k = 0;
            for (const char* p = line.c_str() + at; k < n;) {
                char* end = nullptr;
                const long v = strtol(p, &end, 10);
                if (end == p || v < 1 || v > n || (seen >> (v - 1) & 1)) break;
                seen |= 1ull << (v - 1), space[k++] = static_cast<uint8_t>(v - 1);
                p = end;
                while (*p == ' ' || *p == ',') p++;
            }
            if (n && k == n) memcpy(s.space[g], space, size_t(n));
        }
    }
    return s;
}

std::string write(const Settings& s) {
    char b[2400];
    int n = snprintf(b, sizeof(b), "; ViceGarage. The lots by the home they come with, 2 to 5.\r\npriority = %d, %d, %d, %d\r\n", s.order.lot[0] + 2, s.order.lot[1] + 2,
                     s.order.lot[2] + 2, s.order.lot[3] + 2);
    for (int i = 0; i < kLots; i++) n += snprintf(b + n, sizeof(b) - n, "price home %d = %u\r\n", i + 2, s.dollars[i]);
    n += snprintf(b + n, sizeof(b) - n, "cars = nose %s\r\n", s.noseIn ? "in" : "out");
    n += snprintf(b + n, sizeof(b) - n, "cars go to = %s\r\n", s.nearest ? "nearest garage" : "lots first");
    for (int g = 0; g < kLots; g++) {
        const int count = arranged(g);
        bool moved = false;
        for (int k = 0; k < count; k++) moved |= s.space[g][k] != k;
        if (!moved) continue;
        n += snprintf(b + n, sizeof(b) - n, "spaces home %d =", g + 2);
        for (int k = 0; k < count && n < int(sizeof(b)) - 8; k++) n += snprintf(b + n, sizeof(b) - n, "%s %d", k ? "," : "", s.space[g][k] + 1);
        n += snprintf(b + n, sizeof(b) - n, "\r\n");
    }
    return b;
}

}  // namespace lots

namespace settings {
namespace {
SRWLOCK g_lock = SRWLOCK_INIT;
lots::Settings g_now = lots::defaults();
bool g_changed = false;
std::wstring g_file, g_folder;
}  // namespace

void load(void* module) {
    wchar_t p[MAX_PATH] = {};
    GetModuleFileNameW(static_cast<HMODULE>(module), p, MAX_PATH);
    std::wstring folder(p);
    folder.resize(folder.find_last_of(L'\\'));
    const std::wstring hot = L"\\.vise-hot";  // VISE runs a copy of the plugin out of a folder below its plugins folder
    if (folder.size() > hot.size() && !_wcsicmp(folder.c_str() + folder.size() - hot.size(), hot.c_str())) folder.resize(folder.size() - hot.size());
    g_folder = folder;
    g_file = folder + L"\\ViceGarage.ini";
    FILE* f = nullptr;
    if (_wfopen_s(&f, g_file.c_str(), L"rb") || !f) return;
    char b[4096];
    const size_t n = fread(b, 1, sizeof(b), f);
    fclose(f);
    const lots::Settings s = lots::read(std::string(b, n));
    AcquireSRWLockExclusive(&g_lock);
    g_now = s;
    ReleaseSRWLockExclusive(&g_lock);
}

const std::wstring& folder() { return g_folder; }

lots::Settings now() {
    AcquireSRWLockShared(&g_lock);
    const lots::Settings s = g_now;
    ReleaseSRWLockShared(&g_lock);
    return s;
}

void set(const lots::Settings& s) {
    AcquireSRWLockExclusive(&g_lock);
    if (memcmp(&s, &g_now, sizeof(s))) g_now = s, g_changed = true;
    ReleaseSRWLockExclusive(&g_lock);
}

void save() {
    AcquireSRWLockExclusive(&g_lock);
    const bool changed = g_changed;
    const lots::Settings s = g_now;
    g_changed = false;
    ReleaseSRWLockExclusive(&g_lock);
    if (!changed || g_file.empty()) return;
    const std::wstring fresh = g_file + L".new";  // whole or not at all
    FILE* f = nullptr;
    if (_wfopen_s(&f, fresh.c_str(), L"wb") || !f) return;
    const std::string text = lots::write(s);
    const bool whole = fwrite(text.data(), 1, text.size(), f) == text.size();
    if (fclose(f) == 0 && whole) MoveFileExW(fresh.c_str(), g_file.c_str(), MOVEFILE_REPLACE_EXISTING);
}
}  // namespace settings
