#include "settings.h"

#include <windows.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "lots.h"

namespace lots {

Settings defaults() {
    Settings s{kHighestFirst, {}, 0, 0, 0};
    for (int i = 0; i < kLots; i++) s.dollars[i] = kAll[i].dollars;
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
        } else if (char free[32]; sscanf_s(line.c_str(), " get for free = %31[^\r\n]", free, static_cast<unsigned>(sizeof(free))) == 1) {
            uint32_t give = 0;  // "all", "none", or homes: 2, 5
            bool sense = true;
            if (!strncmp(free, "all", 3)) give = (1u << kLots) - 1;
            else if (strncmp(free, "none", 4))
                for (const char* c = free; *c; c++)
                    if (*c >= '2' && *c < '2' + kLots) give |= 1u << (*c - '2');
                    else if (*c != ' ' && *c != ',') sense = false;
            if (sense) s.give = give;
        } else if (char way[8]; sscanf_s(line.c_str(), " cars = nose %7s", way, static_cast<unsigned>(sizeof(way))) == 1) {
            if (!strcmp(way, "in") || !strcmp(way, "out")) s.noseIn = way[0] == 'i';
        } else if (char goes[16]; sscanf_s(line.c_str(), " cars go to = %15[^\r\n]", goes, static_cast<unsigned>(sizeof(goes))) == 1) {
            if (!strcmp(goes, "nearest garage") || !strcmp(goes, "lots first")) s.nearest = goes[0] == 'n';
        }
    }
    return s;
}

bool isFree(const Settings& s, int lot) { return lot >= 0 && lot < kLots && ((s.give >> lot & 1) || !s.dollars[lot]); }

std::string write(const Settings& s) {
    char b[900];
    int n = snprintf(b, sizeof(b), "; ViceGarage. The lots by the home they come with, 2 to 5. Change this file with the game closed.\r\npriority = %d, %d, %d, %d\r\n", s.order.lot[0] + 2,
                     s.order.lot[1] + 2, s.order.lot[2] + 2, s.order.lot[3] + 2);
    n += snprintf(b + n, sizeof(b) - n, "; What each lot costs in the realty app, up to %u. 0: yours for free.\r\n", kMostDollars);
    for (int i = 0; i < kLots; i++) n += snprintf(b + n, sizeof(b) - n, "price home %d = %u\r\n", i + 2, s.dollars[i]);
    n += snprintf(b + n, sizeof(b) - n, "; Lots that are yours without buying, in every save you play: none, all, or homes as in 2, 5.\r\nget for free = ");
    if (!s.give) n += snprintf(b + n, sizeof(b) - n, "none");
    else if (s.give == (1u << kLots) - 1) n += snprintf(b + n, sizeof(b) - n, "all");
    else
        for (int i = 0, any = 0; i < kLots; i++)
            if (s.give >> i & 1) n += snprintf(b + n, sizeof(b) - n, "%s%d", any++ ? ", " : "", i + 2);
    n += snprintf(b + n, sizeof(b) - n, "\r\n");
    n += snprintf(b + n, sizeof(b) - n, "cars = nose %s\r\n", s.noseIn ? "in" : "out");
    snprintf(b + n, sizeof(b) - n, "cars go to = %s\r\n", s.nearest ? "nearest garage" : "lots first");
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
    if (_wfopen_s(&f, g_file.c_str(), L"rb") || !f) {
        g_changed = GetFileAttributesW(g_file.c_str()) == INVALID_FILE_ATTRIBUTES;  // none yet: written with the defaults, so there is something to change
        return;
    }
    char b[4096];
    const size_t n = fread(b, 1, sizeof(b), f);
    fclose(f);
    const std::string text(b, n);
    const lots::Settings s = lots::read(text);
    AcquireSRWLockExclusive(&g_lock);
    g_now = s;
    g_changed = text.find("get for free") == std::string::npos;  // a file from before that line: it gets it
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
