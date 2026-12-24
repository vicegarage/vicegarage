#include "favourites.h"

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <string>
#include <vector>

#include <vise/game_ui.hpp>

#include "favourites_rules.h"
#include "game.h"
#include "host.h"
#include "property.h"
#include "property_rules.h"
#include "realty.h"
#include "rows.h"

// How it works. The app's script keeps three lists of cars side by side in its memory: the cars that are out, the stored ones, the impounded ones.
// A list: +8 its array, +0x10 how many; the array: +8 its room, +0x10 the size of an element, the elements from +0x28; a car is 0x40 bytes with its
// key at +0x34. From them the script builds the page's rows, one section after the other. When it adds the page's first row the stored cars are put
// in our order, so everything after it (rows, what a press orders, other mods' pictures) follows by itself.
// A row of the page: +8 its number, +0x10 the name, +0x18 the icon and its colour, +0x20 a small sign over the icon (the character's, "impounded")
// and its colour. A favourite gets the game's star there.
// A car's lines are a list of their own with room for four, of which the game uses three: Request, Set Destination, Rename. A line is a box of
// 0x18 bytes (+8 the row) and a row of 0x20 bytes (+0xC the text). Ours is a copy of Rename's with a text of its own (names.cpp has the words).
// A press on it reaches the app's script as "has the focus" (realty.cpp's hook of the phone's messages), so the script does nothing; the lines are
// announced as changed, and ours shows its other words. The page behind them stays as the script built it: its lists are gone by then, so the new
// order is seen when the app is opened the next time.
namespace favourites {
namespace {

using namespace rows;
namespace fr = favourites_rules;

constexpr uint32_t kRowAdded = 0x5915100, kRowLen = 9;
constexpr uint64_t kRowSum = 0x1C9725A5486C6443ull;
constexpr uint32_t kKinds[] = {0x682549AA, 0xAC87DCA2, 0xE3C9FC15, 0x64B67C65, 0x525CC367};  // the icons of a car, motorcycle, van, bicycle, boat
constexpr uint32_t kStar = 0xF325A796;                                                        // BLIP_EMOJI_STAR
constexpr uint32_t kRename = 0xE9053BC4, kFree = 0xBAAE316F;  // the texts of two of a car's lines
constexpr uint32_t kSelected = 0xB841988C, kFocus = 0x984750E7;  // messages of the phone's screen: what happened, then which row, then in which list
constexpr uint32_t kPageRows = 0x2550B557, kLines = 0xAF0B18D6;  // the page's rows of cars, whatever their section; a car's lines
constexpr uint64_t kScriptSize = 0x10000000;  // script memory lies elsewhere under each runner: what is near the page being filled counts
constexpr uint32_t kBack = 0x20000, kAhead = 0x1000;  // where the lists are looked for, around the page

void (*o_row)(uint64_t field, int index);
uint8_t* g_base;
std::atomic<bool> g_in{false};

SRWLOCK g_lock = SRWLOCK_INIT;
std::vector<uint32_t> g_favs;  // in the order they were marked
bool g_changed = false;        // not in the save yet

// The page as it was last filled: the game's scripts run one after the other, so these need no lock.
uint64_t g_page = 0;
std::vector<uint32_t> g_out, g_stored, g_impounded;  // the keys, the stored ones as arranged
std::vector<uint32_t> g_empty;                       // the rows that say "Empty"
bool g_found = false;
uint32_t g_focus = 0, g_focusAt = 0;  // the row of the page that had the focus last: its number, and its place in its section
uint32_t g_car = 0;        // the stored car whose row was pressed last, 0: another kind of car. Its lines get ours
uint32_t g_lineOf = 0;     // the car whose lines have ours now
uint32_t g_ours = 0;       // which of the lines is ours
bool g_moved = false;      // ours took the place of "Free 0/3": the screen's second and third line are the app's third and fourth
// Our line: the box (3 words), then the row (4).
// Never freed: the game's list may still point to it when the mod goes.
uint64_t* g_line = nullptr;
uint64_t g_linesField = 0; // where the lines were added
#ifdef VG_TEST_FAVS  // a build for the test environment only: says what it sees
#define SEEN(...) game::logf("FAV " __VA_ARGS__)
#else
#define SEEN(...) (void)0
#endif

template <class T> T rd(uint64_t at) {
    T v{};
    if (at < 0x10000 || !copy(&v, reinterpret_cast<const void*>(at), sizeof(v))) return T{};
    return v;
}
bool inScript(uint64_t p) { return p >= 0x10000 && !(p & 7) && (p > g_page ? p - g_page : g_page - p) < kScriptSize; }

std::vector<uint32_t> favs() {
    AcquireSRWLockShared(&g_lock);
    std::vector<uint32_t> f = g_favs;
    ReleaseSRWLockShared(&g_lock);
    return f;
}

// The keys of a list of cars; false when it is no such list. Every car in the app is a registered one.
bool keysOf(uint64_t list, const std::vector<uint32_t>& registered, std::vector<uint32_t>& keys) {
    const uint64_t array = rd<uint64_t>(list + 8);
    const uint32_t n = rd<uint32_t>(list + 0x10);
    keys.clear();
    if (!n) return true;
    if (!inScript(array) || !fr::carList(n, rd<uint32_t>(array + 8), rd<uint32_t>(array + 0x10))) return false;
    for (uint32_t i = 0; i < n; i++) {
        const uint32_t key = rd<uint32_t>(array + 0x28 + 0x40ull * i + 0x34);
        if (!fr::has(registered, key)) { SEEN("list %llX: car %u of %u has key %08X, not a registered one", list, i, n, key); return false; }
        keys.push_back(key);
    }
    return true;
}

// The three lists, nearest to the page first. Memory that can't be read counts as empty, and is read without a fault: a fault is slow.
bool find(uint64_t field, uint64_t (&lists)[3]) {
    static std::vector<uint64_t> mem;
    static std::vector<uint32_t> registered;
    const uint64_t end = (field & ~uint64_t{0xFFF}) + kAhead, start = end - kBack - kAhead;
    if (field < 0x10000 + uint64_t{kBack}) return false;
    registered.resize(fr::kRoom + 8);
    registered.resize(static_cast<size_t>(property::carKeys(registered.data(), static_cast<int>(registered.size()))));
    SEEN("%zu registered cars: %08X %08X %08X", registered.size(), registered.size() > 0 ? registered[0] : 0, registered.size() > 1 ? registered[1] : 0, registered.size() > 2 ? registered[2] : 0);
    if (registered.empty()) return false;
    mem.assign((kBack + kAhead) / 8, 0);
    for (uint64_t p = start; p < end; p += 0x1000) {
        SIZE_T got = 0;
        uint8_t* const to = reinterpret_cast<uint8_t*>(mem.data()) + (p - start);
        if (!ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<const void*>(p), to, 0x1000, &got) || got != 0x1000) memset(to, 0, 0x1000);
    }
    for (size_t i = mem.size() - 2; i-- > 0;) {
        const uint64_t a = mem[i], b = mem[i + 1], c = mem[i + 2];
        if (!inScript(a) || !inScript(b) || !inScript(c) || a == b || b == c || a == c) continue;
        const uint64_t kind = rd<uint64_t>(a);
        if (!kind || rd<uint64_t>(b) != kind || rd<uint64_t>(c) != kind) continue;
        if (!keysOf(a, registered, g_out) || !keysOf(b, registered, g_stored) || !keysOf(c, registered, g_impounded)) continue;
        if (g_out.size() + g_stored.size() + g_impounded.size() == 0) continue;
        lists[0] = a, lists[1] = b, lists[2] = c;
        return true;
    }
    return false;
}

// The stored cars in our order: whole elements change places, and only when the order is another.
void arrange(uint64_t list, const std::vector<uint32_t>& favourites) {
    const std::vector<uint32_t> to = fr::order(g_stored, favourites);
    bool same = true;
    for (uint32_t i = 0; i < to.size(); i++) same = same && to[i] == i;
    if (same) return;
    static std::vector<uint8_t> was, now;
    const uint64_t first = rd<uint64_t>(list + 8) + 0x28;
    const size_t bytes = to.size() * 0x40;
    was.resize(bytes), now.resize(bytes);
    if (!copy(was.data(), reinterpret_cast<const void*>(first), bytes)) return;
    std::vector<uint32_t> keys(to.size());
    for (size_t i = 0; i < to.size(); i++) memcpy(&now[i * 0x40], &was[to[i] * size_t{0x40}], 0x40), keys[i] = g_stored[to[i]];
    if (copy(reinterpret_cast<void*>(first), now.data(), bytes)) g_stored = keys;
}

void star(uint64_t row, bool on) {
    const uint32_t sign = rd<uint32_t>(row + 0x20), to = on ? kStar : 0;
    if (sign != to && (!sign || sign == kStar)) copy(reinterpret_cast<void*>(row + 0x20), &to, 4);  // never over a sign of the game's
}

// A favourite that is in none of the lists any more was sold or lost: it goes. One that is out or impounded stays.
void forget() {
    std::vector<uint32_t> all = g_out;
    all.insert(all.end(), g_stored.begin(), g_stored.end()), all.insert(all.end(), g_impounded.begin(), g_impounded.end());
    AcquireSRWLockExclusive(&g_lock);
    std::vector<uint32_t> left = fr::present(g_favs, all);
    if (left != g_favs) g_favs.swap(left), g_changed = true;
    ReleaseSRWLockExclusive(&g_lock);
}

bool isEmpty(uint64_t row) { return !rd<uint64_t>(row + 0x10) && !rd<uint32_t>(row + 0x18) && rd<uint32_t>(row + 0x30) == 1; }
bool isKind(uint32_t icon) { return std::find(std::begin(kKinds), std::end(kKinds), icon) != std::end(kKinds); }
// The stored car a row of the page stands for, 0 when it is none. The rows are numbered through the sections: out, impounded, stored.
uint32_t storedAt(uint32_t number) {
    if (!g_found) return 0;
    const size_t car = number - static_cast<size_t>(std::count_if(g_empty.begin(), g_empty.end(), [&](uint32_t e) { return e < number; }));
    const size_t before = g_out.size() + g_impounded.size();
    return car >= before && car - before < g_stored.size() && std::find(g_empty.begin(), g_empty.end(), number) == g_empty.end() ? g_stored[car - before] : 0;
}

void lineFor(uint32_t car) {
    const uint32_t text = fr::has(favs(), car) ? kRemoveText : kAddText;
    memcpy(reinterpret_cast<uint8_t*>(g_line + 3) + 0xC, &text, 4);
}

// The page's rows as they come: the first one arranges the stored cars, and a favourite's row gets its star.
void pageRow(uint64_t field, uint64_t array, uint32_t n) {
    for (uint32_t i = 0; i < n; i++) {
        const uint64_t row = rd<uint64_t>(rd<uint64_t>(array + 0x28 + 8ull * i) + 8);
        if (!inScript(row)) continue;
        const uint32_t number = rd<uint32_t>(row + 8), icon = rd<uint32_t>(row + 0x18);
        const bool empty = isEmpty(row);
        if (number >= 1000 || (!empty && !isKind(icon))) continue;  // another app's, or done before
        if (!number && n == 1) {                                     // the first row of a page
            uint64_t lists[3] = {};
            g_empty.clear(), g_car = g_lineOf = 0, g_moved = false;
            g_found = find(field, lists);
            SEEN("page %llX: lists %s, out %zu stored %zu impounded %zu, first stored %08X", field, g_found ? "found" : "NOT found", g_out.size(), g_stored.size(), g_impounded.size(), g_stored.empty() ? 0 : g_stored[0]);
            if (g_found) {
                forget();
                arrange(lists[1], favs());
            }
        }
        if (empty && std::find(g_empty.begin(), g_empty.end(), number) == g_empty.end()) g_empty.push_back(number);
        if (empty) continue;
        if (const uint32_t car = storedAt(number)) star(row, fr::has(favs(), car));
    }
}

// A car's lines are complete with "Rename": Request, Set Destination, Rename, and ours goes behind them, into the fourth place of the game's array.
// A car with no free delivery left has four lines of the game's (Request for money, Free 0/3, Set Destination, Rename) and the array is full; a longer
// array of ours in its place stops the game. There the line that only says "Free 0/3" gives its place: the two behind it move up, ours is last
// again, and a press on the second or third line is told to the app as one on its third or fourth (message()). A "Free" line
// that still has deliveries (+0x14 of its row) is never taken out.
// 1 when ours was added behind the others, 2 when it took the place, 0 when the lines are not what we know.
int ourLine(uint64_t list, uint64_t array, uint32_t n) {
    if (!g_car || !g_line || n < 3 || n > 4 || rd<uint32_t>(array + 8) != 4) return 0;
    uint64_t boxes[4] = {}, rows[4] = {};
    if (!copy(boxes, reinterpret_cast<const void*>(array + 0x28), 8ull * n)) return 0;
    for (uint32_t i = 0; i < n; i++)
        if (rows[i] = rd<uint64_t>(boxes[i] + 8); !inScript(boxes[i]) || !inScript(rows[i])) return 0;
    if (rd<uint32_t>(rows[n - 1] + 0xC) != kRename) return 0;
    if (!copy(g_line, reinterpret_cast<const void*>(boxes[n - 1]), 0x18) || !copy(g_line + 3, reinterpret_cast<const void*>(rows[n - 1]), 0x20)) return 0;
    g_line[1] = reinterpret_cast<uint64_t>(g_line + 3);
    lineFor(g_car);
    const uint64_t mine = reinterpret_cast<uint64_t>(g_line);
    SEEN("our line for car %08X, behind %u lines", g_car, n);
#ifdef VG_TEST_FAVS
    for (uint32_t i = 0; i < n; i++) {
        uint64_t w[10] = {};
        copy(w, reinterpret_cast<const void*>(rows[i]), sizeof(w));
        SEEN("line %u: %llX %llX %llX %llX %llX %llX %llX %llX %llX %llX", i, w[0], w[1], w[2], w[3], w[4], w[5], w[6], w[7], w[8], w[9]);
    }
#endif
    if (n == 3) {
        const uint32_t four = 4;
        if (!copy(reinterpret_cast<void*>(array + 0x28 + 24), &mine, 8) || !copy(reinterpret_cast<void*>(list + 0x10), &four, 4)) return 0;
    } else {
        const uint64_t now[3] = {boxes[2], boxes[3], mine};
        if (rd<uint32_t>(rows[1] + 0xC) != kFree || rd<uint32_t>(rows[1] + 0x14) || !copy(reinterpret_cast<void*>(array + 0x28 + 8), now, sizeof(now))) return 0;
    }
    g_ours = 3, g_moved = n == 4, g_lineOf = g_car;
    return n == 3 ? 1 : 2;
}

void hkRow(uint64_t field, int index) {
    const uint64_t list = rd<uint64_t>(field), array = rd<uint64_t>(list + 8);
    const uint32_t n = rd<uint32_t>(list + 0x10);
    g_page = field;
    const bool lists = inScript(list) && inScript(array) && n && n <= 1000 && n <= rd<uint32_t>(array + 8) && rd<uint32_t>(array + 0x10) == 8;
    if (lists) pageRow(field, array, n);
    o_row(field, index);
    if (!lists) return;
    const int ours = ourLine(list, array, n);
    if (ours) g_linesField = field;
    if (ours == 1) o_row(field, index);                           // one more row
    if (ours == 2) realty::changed(reinterpret_cast<uint8_t*>(field));  // the same number of rows, others
}

bool untouched() {
    uint8_t b[kRowLen];
    return copy(b, g_base + kRowAdded, kRowLen) && rules::checksum(b, kRowLen) == kRowSum;
}

// VISE runs a copy of each plugin under another name, so the file beside it tells.
bool picsInstalled() {
    static int is = -1;
    if (is >= 0) return is != 0;
    wchar_t path[MAX_PATH + 40] = L"";
    const HMODULE core = GetModuleHandleW(L"vise_core.dll");
    wchar_t* slash = core && GetModuleFileNameW(core, path, MAX_PATH) ? wcsrchr(path, L'\\') : nullptr;
    if (slash) wcscpy_s(slash + 1, 40, L"plugins\\ViceGaragePics.asi");
    is = slash && GetFileAttributesW(path) != INVALID_FILE_ATTRIBUTES;
    return is != 0;
}

// ---- In the save ---------------------------------------------------------------------------------------------------------------------------------------
// VISE keeps a blob under a name in each story save. It reads a name at a load only when it was asked for before, so the first asking comes when
// the mod starts, long before the script runs. Each load has a number of its own: what is written goes to the save it was read from.
constexpr char kName[] = "ViceGarage.favourites";

const vise_gameui_api_v1* saves() {
    static vise_gameui_api_v1 api{};
    if (api.size) return &api;
    using Get = int(VISE_CALL*)(void*, uint32_t);
    const HMODULE core = GetModuleHandleW(L"vise_core.dll");
    const auto get = core ? reinterpret_cast<Get>(reinterpret_cast<void*>(GetProcAddress(core, "vise_core_get_gameui_api"))) : nullptr;
    vise_gameui_api_v1 now{};
    if (!get || !get(&now, sizeof(now)) || !now.available || now.size < offsetof(vise_gameui_api_v1, save_data_set) + sizeof(now.save_data_set) || !now.save_data_get || !now.save_data_set) return nullptr;
    api = now;
    return &api;
}

void store() {
    static uint64_t known = ~0ull;
    static int said = 0;  // what the log was told last: 1 no such VISE, 2 not read, 3 not written
    const auto say = [&](int what, const char* text) {
        if (said != what) said = what, game::logf("%s", text);
    };
    const vise_gameui_api_v1* api = saves();
    if (!api) return say(1, "favourites are not kept in the save: this VISE has no data of mods in saves");
    char blob[4096];
    uint64_t generation = 0;
    uint32_t size = 0;
    int32_t present = 0;
    if (api->save_data_get(api->ctx, kName, &generation, blob, sizeof(blob), &size, &present) != VISE_OK) return say(2, "favourites are not kept in the save: VISE can't read them");
    if (generation != known) {  // another save was loaded: its favourites, or none
        known = generation;
        std::vector<uint32_t> f = present > 0 ? fr::unpack(blob, size) : std::vector<uint32_t>();
        const size_t n = f.size();
        AcquireSRWLockExclusive(&g_lock);
        g_favs.swap(f), g_changed = false;
        ReleaseSRWLockExclusive(&g_lock);
        if (present < 0) say(2, "the favourites of this save were not read: VISE was asked too late");
        else game::logf("%zu favourites in this save", n), said = 0;
        return;
    }
    AcquireSRWLockExclusive(&g_lock);
    const bool changed = g_changed;
    const std::string packed = changed ? fr::pack(g_favs) : std::string();
    g_changed = false;
    ReleaseSRWLockExclusive(&g_lock);
    if (!changed) return;
    if (api->save_data_set(api->ctx, kName, generation, packed.data(), static_cast<uint32_t>(packed.size())) == VISE_OK) return;
    AcquireSRWLockExclusive(&g_lock);  // while a save is being read: once more the next time
    g_changed = true;
    ReleaseSRWLockExclusive(&g_lock);
}

}  // namespace

