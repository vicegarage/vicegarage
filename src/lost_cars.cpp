#include "lost_cars.h"

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "car_looks.h"
#include "game.h"
#include "garages.h"
#include "host.h"
#include "looks.h"
#include "lost_follow.h"
#include "lots.h"
#include "property.h"
#include "records.h"
#include "saves.h"
#include "settings.h"

namespace lost_cars {
namespace {

using lots::kAll;
using lots::kLots;

constexpr const char* kNames[lost::kPieces] = {"ViceGarage.cars", "ViceGarage.cars2"};
constexpr const wchar_t* kFile = L"\\ViceGarage cars (automatic).txt";

// ---- the script's ----
lost::Follow g_follow;
uint64_t g_generation = ~0ull;  // of the save the list was read from, VISE's number
bool g_known = false;           // VISE could read what the save has
std::string g_stored;           // what the next save gets now
std::vector<car_looks::Entry> g_looks;
struct Was { uint32_t key = 0, sum = 0; };
std::map<uint32_t, Was> g_was;  // by the car's number: the look last read
ULONGLONG g_next = 0;
size_t g_turn = 0;
lost_texts::Count g_missing;
std::string g_said;
bool g_news = false;
bool g_tell = false;      // the message is due, once the player can see it
ULONGLONG g_seesFrom = 0;
struct Bringing {
    bool on = false, planned = false;
    int cars = 0, lots = 0, failed = 0, noSpace = 0;
    bool tried[kLots] = {};
    ULONGLONG until = 0;  // a lot just given gets its spaces a moment later
    garages::View from;   // the missing cars, and where they were
    std::vector<car_file::Look> looks;
    garages::Restore plan;
    size_t next = 0;
} g_bring;

// ---- shared with the mod's own thread ----
SRWLOCK g_lock = SRWLOCK_INIT;
std::vector<car_looks::Entry> g_read;  // what the file had
std::string g_write;                   // what it is to have
std::atomic<bool> g_isRead{false}, g_taken{false}, g_toWrite{false};

uint32_t clock() {
    FILETIME t;
    GetSystemTimeAsFileTime(&t);
    return static_cast<uint32_t>((static_cast<uint64_t>(t.dwHighDateTime) << 32 | t.dwLowDateTime) / 10000000 - 11644473600ull);
}

// Whether another save was loaded: its list.
bool sync() {
    const vise_gameui_api_v1* api = saves::api();
    if (!api) return false;
    static char bytes[lost::kPieces * lost::kPiece];
    uint64_t generation[lost::kPieces] = {};
    size_t n = 0;
    bool known = true;
    for (size_t i = 0; i < lost::kPieces; i++) {
        uint32_t size = 0;
        int32_t present = 0;
        if (api->save_data_get(api->ctx, kNames[i], &generation[i], bytes + n, static_cast<uint32_t>(lost::kPiece), &size, &present) != VISE_OK || generation[i] != generation[0]) return false;
        known &= present >= 0;
        if (present > 0) n += size;
    }
    if (generation[0] == g_generation) return true;
    g_generation = generation[0], g_known = known, g_stored.clear(), g_bring = {};
    lost::List l;
    const lost::Got got = known ? lost::unpack(bytes, n, l) : lost::Got::nothing;
    g_follow.loaded(got, l);
    if (got == lost::Got::good) game::logf("this save's list has %d cars", static_cast<int>(l.things.size()));
    else if (!known) game::logf("this save's list of cars was not read: it stays as it is");
    else if (got != lost::Got::nothing) game::logf("this save's list of cars is %s", got == lost::Got::newer ? "from a newer version: it stays as it is" : "damaged: a new one is begun");
    return true;
}
void store() {
    const vise_gameui_api_v1* api = saves::api();
    if (!api || !g_known || !g_follow.settled() || !g_follow.writable()) return;
    const std::string all = lost::pack(g_follow.list());
    if (all == g_stored) return;
    for (size_t i = 0; i < lost::kPieces; i++) {
        const size_t from = std::min(i * lost::kPiece, all.size()), size = std::min(all.size() - from, lost::kPiece);
        if (api->save_data_set(api->ctx, kNames[i], g_generation, all.data() + from, static_cast<uint32_t>(size)) != VISE_OK) return;  // while a save is read: later again
    }
    g_stored = all;
}

// The checksum of the car's look. Read when it is new, else each car in turn, as it takes going through all of the game's looks.
uint32_t lookSum(uint8_t* base, const garages::Kept& c, bool now, bool& changed) {
    Was& w = g_was[c.number];
    if (w.key == c.look && !now) return w.sum;
    car_looks::Entry e;
    if (!looks::read(base, c.look, e.look)) return w.key == c.look ? w.sum : 0;
    w = {c.look, car_looks::sumOf(e.look)};
    e.number = c.number, e.key = c.look, e.seen = clock(), e.name = garages::nameOf(c.key);
    changed |= car_looks::note(g_looks, std::move(e));
    return w.sum;
}
bool look(uint8_t* base, const Lots& l, lost::Seen& s) {
    static std::vector<garages::Kept> cars;
    if (!garages::kept(base, cars, s.others)) return false;
    bool changed = false;
    for (size_t i = 0; i < cars.size(); i++) {
        const garages::Kept& c = cars[i];
        lost::Thing t;
        t.number = c.number, t.model = c.key, t.place = c.space >= 0 ? c.garage : 0, t.space = c.space;
        t.look = lookSum(base, c, i == g_turn, changed);
        s.things.push_back(t);
    }
    g_turn = cars.empty() ? 0 : (g_turn + 1) % cars.size();
    for (int g = 0; g < kLots; g++) s.owned |= static_cast<uint8_t>(l.owned[g] << g);
    s.homes = static_cast<uint8_t>(l.home);
    if (changed) {
        std::string t = car_looks::write(g_looks);
        AcquireSRWLockExclusive(&g_lock);
        g_write = std::move(t), g_toWrite = true;
        ReleaseSRWLockExclusive(&g_lock);
    }
    return true;
}

const car_looks::Entry* entryOf(uint8_t* base, const lost::Thing& t) { return garages::canBring(base, t.model) ? car_looks::find(g_looks, t.number, t.look) : nullptr; }
void count(uint8_t* base) {
    lost_texts::Count c;
    if (g_follow.settled()) {
        for (int g = 0; g < kLots; g++)
            if (g_follow.lostOwned() >> g & 1) c.lots++, c.names.push_back(kAll[g].name);
        for (const lost::Thing& t : g_follow.list().things) {
            if (!t.missing) continue;
            if (entryOf(base, t)) c.cars++, c.names.push_back(garages::nameOf(t.model));
            else c.unknown++;
        }
    }
    if (!(c == g_missing)) g_missing = std::move(c), g_news = true;
}
void say(std::string s) { g_said = std::move(s), g_news = true; }

// Whether the player has been seeing the game for a moment, and not the picture shown while a save loads.
bool sees(ULONGLONG now) {
    const auto is = [](uint64_t id) { return (host::native(id, {}) & 0xFF) != 0; };
    if (is(0x6F9A64F38E2B40A7ull) || !is(0x0430B50DC8065BD9ull)) g_seesFrom = 0;  // GET_IS_LOADING_SCREEN_ACTIVE, IS_SCREEN_FADED_IN
    else if (!g_seesFrom) g_seesFrom = now;
    return g_seesFrom && now - g_seesFrom >= 3000;
}

// The lots first, then the cars, one of either at a time: each takes some frames.
void bringNext(uint8_t* base, const Lots& l) {
    Bringing& b = g_bring;
    const ULONGLONG now = GetTickCount64();
    for (int g = 0; g < kLots; g++) {
        if (!(g_follow.lostOwned() >> g & 1) || b.tried[g] || l.owns(g)) continue;
        const int given = l.give(g);
        if (!given) return;
        b.tried[g] = true, b.lots += given > 0, b.until = now + 5000;
        return;
    }
    const records::Can can = records::ask();
    if (can == records::Can::soon) return;
    if (!b.planned) {
        garages::View save;
        if (!garages::read(base, save)) return;
        for (int g = 0; g < kLots; g++)
            if (b.tried[g] && l.owns(g) && !save.garage(kAll[g].item) && now < b.until) return;
        b.from.garages = save.garages;
        for (const lost::Thing& t : g_follow.list().things) {
            const car_looks::Entry* e = t.missing ? entryOf(base, t) : nullptr;
            if (!e) continue;
            garages::Car c;
            c.key = t.model, c.number = t.number, c.name = garages::nameOf(t.model);
            if (save.garage(t.place)) c.garage = t.place, c.space = t.space;  // else it goes where there is room
            b.from.cars.push_back(c), b.looks.push_back(e->look);
        }
        b.plan = garages::restore(save, b.from), b.noSpace = b.plan.noSpace, b.planned = true;
    }
    if (can == records::Can::no) b.failed += static_cast<int>(b.plan.cars.size() - b.next), b.next = b.plan.cars.size();
    if (b.next < b.plan.cars.size()) {
        const garages::Restore::One one = b.plan.cars[b.next++];
        const garages::Car c = b.from.cars[one.car];
        const car_file::Look how = b.looks[one.car];
        say("Bringing back car " + std::to_string(b.next) + " of " + std::to_string(b.plan.cars.size()) + "...");
        const bool ok = garages::bring(base, c, how, one.to);
        game::logf("%08X (%08X) %s space %d of %08X", c.key, c.number, ok ? "is back, in" : "could not be brought back to", one.to.space + 1, one.to.garage);
        (ok ? b.cars : b.failed)++;
        return;
    }
    std::vector<uint32_t> at;
    for (const garages::Restore::One& one : b.plan.cars)
        if (std::find(at.begin(), at.end(), one.to.garage) == at.end()) at.push_back(one.to.garage);
    for (const uint32_t garage : at) property::carsChanged(garage);
    say(lost_texts::done(b.cars, b.lots, b.noSpace, b.failed));
    game::logf("%s", g_said.c_str());
    g_bring = {}, g_next = 0;
}

}  // namespace

void start() {
    if (!saves::api()) return game::logf("no list of the cars is kept: this VISE has no data of mods in saves");
    sync();
}

void disk() {
    if (!g_isRead) {
        std::string text;
        FILE* f = nullptr;
        const std::wstring file = settings::folder() + kFile;
        const bool there = !_wfopen_s(&f, file.c_str(), L"rb") && f;
        if (there) {
            char b[4096];
            for (size_t n; (n = fread(b, 1, sizeof(b), f)) > 0 && text.size() < 64u << 20;) text.append(b, n);
            fclose(f);
        }
        std::vector<car_looks::Entry> all;
        const bool good = !there || car_looks::read(text, all);
        if (!good) MoveFileExW(file.c_str(), (file + L".before").c_str(), MOVEFILE_REPLACE_EXISTING);
        if (there) game::logf(good ? "the looks of %d cars are in the file" : "the file with the cars' looks is damaged: it is set aside, and a new one is begun", static_cast<int>(all.size()));
        AcquireSRWLockExclusive(&g_lock);
        g_read = std::move(all);
        ReleaseSRWLockExclusive(&g_lock);
        g_isRead = true;
    }
    static ULONGLONG next = 0;
    const ULONGLONG now = GetTickCount64();
    if (!g_toWrite || now < next) return;
    next = now + 2000;
    AcquireSRWLockExclusive(&g_lock);
    const std::string text = g_write;
    g_toWrite = false;
    ReleaseSRWLockExclusive(&g_lock);
    const std::wstring file = settings::folder() + kFile, fresh = file + L".new";
    FILE* f = nullptr;
    bool ok = !_wfopen_s(&f, fresh.c_str(), L"wb") && f;
    if (ok) ok = fwrite(text.data(), 1, text.size(), f) == text.size(), ok = !fclose(f) && ok;
    if (ok && MoveFileExW(fresh.c_str(), file.c_str(), MOVEFILE_REPLACE_EXISTING)) return;
    static bool told = false;
    if (!told) told = true, game::logf("the cars' looks could not be written to their file");
}

void saveLoaded() { g_next = 0, g_bring = {}, g_was.clear(), g_missing = {}, g_said.clear(), g_news = true, g_tell = false, g_seesFrom = 0; }

void frame(uint8_t* base, const Lots& l) {
    if (!g_isRead) return;
    if (!g_taken) {
        AcquireSRWLockExclusive(&g_lock);
        g_looks = std::move(g_read);
        ReleaseSRWLockExclusive(&g_lock);
        g_taken = true;
    }
    if (g_bring.on) return bringNext(base, l);
    const ULONGLONG now = GetTickCount64();
    if (now < g_next || l.home <= 0) return;  // before the first home with a lot there is nothing a save could lose by the mod
    g_next = now + 500;
    lost::Seen s;
    if (!sync() || !look(base, l, s)) return;
    if (g_follow.see(now, s) == lost::Follow::Say::missing) g_tell = true;
    count(base);
    if (g_tell && !g_missing.any()) g_tell = false;
    if (g_tell && sees(now)) {
        const std::string t = lost_texts::message(g_missing);
        g_tell = false, game::logf("%s", t.c_str()), host::notify(t.c_str());
    }
    store();
}

bool news() { return std::exchange(g_news, false); }
const lost_texts::Count& missing() { return g_missing; }
bool bringing() { return g_bring.on; }
std::string said() { return std::exchange(g_said, {}); }
void bring() {
    if (g_bring.on || !g_missing.can()) return;
    game::logf("%s", lost_texts::label(g_missing).c_str());
    g_bring = {}, g_bring.on = true, say("Bringing them back...");
}
void forget() {
    if (g_bring.on || !g_missing.any()) return;
    g_follow.forget(), g_missing = {}, g_next = 0, say("They are forgotten.");
    game::logf("the missing cars and lots are forgotten");
}

}  // namespace lost_cars
