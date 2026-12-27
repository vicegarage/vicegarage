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
#include "words.h"
#include "settings.h"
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
// announced as changed, and ours shows its other words. The page behind them stays as the script built it, so live() puts it in the new order.
namespace favourites {
namespace {

using namespace rows;
namespace fr = favourites_rules;

constexpr uint32_t kRowAdded = 0x5915100, kRowLen = 9;
constexpr uint64_t kRowSum = 0x1C9725A5486C6443ull;
constexpr uint32_t kKinds[] = {0x682549AA, 0xAC87DCA2, 0xE3C9FC15, 0x64B67C65, 0x525CC367};  // the icons of a car, motorcycle, van, bicycle, boat
constexpr uint32_t kStar = 0xF325A796;                                                        // BLIP_EMOJI_STAR
constexpr uint32_t kRename = 0xE9053BC4, kFree = 0xBAAE316F, kPremium = 0x74CB860A;  // the texts of a car's lines: Rename, Free 0/3, Upgrade to Premium
constexpr uint32_t kOurs = 3;                                 // ours is always the fourth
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
std::vector<uint32_t> g_pressed;  // the cars the player marked or unmarked that the file does not know of yet
bool g_byFile = false;         // the save can't have them: g_favs are the file's, of all saves
bool g_unread = false;         // script only: this save's favourites could not be read

// The page as it was last filled: the game's scripts run one after the other, so these need no lock.
uint64_t g_page = 0;
uint64_t g_screen = 0;             // a field of the app's screen, once one is known: its own cars lie around it
std::vector<uint32_t> g_natural;   // the stored cars in the app's own order
std::vector<uint32_t> g_out, g_stored, g_impounded;  // the keys, the stored ones as arranged
std::vector<uint32_t> g_empty;                       // the rows that say "Empty"
std::vector<uint32_t> g_registered;                  // the keys of the registered cars when the page was made
bool g_found = false;
uint32_t g_focus = 0, g_focusAt = 0;  // the row of the page that had the focus last: its number, and its place in its section
uint32_t g_car = 0;        // the stored car whose row was pressed last, 0: another kind of car. Its lines get ours
uint32_t g_lineOf = 0;     // the car whose lines have ours now
bool g_moved = false;      // ours took the place of the second line: the screen's second and third line are the app's third and fourth
// Our line: the box (3 words), then the row (4).
// Never freed: the game's list may still point to it when the mod goes.
uint64_t* g_line = nullptr;
uint64_t g_linesField = 0; // where the lines were added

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
    if (!inScript(array) || !fr::carList(n, rd<uint32_t>(array + 8), rd<uint32_t>(array + 0x10))) return false;
    for (uint32_t i = 0; i < n; i++) {
        const uint32_t key = rd<uint32_t>(array + 0x28 + 0x40ull * i + 0x34);
        if (!fr::has(registered, key)) return false;
        keys.push_back(key);
    }
    return true;
}

// The three lists. The script made them shortly before the page, so they lie a little before it: looked for from the page's end downwards, as
// ViceGaragePics does, so that both find the same ones. Memory that can't be read counts as empty, and is read without a fault: a fault is slow.
bool find(uint64_t field, uint64_t (&lists)[3]) {
    static std::vector<uint64_t> mem;
    std::vector<uint32_t>& registered = g_registered;
    const uint64_t end = (field & ~uint64_t{0xFFF}) + kAhead, start = end - kBack - kAhead;
    if (field < 0x10000 + uint64_t{kBack}) return false;
    registered.resize(fr::kRoom + 8);
    registered.resize(static_cast<size_t>(property::carKeys(registered.data(), static_cast<int>(registered.size()))));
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

// A favourite that is no registered car any more was sold or lost: it goes. One that is out or impounded stays.
void forget() {
    AcquireSRWLockExclusive(&g_lock);
    std::vector<uint32_t> left = fr::present(g_favs, g_registered);
    if (!g_byFile && left != g_favs) g_favs.swap(left), g_changed = true;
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
    std::vector<uint32_t> f = favs();
    for (uint32_t i = 0; i < n; i++) {
        const uint64_t row = rd<uint64_t>(rd<uint64_t>(array + 0x28 + 8ull * i) + 8);
        if (!inScript(row)) continue;
        const uint32_t number = rd<uint32_t>(row + 8), icon = rd<uint32_t>(row + 0x18);
        const bool empty = isEmpty(row);
        if (number >= 1000 || (!empty && !isKind(icon))) continue;  // another app's, or one that has a picture already
        if (!number && n == 1) {                                     // the first row of a page
            uint64_t lists[3] = {};
            g_empty.clear(), g_car = 0, g_focus = g_focusAt = ~0u;  // the page says anew which row has the focus
            // Opened again while the phone stays up, the page's field lies far from the lists; what it points to still lies by them.
            g_found = find(field, lists) || find(rd<uint64_t>(field), lists);
            if (g_found) g_natural = g_stored;
            if (g_found) {
                forget(), f = favs();
                arrange(lists[1], f);
            }
        }
        if (empty && std::find(g_empty.begin(), g_empty.end(), number) == g_empty.end()) g_empty.push_back(number);
        if (empty) continue;
        if (const uint32_t car = storedAt(number)) star(row, fr::has(f, car));
    }
}

// A car's lines are complete with "Rename": Request, Set Destination, Rename, and ours goes behind them, into the fourth place of the game's array.
// A car with no free delivery left has four lines of the game's (Request for money, Free 0/3, Set Destination, Rename) and the array is full; a longer
// array of ours in its place stops the game. There the line that only says "Free 0/3" gives its place: the two behind it move up, ours is last
// again, and a press on the second or third line is told to the app as one on its third or fourth (message()). A "Free" line
// that still has deliveries (+0x14 of its row) is never taken out.
// Without Premium the second line is "Upgrade to Premium" instead. It gives its place as well, as long as a car is out: that one's page still has it.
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
    if (n == 3) {
        const uint32_t four = 4;
        if (!copy(reinterpret_cast<void*>(array + 0x28 + 24), &mine, 8) || !copy(reinterpret_cast<void*>(list + 0x10), &four, 4)) return 0;
    } else {
        const uint64_t now[3] = {boxes[2], boxes[3], mine};
        const uint32_t second = rd<uint32_t>(rows[1] + 0xC);
        const bool gives = second == kFree ? !rd<uint32_t>(rows[1] + 0x14) : second == kPremium && !g_out.empty();
        if (!gives || !copy(reinterpret_cast<void*>(array + 0x28 + 8), now, sizeof(now))) return 0;
    }
    g_moved = n == 4, g_lineOf = g_car;
    return n == 3 ? 1 : 2;
}

// Once the page is made the app keeps its stored cars in an array of its own, far from the lists it made the page from: a press on a row
// orders the car at that place in it. Looked for around the screen's fields by the first car's key, and it counts only when it holds exactly
// the stored cars in the order we know. 0: not there. Read page by page without a fault, about 1 ms, and only when the player presses our line.
uint64_t carsNow() {
    constexpr uint64_t kAround = 0x400000;
    static std::vector<uint32_t> page(0x400);
    const size_t n = g_stored.size();
    if (!n || !g_screen) return 0;
    for (uint64_t p = (g_screen & ~uint64_t{0xFFF}) - kAround; p < (g_screen & ~uint64_t{0xFFF}) + kAround; p += 0x1000) {
        SIZE_T got = 0;
        if (!ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<const void*>(p), page.data(), 0x1000, &got) || got != 0x1000) continue;
        for (size_t i = 1; i < 0x400; i += 2) {  // a key lies at +0x34 of an element, and elements at a multiple of 8
            if (page[i] != g_stored[0]) continue;
            const uint64_t array = p + 4 * i - 0x34 - 0x28;
            const uint32_t room = rd<uint32_t>(array + 8);
            if (rd<uint32_t>(array + 0x10) != 0x40 || room < n || room > 1000) continue;
            bool same = true;
            for (size_t k = 1; k < n && same; k++) same = rd<uint32_t>(array + 0x28 + 0x40ull * k + 0x34) == g_stored[k];
            if (same) return array;
        }
    }
    return 0;
}