void add(uint8_t* gameBase) {
    g_base = gameBase;
    if (!g_line) g_line = reinterpret_cast<uint64_t*>(memory(7 * sizeof(uint64_t)));
    if (const vise_gameui_api_v1* api = saves()) {  // so that the name is read at the first load
        char blob[4096];
        uint64_t generation = 0;
        uint32_t size = 0;
        int32_t present = 0;
        api->save_data_get(api->ctx, kName, &generation, blob, sizeof(blob), &size, &present);
    }
}

// ViceGaragePics changes the same rows, and reads the lists when the page's first row comes: ours has to run before its, so that it sees the cars in
// our order. So ours waits for its hook; where it is installed but did not hook within a minute, ours goes in alone.
void keep() {
    static ULONGLONG since = 0, next = 0;
    static bool said = false;
    const ULONGLONG now = GetTickCount64();
    if (!g_base || now < next) return;
    next = now + 500;
    store();
    if (g_in) return;
    if (!since) since = now;
    const bool pics = picsInstalled(), clean = untouched(), other = !clean && host::linkable(kRowAdded);
    if (!clean && !other) {
        if (!said) said = true, game::logf("no favourites in the delivery app: another mod uses the same game code");
        return;
    }
    if (clean && pics && now - since < 60000) return;
    if (const char* why = host::hook(kRowAdded, reinterpret_cast<void*>(&hkRow), reinterpret_cast<void**>(&o_row))) {
        if (!said) said = true, game::logf("no favourites in the delivery app: %s", why);
        return;
    }
    g_in = true;
    game::logf("favourites in the delivery app%s", other ? " (in front of another mod's hook of its rows)" : "");
}

