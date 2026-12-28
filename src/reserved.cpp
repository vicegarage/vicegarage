#include "reserved.h"

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <string>
#include <utility>

#include "cars.h"
#include "game.h"
#include "garages.h"
#include "host.h"
#include "owned.h"
#include "property.h"
#include "records.h"
#include "reserved_list.h"
#include "sales.h"
#include "saves.h"
#include "settings.h"

namespace reserved {
namespace {

using garages::Reserved;
using garages::Spot;

constexpr char kName[] = "ViceGarage.reserved";
constexpr const wchar_t* kFile = L"\\ViceGarage reserved spaces (automatic).txt";

std::vector<Reserved> g_all;
std::vector<uint32_t> g_there;  // the numbers of the cars the game has now
reserved_list::Sold g_sold;
sales::Watch g_sales;  // the file has those of other saves too: there only what is certainly sold ends
uint64_t g_generation = ~0ull;  // of the save they were read from, VISE's number
bool g_loaded = false, g_byFile = false, g_keep = true;  // keep: the save's own could not be read, so they are not written over
bool g_fresh = false;  // the save has no list of its own yet: what the file has for its cars is taken over
std::string g_stored;
ULONGLONG g_next = 0, g_asks = 0;
bool g_news = false;
std::vector<uint32_t> g_refused;  // how everything stood when the game refused: not tried again before that is another

SRWLOCK g_lock = SRWLOCK_INIT;
std::vector<Reserved> g_disk;  // what the file had, or is to have
std::atomic<bool> g_isRead{false}, g_toWrite{false};

bool there(uint32_t number) { return std::find(g_there.begin(), g_there.end(), number) != g_there.end(); }
std::string written(const std::vector<Reserved>& all) { return reserved_list::pack(all); }

// Whether it is known which spaces are reserved in the save that is played.
bool sync(ULONGLONG now) {
    const vise_gameui_api_v1* api = saves::api();
    static char bytes[saves::kPiece];
    uint64_t generation = 0;
    uint32_t size = 0;
    int32_t present = 0;
    if (!api || api->save_data_get(api->ctx, kName, &generation, bytes, sizeof(bytes), &size, &present) != VISE_OK) {
        if (g_byFile) return true;
        if (!g_asks) g_asks = now;
        if (now - g_asks < 10000 || !g_isRead) return g_loaded;
        g_byFile = true, g_loaded = true, g_keep = true;
        AcquireSRWLockShared(&g_lock);
        g_all = g_disk;
        ReleaseSRWLockShared(&g_lock);
        game::logf("this save can't keep the reserved spaces: they are in a file, for all saves (%d)", static_cast<int>(g_all.size()));
        g_stored = written(g_all);
        return true;
    }
    g_asks = 0, g_byFile = false;
    if (generation == g_generation) return true;
    g_generation = generation, g_loaded = true, g_fresh = !present;
    g_keep = present >= 0 && reserved_list::unpack(bytes, present > 0 ? size : 0, g_all);
    if (!g_keep) g_all.clear(), game::logf(present < 0 ? "the reserved spaces were not read: they stay as they are in the save" : "the save's reserved spaces are damaged, or from a newer version: they stay as they are");
    else if (!g_all.empty()) game::logf("reserved spaces in this save: %d", static_cast<int>(g_all.size()));
    g_stored = present > 0 ? std::string(bytes, size) : std::string();
    return true;
}
void store() {
    if (!g_loaded || !g_keep) return;
    const std::string is = g_all.empty() && g_stored.empty() ? std::string() : written(g_all);
    if (is == g_stored) return;
    if (g_byFile) {
        AcquireSRWLockExclusive(&g_lock);
        g_disk = g_all, g_toWrite = true;
        ReleaseSRWLockExclusive(&g_lock);
    } else {
        const vise_gameui_api_v1* api = saves::api();
        if (!api || api->save_data_set(api->ctx, kName, g_generation, is.data(), static_cast<uint32_t>(is.size())) != VISE_OK) return;  // while a save is read: later again
    }
    g_stored = is;
}

}  // namespace

std::vector<Reserved> all() {
    if (!g_byFile) return g_all;
    std::vector<Reserved> mine;  // the file has those of other saves too
    for (const Reserved& r : g_all)
        if (there(r.number)) mine.push_back(r);
    return mine;
}
void set(uint32_t number, Spot at) {
    if (g_byFile) {  // another save's car on the same space keeps its line
        reserved_list::end(g_all, number);
        for (const Reserved& r : all())
            if (r.at == at) reserved_list::end(g_all, r.number);
        if (g_all.size() < reserved_list::kMost) g_all.push_back({number, at});
    } else {
        reserved_list::set(g_all, number, at);
    }
    g_keep = true, g_next = 0, g_refused.clear();
    game::logf("space %d of %08X is reserved for car %08X", at.space + 1, at.garage, number);
}
void release(uint32_t number) {
    reserved_list::end(g_all, number), g_next = 0;
    game::logf("no space is reserved for car %08X any more", number);
}
bool news() { return std::exchange(g_news, false); }
void saveLoaded() { g_all.clear(), g_there.clear(), g_sold.saveLoaded(), g_sales.saveLoaded(), g_generation = ~0ull, g_loaded = g_byFile = g_fresh = false, g_keep = true, g_stored.clear(), g_next = g_asks = 0, g_refused.clear(); }

void frame(uint8_t* base) {
    const ULONGLONG now = GetTickCount64();
    if (now < g_next) return;
    g_next = now + 500;
    if (!sync(now)) return;
    if (g_all.empty() && !g_fresh) return store();
    static std::vector<garages::Kept> cars;
    static std::vector<uint32_t> others, known;
    if (!garages::kept(base, cars, others, known)) return;
    g_there.assign(others.begin(), others.end()), g_there.insert(g_there.end(), known.begin(), known.end());
    for (const garages::Kept& c : cars) g_there.push_back(c.number);
    const std::vector<uint32_t> sold = g_sales.look(now, g_there);
    if (g_fresh && g_isRead && !cars.empty()) {
        AcquireSRWLockShared(&g_lock);
        const int n = reserved_list::takeOver(g_all, g_disk, there);
        ReleaseSRWLockShared(&g_lock);
        g_fresh = false;
        if (n) g_news = true, game::logf("%d reserved spaces taken over from the file into this save", n);
        if (g_all.empty()) return store();
    }
    // Sold: it was there, and no record of the game has it any more.
    for (const Reserved& r : std::vector<Reserved>(g_all))
        if ((g_byFile ? std::find(sold.begin(), sold.end(), r.number) != sold.end() : g_sold.look(now, r.number, there(r.number))) && !owned::exists(base, r.number)) release(r.number), g_news = true;
    store();
    // Cheap first: does everything stand as it should?
    std::vector<uint32_t> stands;
    bool wrong = false;
    for (const garages::Kept& c : cars) {
        stands.insert(stands.end(), {c.number, c.garage, static_cast<uint32_t>(c.space)});
        for (const Reserved& r : g_all) wrong |= c.garage && (c.number == r.number) != (Spot{c.garage, c.space} == r.at);
    }
    if (!wrong || stands == g_refused) return;
    garages::View v;
    if (!garages::read(base, v)) return;
    const std::vector<garages::Step> steps = garages::keepReserved(v);
    if (steps.empty()) return void(g_refused = std::move(stands));
    if (cars::sitsIn(steps)) return;
    const records::Can can = records::ask();
    if (can == records::Can::soon) return void(g_next = 0);
    if (can == records::Can::no || !garages::carryAll(base, v, steps)) return g_refused = std::move(stands), game::logf("a car could not be put where its space is reserved: tried again when the cars stand otherwise");
    std::vector<uint32_t> at;
    for (const garages::Step& s : steps) {
        const garages::Car& c = v.cars[v.byNumber(s.number)];
        for (const uint32_t g : {s.to.garage, c.garage})
            if (g && std::find(at.begin(), at.end(), g) == at.end()) at.push_back(g);
        game::logf("%08X (%08X) goes from space %d of %08X to space %d of %08X, for the reserved spaces", c.key, c.number, c.space + 1, c.garage, s.to.space + 1, s.to.garage);
    }
    for (const uint32_t g : at) property::carsChanged(g);
    g_news = true, g_next = 0;
}

void start() {
    if (const vise_gameui_api_v1* api = saves::api()) {
        static char bytes[saves::kPiece];
        uint64_t generation = 0;
        uint32_t size = 0;
        int32_t present = 0;
        api->save_data_get(api->ctx, kName, &generation, bytes, sizeof(bytes), &size, &present);  // VISE reads a name at a load only when it was asked for before
    }
}

void disk() {
    const std::wstring file = settings::folder() + kFile;
    if (!g_isRead) {
        FILE* f = nullptr;
        const errno_t why = _wfopen_s(&f, file.c_str(), L"rb");
        if (why && why != ENOENT) return;  // another program has it: later
        std::vector<Reserved> all;
        char line[100];
        unsigned number = 0, garage = 0;
        int space = 0;
        while (f && fgets(line, sizeof(line), f))
            if (sscanf_s(line, "%x %x %d", &number, &garage, &space) == 3 && number && garage && space >= 1 && space <= 200 && all.size() < reserved_list::kMost) all.push_back({number, {garage, space - 1}});
        if (f) fclose(f);
        AcquireSRWLockExclusive(&g_lock);
        g_disk = std::move(all);
        ReleaseSRWLockExclusive(&g_lock);
        g_isRead = true;
    }
    if (!g_toWrite) return;
    AcquireSRWLockExclusive(&g_lock);
    const std::vector<Reserved> all = g_disk;
    g_toWrite = false;
    ReleaseSRWLockExclusive(&g_lock);
    const std::wstring fresh = file + L".new";
    FILE* f = nullptr;
    bool ok = !_wfopen_s(&f, fresh.c_str(), L"wb") && f;
    if (ok) {
        fprintf(f, "; ViceGarage: a car's number, its garage, the space that is kept for it. Written by the mod.\r\n");
        for (const Reserved& r : all) fprintf(f, "%08X %08X %d\r\n", r.number, r.at.garage, r.at.space + 1);
        ok = !ferror(f), ok = !fclose(f) && ok;
    }
    if (ok && MoveFileExW(fresh.c_str(), file.c_str(), MOVEFILE_REPLACE_EXISTING)) return;
    static bool told = false;
    if (!told) told = true, game::logf("the reserved spaces could not be written to their file");
}

}  // namespace reserved