// The stored cars of that array in another order: to[k] is the place the k-th comes from.
bool reorder(uint64_t array, const std::vector<uint32_t>& to) {
    std::vector<uint8_t> was(to.size() * 0x40), now(to.size() * 0x40);
    if (!copy(was.data(), reinterpret_cast<const void*>(array + 0x28), was.size())) return false;
    for (size_t k = 0; k < to.size(); k++) memcpy(&now[k * 0x40], &was[to[k] * size_t{0x40}], 0x40);
    return copy(reinterpret_cast<void*>(array + 0x28), now.data(), now.size());
}

// From where each stored car comes when the favourites are first and the others follow in the app's own order. Empty: nothing to do, or not known.
std::vector<uint32_t> wanted(const std::vector<uint32_t>& f) {
    std::vector<uint32_t> to;
    bool same = true;
    for (const uint32_t i : fr::order(g_natural, f)) {
        const auto at = std::find(g_stored.begin(), g_stored.end(), g_natural[i]);
        if (at == g_stored.end()) return {};
        same = same && static_cast<size_t>(at - g_stored.begin()) == to.size();
        to.push_back(static_cast<uint32_t>(at - g_stored.begin()));
    }
    return same || to.size() != g_stored.size() ? std::vector<uint32_t>() : to;
}