// Whether the lines the app last made still have ours.
bool lineThere() {
    const uint64_t list = rd<uint64_t>(g_linesField), array = rd<uint64_t>(list + 8);
    return g_line && inScript(list) && inScript(array) && rd<uint32_t>(list + 0x10) == 4 && rd<uint64_t>(array + 0x28 + 8ull * g_ours) == reinterpret_cast<uint64_t>(g_line);
}

// The screen says which row has the focus (its place in its section, then its number on the page), and which was pressed (its place in its
// section only, the same for all three sections): so the row that had the focus last tells which car's lines open.
// Once our line is among a car's lines, a press on it never reaches the app, whatever else happened in between (the app would take it for
// another line): only the next car's lines, or a new page, end that.
bool message(uint32_t* out) {
    uint32_t m[3];
    if (!g_in || !copy(m, out, sizeof(m))) return false;
    SEEN("message %08X %08X %08X, focus %u, car %08X, line of %08X%s", m[0], m[1], m[2], g_focus, g_car, g_lineOf, g_moved ? " (moved)" : "");
    if (m[0] == kFocus && m[2] < 1000) g_focus = m[2], g_focusAt = m[1];
    if (m[0] != kSelected) return false;
    if (m[2] == kPageRows) {  // a car's lines open
        g_lineOf = 0, g_moved = false;
        g_car = m[1] == g_focusAt ? storedAt(g_focus) : 0;
        if (g_car && (m[1] >= g_stored.size() || g_stored[m[1]] != g_car)) g_car = 0;  // not the row we think it is
        return false;
    }
    if (m[2] != kLines || !g_lineOf) return false;
    if (!lineThere()) return g_lineOf = 0, g_moved = false, false;  // the app has made other lines since
    if (m[1] != g_ours) {
        const uint32_t to = m[1] + 1;
        if (g_moved && (m[1] == 1 || m[1] == 2)) copy(out + 1, &to, 4);  // the app has them one further down
        return false;
    }
    AcquireSRWLockExclusive(&g_lock);
    fr::toggle(g_favs, g_lineOf), g_changed = true;
    ReleaseSRWLockExclusive(&g_lock);
    lineFor(g_lineOf);
    realty::changed(reinterpret_cast<uint8_t*>(g_linesField));  // the lines are shown anew, ours with its other words
    return copy(out, &kFocus, 4);
}

const char* words(uint32_t text) { return text == kAddText ? "Add to Favorites" : text == kRemoveText ? "Remove from Favorites" : nullptr; }

}  // namespace favourites
