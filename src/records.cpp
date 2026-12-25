#include "records.h"

#include <windows.h>

#include <atomic>

#include "game.h"
#include "host.h"
#include "rows.h"

namespace records {
namespace {

using rows::copy;

struct Type { uint64_t head, id, next, found; int n; };
Type g_types[kKinds] = {{0xC023ull, 0xC2C570759322BA5Bull, 0x00000C0710865695ull, 0, 0},
                        {0x101ull, 0xB28E5FA5CA551F78ull, 0x00000B122CCB9152ull, 0, 0},
                        {0x1C1ull, 0x9D558BEDBAF47087ull, 0x000009CC2D08FD21ull, 0, 0},
                        {0x18004Bull, 0x9B813A27962797A4ull, 0x000009AAE9C2FAE6ull, 0, 0},
                        {0x2013ull, 0xFD5A4E5D749BD6E3ull, 0x00000F9E30C4C911ull, 0, 0},
                        {0x81ull, 0x3F824810DFF909EBull, 0x0000040901B2FD46ull, 0, 0},
                        {0x161ull, 0xEF1C886300B87CD0ull, 0x00000EC85E4F4724ull, 0, 0}};
constexpr uint32_t kBlock = 0xA9ECAD8;  // an object of the game's; at +0x50 the block they are near the start of
constexpr size_t kNear = 4 << 20;

enum Search { kIdle, kGoingOn, kOver };
std::atomic<int> g_search{kIdle};
std::atomic<bool> g_stop{false}, g_inVain{false};

void searchRange(const uint64_t* p, const uint64_t* e) {
    __try {
        for (; p + 4 <= e; p++)
            for (Type& t : g_types)
                if (p[2] == t.id && p[3] == t.next && p[1] == t.head && !p[0]) t.found = reinterpret_cast<uint64_t>(p), t.n++;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}
void forget() {
    for (Type& t : g_types) t.found = 0, t.n = 0;
}
bool all() {
    for (const Type& t : g_types)
        if (!t.n) return false;
    return true;
}
// Every page this reads comes into the PC's memory, and the game has set aside far more than it uses (30 GB, 17 of them unused): so the
// small blocks first, where the records are, and no further than needed. how: 0 only small ones, 1 only large ones, 2 any.
uint64_t searchFrom(uint8_t* a, uint8_t* end, int how) {
    constexpr size_t kSmall = 16 << 20;
    uint64_t bytes = 0;
    MEMORY_BASIC_INFORMATION m;
    while (!g_stop && !all() && a < end && VirtualQuery(a, &m, sizeof(m)) == sizeof(m)) {
        uint8_t* next = static_cast<uint8_t*>(m.BaseAddress) + m.RegionSize;
        if (m.State == MEM_COMMIT && m.Type != MEM_IMAGE && m.Protect == PAGE_READWRITE && (how == 2 || (m.RegionSize <= kSmall) == (how == 0))) {
            uint8_t* to = next < end ? next : end;
            searchRange(reinterpret_cast<uint64_t*>(a), reinterpret_cast<uint64_t*>(to));
            bytes += to - a;
        }
        if (next <= a) break;
        a = next;
    }
    return bytes;
}
DWORD WINAPI search(void* module) {  // a thread of its own: where they are expected it takes a moment, everywhere it takes seconds
    const ULONGLONG from = GetTickCount64();
    uint8_t *block = nullptr, *const end = reinterpret_cast<uint8_t*>(0x7FFFFFFF0000);
    uint64_t bytes = 0;
    if (copy(&block, host::gameBase() + kBlock + 0x50, sizeof(block)) && block && !(reinterpret_cast<uint64_t>(block) & 7)) bytes = searchFrom(block, block + kNear, 2);
    if (!all()) {
        forget();
        bytes += searchFrom(nullptr, end, 0);
        bytes += searchFrom(nullptr, end, 1);
    }
    game::logf("type records found %d, %d, %d, %d, %d, %d and %d times: %llu MB read in %llu ms", g_types[0].n, g_types[1].n, g_types[2].n, g_types[3].n, g_types[4].n, g_types[5].n, g_types[6].n, bytes >> 20,
               GetTickCount64() - from);
    for (const Type& t : g_types) if (t.n != 1) g_inVain = true;
    g_search = kOver;
    FreeLibraryAndExitThread(static_cast<HMODULE>(module), 0);
}
// After another save is loaded they can be elsewhere.
bool stillThere(const Type& t) {
    static uint64_t r[4];  // not on the stack: a later search would find the copy there
    return t.n == 1 && copy(r, reinterpret_cast<const uint8_t*>(t.found), sizeof(r)) && !r[0] && r[1] == t.head && r[2] == t.id && r[3] == t.next;
}

}  // namespace

void saveLoaded() { g_inVain = false; }
Can ask(int needed) {
    if (g_search == kGoingOn) return Can::soon;
    const bool searched = g_search.exchange(kIdle) == kOver;
    bool there = true;
    for (int i = 0; i < needed; i++) there = there && stillThere(g_types[i]);
    if (there) return Can::yes;
    if (searched || g_inVain) return Can::no;
    forget();
    HMODULE h = nullptr;  // the thread holds the module until it ends
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS, reinterpret_cast<LPCWSTR>(&search), &h)) return Can::no;
    g_search = kGoingOn;
    if (const HANDLE t = CreateThread(nullptr, 0, search, h, 0, nullptr)) return CloseHandle(t), Can::soon;
    FreeLibrary(h);
    g_search = kIdle;
    return Can::no;
}
uint64_t at(Kind k) { return g_types[k].found; }
uint64_t head(Kind k) { return g_types[k].head; }
void stop() { g_stop = true; }

}  // namespace records