// The page that is on the screen, in the new order: a press on our line changes the favourites while the page behind the lines stays as the app
// built it. The screen keeps each section's rows in a field of its own, a little before the field of the lines: the one whose rows are our
// stored cars, one for one, is the section. A row keeps its place and its number and shows another car (what it shows lies from +0x10 to its
// end at +0x38), each changed part announced by itself: announcing the section anew leaves rows that can no longer be pressed (seen 2026-12-26).
// The app's own cars change places the same way, so a press orders the car the row shows. Without them nothing is changed.
void live() {
    constexpr size_t kShown = 0x28;
    const size_t n = g_stored.size();
    const std::vector<uint32_t> f = favs();
    if (!g_found || !g_linesField || !n) return;
    std::vector<uint64_t> rows(n);
    bool section = false;
    for (uint64_t at = g_linesField - 0x200; at < g_linesField && !section; at += 8) {
        const uint64_t list = rd<uint64_t>(at), array = rd<uint64_t>(list + 8);
        if (!inScript(list) || !inScript(array) || rd<uint32_t>(list + 0x10) != n || rd<uint32_t>(array + 8) < n || rd<uint32_t>(array + 0x10) != 8) continue;
        section = true;
        for (size_t i = 0; i < n && section; i++) {
            rows[i] = rd<uint64_t>(rd<uint64_t>(array + 0x28 + 8ull * i) + 8);
            section = inScript(rows[i]) && storedAt(rd<uint32_t>(rows[i] + 8)) == g_stored[i];
        }
    }
    if (!section) return;
    g_screen = g_linesField;
    const std::vector<uint32_t> to = wanted(f);
    std::vector<uint8_t> was(n * kShown);
    for (size_t k = 0; k < n; k++)
        if (!copy(&was[k * kShown], reinterpret_cast<const void*>(rows[k] + 0x10), kShown)) return;
    if (!to.empty()) {
        const uint64_t cars = carsNow();
        if (!cars || !reorder(cars, to)) return;
        std::vector<uint32_t> keys(n);
        for (size_t k = 0; k < n; k++) keys[k] = g_stored[to[k]], copy(reinterpret_cast<void*>(rows[k] + 0x10), &was[to[k] * kShown], kShown);
        g_stored = keys;
    }
    for (size_t k = 0; k < n; k++) {
        star(rows[k], fr::has(f, g_stored[k]));
        uint8_t now[kShown];
        if (!copy(now, reinterpret_cast<const void*>(rows[k] + 0x10), kShown)) continue;
        for (size_t at = 0; at < kShown; at += 8)
            if (memcmp(now + at, &was[k * kShown + at], 8)) realty::changed(reinterpret_cast<uint8_t*>(rows[k] + 0x10 + at));
    }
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

// The file: written with every change, read when the save has nothing of ours or can't be asked. The save goes before it.
constexpr wchar_t kFile[] = L"\\ViceGarage-favorites.txt";
std::vector<uint32_t> g_file, g_ahead;  // script only. g_ahead: those the file knows better than any save
bool g_fileRead = false;       // it was read, or is not there: only then is it written
void readFile() {
    if (g_fileRead || settings::folder().empty()) return;
    HANDLE h = CreateFileW((settings::folder() + kFile).c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return void(g_fileRead = GetLastError() == ERROR_FILE_NOT_FOUND);
    std::string text(1 << 16, '\0');
    DWORD got = 0;
    if (ReadFile(h, text.data(), static_cast<DWORD>(text.size()), &got, nullptr)) text.resize(got), g_file = fr::fileRead(text), g_ahead = fr::fileRead(text, '*'), g_fileRead = true;
    CloseHandle(h);
}
void writeFile() {  // whole or not at all
    const std::wstring to = settings::folder() + kFile, fresh = to + L".new";
    const std::string text = fr::fileText(g_file, g_ahead);
    HANDLE h = CreateFileW(fresh.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    DWORD put = 0;
    const bool whole = h != INVALID_HANDLE_VALUE && WriteFile(h, text.data(), static_cast<DWORD>(text.size()), &put, nullptr) && put == text.size();
    if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
    if (!whole || !MoveFileExW(fresh.c_str(), to.c_str(), MOVEFILE_REPLACE_EXISTING)) game::logf("the favourites could not be written to their file");
}
void fileFollows() {
    if (!g_fileRead) return;
    AcquireSRWLockExclusive(&g_lock);
    const std::vector<uint32_t> pressed = std::move(g_pressed), now = g_favs;
    g_pressed.clear();
    ReleaseSRWLockExclusive(&g_lock);
    if (pressed.empty()) return;
    fr::follow(g_file, pressed, now);
    fr::follow(g_ahead, pressed, g_byFile ? pressed : std::vector<uint32_t>());
    writeFile();
}
// VISE has nothing for us: the favourites are the file's.
void byFile() {
    if (!g_fileRead) return;
    AcquireSRWLockExclusive(&g_lock);
    if (!g_byFile) g_byFile = true, g_favs = g_file, g_changed = false;
    const size_t n = g_favs.size();
    ReleaseSRWLockExclusive(&g_lock);
    static bool said = false;
    if (!said) said = true, game::logf("favourites are kept in ViceGarage-favorites.txt: %zu there", n);
}

void store() {
    readFile();
    fileFollows();
    static uint64_t known = ~0ull;
    static int said = 0;  // what the log was told last: 1 no such VISE, 2 not read, 3 not written
    const auto say = [&](int what, const char* text) {
        if (said != what) said = what, game::logf("%s", text);
    };
    const vise_gameui_api_v1* api = saves();
    if (!api) return say(1, "favourites are not kept in the save: this VISE has no data of mods in saves"), byFile();
    char blob[4096];
    uint64_t generation = 0;
    uint32_t size = 0;
    int32_t present = 0;
    if (api->save_data_get(api->ctx, kName, &generation, blob, sizeof(blob), &size, &present) != VISE_OK) return say(2, "favourites are not kept in the save: VISE can't read them"), byFile();
    if (generation != known) {  // another save was loaded: its favourites, or none
        known = generation;
        std::vector<uint32_t> f = present > 0 ? fr::unpack(blob, size) : g_file;  // a save without any of ours: the file's, as after playing where only that works
        const std::vector<uint32_t> had = f;
        if (present > 0) fr::follow(f, g_ahead, g_file);
        if (f.size() > fr::kRoom) f.resize(fr::kRoom);  // more don't fit into a save
        const size_t n = f.size();
        const bool differs = f != had;
        g_unread = present < 0;
        AcquireSRWLockExclusive(&g_lock);
        g_favs.swap(f), g_changed = present == 0 ? n > 0 : present > 0 && differs, g_byFile = g_unread;
        ReleaseSRWLockExclusive(&g_lock);
        if (const size_t before = g_file.size(); present > 0 && g_fileRead) {  // for where the save can't be asked
            fr::follow(g_file, g_favs, g_favs);
            if (g_file.size() != before) writeFile();
        }
        if (g_unread) say(2, "the favourites of this save were not read, and none are kept in it: VISE was asked too late. The file has them");
        else if (n) game::logf("%zu favourites in this save", n), said = 0;
        return;
    }
    if (g_unread) return;  // what the save has is not known: nothing is written over it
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

// Whether the lines the app last made still have ours: it lies where it was put, in whatever array the field's list has now (the game
// takes another one when a row is added). Read anew each time, and nothing but our own line has that address.
bool lineThere() {
    const uint64_t list = rd<uint64_t>(g_linesField), array = rd<uint64_t>(list + 8);
    return g_line && g_linesField && list && array && rd<uint32_t>(list + 0x10) == 4 && rd<uint64_t>(array + 0x28 + 8ull * kOurs) == reinterpret_cast<uint64_t>(g_line);
}

// The screen says which row has the focus (its place in its section, then its number on the page), and which was pressed (its place in its
// section only, the same for all three sections): so the row that had the focus last tells which car's lines open.
// While our line lies among the lines the app made last, a press on it never reaches the app, whatever else happened in between (the app
// would take it for another line): that is judged by the lines themselves, not by what was heard since.
bool message(uint32_t* out) {
    uint32_t m[3];
    if (!copy(m, out, sizeof(m))) return false;
    if (m[0] == kFocus && m[2] < 1000) g_focus = m[2], g_focusAt = m[1];
    if (m[0] != kSelected) return false;
    if (m[2] == kPageRows) {  // a car's lines open: the ones before are gone, wherever they were
        g_linesField = 0, g_lineOf = 0, g_moved = false;
        g_car = m[1] == g_focusAt ? storedAt(g_focus) : 0;
        if (g_car && (m[1] >= g_stored.size() || g_stored[m[1]] != g_car)) g_car = 0;  // not the row we think it is
        return false;
    }
    if (m[2] != kLines || !lineThere()) return false;
    if (m[1] != kOurs) {
        const uint32_t to = m[1] + 1;
        if (g_moved && (m[1] == 1 || m[1] == 2)) copy(out + 1, &to, 4);  // the app has them one further down
        return false;
    }
    AcquireSRWLockExclusive(&g_lock);
    fr::toggle(g_favs, g_lineOf), g_changed = true, g_pressed.push_back(g_lineOf);
    ReleaseSRWLockExclusive(&g_lock);
    lineFor(g_lineOf);
    live();
    realty::changed(reinterpret_cast<uint8_t*>(g_linesField));  // the lines are shown anew, ours with its other words
    return copy(out, &kFocus, 4);
}

const char* words(uint32_t text) { return text == kAddText ? TR("Add to Favorites") : text == kRemoveText ? TR("Remove from Favorites") : nullptr; }

}  // namespace favourites
