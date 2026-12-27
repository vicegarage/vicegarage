#include "cars.h"

#include <windows.h>

#include <atomic>
#include <cstdio>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

#include "calls.h"
#include "car_file.h"
#include "car_pages.h"
#include "family.h"
#include "game.h"
#include "garages.h"
#include "looks.h"
#include "lost_cars.h"
#include "property.h"
#include "records.h"
#include "reserved.h"
#include "settings.h"
#include "words.h"

namespace cars {
namespace {

using car_pages::Do;
using garages::Car;
using garages::Spot;
using garages::View;

constexpr wchar_t kFile[] = L"\\ViceGarage cars.txt", kBefore[] = L"\\ViceGarage cars (before).txt", kFresh[] = L"\\ViceGarage cars.new";
constexpr uint32_t kNumber = 0x45EEBD7D;  // what the game writes on a registered vehicle: the number of its item

// What the script and the thread for the disk hand each other.
SRWLOCK g_lock = SRWLOCK_INIT;
struct Disk {
    std::string write;     // to be written
    bool read = true;      // to be read, also after writing
    bool done = false;     // file, wrong and failed are new
    bool failed = false;   // it could not be written
    car_file::File file;
    std::string wrong;     // why the file can't be used
} g_disk;
std::atomic<bool> g_work{true}, g_news{false};  // something for the disk to do; something read since the script last looked

struct Press { int row, key; };
std::vector<Press> g_presses;  // from the app; all on the game's script thread
struct {
    View view;
    car_file::File file;
    car_pages::Backup backup;
    car_pages::Pages pages;
    Do doing;
    size_t next = 0;  // which car of a restore is next
    int brought = 0;
    garages::Restore plan;
    bool writing = false;
} g;

int32_t rows(family::Row* out, int32_t room) { return g.pages.rows(g.view, g.backup, out, room); }
void press(int32_t row, int32_t key) {
    if (!g.doing.what && !g.writing && g_presses.size() < 16) g_presses.push_back({row, key});
}
family::Section g_section{sizeof(family::Section), -1, "ViceGarageCars", "", rows, press};

void say(const std::string& what) { snprintf(g_section.said, sizeof(g_section.said), "%s", what.c_str()); }
void show() {
    g_section.page = g.pages.page(), g_section.focus = g.pages.focus();
    snprintf(g_section.title, sizeof(g_section.title), "%s", g.pages.title(g.view).c_str());
    family::changed(&g_section);
}
void look(uint8_t* base) {
    const lost_texts::Count& c = lost_cars::missing();
    car_pages::Lost& l = g.backup.lost = {};
    if (lost_cars::bringing()) l.label = TR("Bringing them back..."), l.note = TR("One moment.");
    else if (c.any()) l.label = lost_texts::label(c), l.note = lost_texts::note(c), l.ask = c.can() ? lost_texts::ask(c) : "", l.forget = lost_texts::forget(c);
    if (!lost_cars::bringing())
        for (const lost_cars::Earlier& e : lost_cars::earlier()) l.earlier.push_back({e.when, e.what, lost_texts::note(e.missing), e.missing.can() ? lost_texts::ask(e.missing) : ""});
    garages::read(base, g.view);
    g.backup.restore = g.backup.wrong.empty() && !g.file.view.cars.empty() ? garages::restore(g.view, g.file.view) : garages::Restore{};
    g.pages.check(g.view);
}

}  // namespace
bool busy() { return g.doing.what || g.writing; }
bool sitsIn(const std::vector<garages::Step>& steps) {
    const calls::Handle v = calls::vehicleOf(calls::player());
    if (!v || !(host::native(0xCB9B2320262E3240ull, {v.a, v.b, kNumber}) & 0xFF)) return false;  // DECOR_EXIST_ON
    const uint32_t n = static_cast<uint32_t>(host::native(0x889D0264BB249D8Dull, {v.a, v.b, kNumber}));  // DECOR_GET_INT
    for (const garages::Step& s : steps)
        if (s.number == n) return true;
    return false;
}
namespace {
void move(uint8_t* base, const Do& d) {
    const std::vector<garages::Step> steps = garages::move(g.view, d.number, d.to);
    if (steps.empty()) return say(TR("That car is not there any more."));
    if (sitsIn(steps)) return say(TR("Get out of the car first."));
    const View was = g.view;
    const Car car = was.cars[was.byNumber(d.number)];
    if (!garages::carryAll(base, was, steps)) {
        game::logf("%08X could not be moved to space %d of %08X", car.key, d.to.space + 1, d.to.garage);
        return say(TR("The game refused. Nothing was moved."));
    }
    if (was.reservationOf(car.number)) {  // the reservation goes with it, but not to a garage of the game's
        const garages::Garage* to = was.garage(d.to.garage);
        if (to && to->lot) reserved::set(car.number, d.to);
        else reserved::release(car.number);
    }
    game::logf("%08X (%08X) moved from space %d of %08X to space %d of %08X%s", car.key, car.number, car.space + 1, car.garage, d.to.space + 1, d.to.garage, steps.size() > 1 ? ", and the car there to its space" : "");
    const garages::Garage* at = g.view.garage(d.to.garage);
    say(words::filled(steps.size() > 1 ? TR("The {car} swapped to space {space} at {garage}.") : TR("The {car} is in space {space} at {garage}."),
                      {{"car", car.name.c_str()}, {"space", words::Number(d.to.space + 1)}, {"garage", at ? at->name.c_str() : TR("the garage")}}));
    property::carsChanged(d.to.garage);
    if (car.garage != d.to.garage) property::carsChanged(car.garage);
    g.pages.show(d.to);
}
void backUp(uint8_t* base) {
    car_file::File f;
    SYSTEMTIME t;
    GetLocalTime(&t);
    constexpr const char* kMonths[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
    char when[40];
    snprintf(when, sizeof(when), "%d %s %d, %02d:%02d", t.wDay, kMonths[(t.wMonth + 11) % 12], t.wYear, t.wHour, t.wMinute);
    f.when = when, f.view = g.view, f.looks.resize(f.view.cars.size());
    for (size_t i = 0; i < f.looks.size(); i++)
        if (!looks::read(base, f.view.cars[i].look, f.looks[i])) game::logf("%08X can't be backed up: the game has no look for it", f.view.cars[i].key);
    std::string text = car_file::write(f);
    AcquireSRWLockExclusive(&g_lock);
    g_disk.write = std::move(text);
    ReleaseSRWLockExclusive(&g_lock);
    g.writing = true, g_work = true;
}
// One car a frame or so. True when it is over.
bool restoreNext(uint8_t* base) {
    if (g.next < g.plan.cars.size()) {
        const garages::Restore::One& one = g.plan.cars[g.next++];
        const Car& c = g.file.view.cars[one.car];
        const bool ok = garages::bring(base, c, g.file.looks[one.car], one.to);
        g.brought += ok;
        game::logf("%08X (%08X) %s space %d of %08X", c.key, c.number, ok ? "is back, in" : "could not be brought back to", one.to.space + 1, one.to.garage);
        if (g.next < g.plan.cars.size()) return say(words::filled(TR("Bringing back car {number} of {count}..."), {{"number", words::Number(static_cast<long long>(g.next + 1))}, {"count", words::Number(static_cast<long long>(g.plan.cars.size()))}})), false;
    }
    const int left = static_cast<int>(g.plan.cars.size()) - g.brought;
    const std::string back = g.brought == 1 ? TR("1 car is back.") : words::filled(TR("{count} cars are back."), {{"count", words::Number(g.brought)}});
    say(left ? back + " " + words::filled(TR("{count} could not be brought back."), {{"count", words::Number(left)}}) : back);
    for (const garages::Garage& x : g.view.garages)
        for (const garages::Restore::One& one : g.plan.cars)
            if (one.to.garage == x.item) {
                property::carsChanged(x.item);
                break;
            }
    return true;
}

void takeFile() {
    if (g_work) return;  // the disk is at it
    AcquireSRWLockExclusive(&g_lock);
    const bool done = g_disk.done, failed = g_disk.failed;
    g_news = false;
    if (done) g.file = std::move(g_disk.file), g.backup.wrong = g_disk.wrong, g_disk.done = false, g_disk.file = {};
    ReleaseSRWLockExclusive(&g_lock);
    if (!done) return;
    g.backup.when = g.file.when, g.backup.cars = static_cast<int>(g.file.view.cars.size());
    if (g.writing) say(failed ? TR("The file could not be written. Nothing was backed up.") : g.backup.cars == 1 ? TR("1 car is backed up.") : words::filled(TR("{count} cars are backed up."), {{"count", words::Number(g.backup.cars)}})), g.writing = false;
}

std::string slurp(const std::wstring& path) {
    std::string t;
    FILE* f = nullptr;
    if (_wfopen_s(&f, path.c_str(), L"rb") || !f) return t;
    char b[4096];
    for (size_t n; (n = fread(b, 1, sizeof(b), f)) > 0 && t.size() < (16u << 20);) t.append(b, n);
    fclose(f);
    return t;
}

}  // namespace

void join(const char* version) {
    snprintf(g_section.version, sizeof(g_section.version), "%s", version);
    g_section.pages = true;
    family::join(&g_section);
}

void saveLoaded() {
    g.doing = {}, g.view = {}, g.pages.home(), g_presses.clear();
    say("");
}

void disk() {
    if (!g_work) return;
    AcquireSRWLockExclusive(&g_lock);
    const std::string text = std::move(g_disk.write);
    const bool read = g_disk.read || !text.empty();
    g_disk.write.clear(), g_disk.read = false;
    ReleaseSRWLockExclusive(&g_lock);
    const std::wstring folder = settings::folder();
    bool failed = false;
    if (!text.empty()) {  // whole or not at all; the one before stays, once more
        FILE* f = nullptr;
        failed = _wfopen_s(&f, (folder + kFresh).c_str(), L"wb") || !f;
        if (!failed) {
            failed = fwrite(text.data(), 1, text.size(), f) != text.size();
            failed = fclose(f) != 0 || failed || slurp(folder + kFresh) != text;
        }
        if (!failed) {
            MoveFileExW((folder + kFile).c_str(), (folder + kBefore).c_str(), MOVEFILE_REPLACE_EXISTING);
            failed = !MoveFileExW((folder + kFresh).c_str(), (folder + kFile).c_str(), MOVEFILE_REPLACE_EXISTING);
        }
        game::logf(failed ? "the cars could not be written to a file" : "the cars are backed up in %ls", (folder + kFile).c_str());
    }
    if (read) {
        const std::string now = slurp(folder + kFile);
        car_file::File file;
        const char* wrong = now.empty() ? nullptr : car_file::read(now, file);
        if (wrong) game::logf("the file with the backed up cars can't be used: %s", wrong), file = {};
        AcquireSRWLockExclusive(&g_lock);
        g_disk.file = std::move(file), g_disk.wrong = wrong ? wrong : "", g_disk.failed = failed, g_disk.done = true;
        ReleaseSRWLockExclusive(&g_lock);
        g_news = true;
    }
    g_work = false;
}

void tick(uint8_t* base) {
    if (lost_cars::bringing()) g_presses.clear();  // a press while it is done counts for nothing
    if (const bool lost = lost_cars::news(); lost && !g.doing.what && !g.writing) {
        g_presses.clear();  // the rows may be others now than those that were pressed
        if (const std::string how = lost_cars::said(); !how.empty()) say(how);
        look(base), show();
    }
    if (!g.doing.what && !g.writing && reserved::news()) g_presses.clear(), look(base), show();
    if (g_presses.empty() && !g.doing.what && !g.writing && !g_news) return;
    if (g.writing) {
        takeFile();
        if (g.writing) return;
        look(base), show();
        return;
    }
    if (g.doing.what) {
        if (g.doing.what != Do::backup) {
            const records::Can can = records::ask();
            if (can == records::Can::soon) return;
            if (can == records::Can::no) return g.doing = {}, say(TR("The game isn't ready for this. Try again in a moment.")), show();
        }
        if (g.doing.what == Do::restore) {
            if (!restoreNext(base)) return show();
        } else if (g.doing.what == Do::move) {
            move(base, g.doing);
        } else {
            backUp(base);
        }
        g.doing = {};
        look(base), show();
        return;
    }
    takeFile();
    if (g_presses.empty()) return look(base), show();
    const Press p = g_presses.front();
    g_presses.erase(g_presses.begin());
    say("");
    look(base);
    if (p.key == family::kOpen) {  // the player may have put another file there
        AcquireSRWLockExclusive(&g_lock);
        g_disk.read = true;
        ReleaseSRWLockExclusive(&g_lock);
        g_work = true;
    }
    g.doing = g.pages.press(g.view, g.backup, p.row, p.key, false);
    if (g.doing.what == Do::bringLost) return g.doing = {}, lost_cars::bring();
    if (g.doing.what == Do::bringEarlier) {
        const size_t which = g.doing.number;
        g.doing = {}, lost_cars::bringEarlier(which);
        return look(base), show();
    }
    if (g.doing.what == Do::forgetLost) return g.doing = {}, lost_cars::forget();
    if (g.doing.what == Do::reserve || g.doing.what == Do::release) {
        const Do d = std::exchange(g.doing, {});
        const int c = g.view.byNumber(d.number);
        if (d.what == Do::reserve) reserved::set(d.number, d.to);
        else reserved::release(d.number);
        const garages::Garage* at = g.view.garage(d.to.garage);
        if (c >= 0) say(words::filled(d.what == Do::reserve ? TR("Reserved for the {car}: space {space} at {garage}.") : TR("Not reserved any more for the {car}: space {space} at {garage}."),
                                      {{"car", g.view.cars[c].name.c_str()}, {"space", words::Number(d.to.space + 1)}, {"garage", at ? at->name.c_str() : TR("the garage")}}));
        return look(base), show();
    }
    if (g.doing.what == Do::restore) g.plan = g.backup.restore, g.next = 0, g.brought = 0, say(TR("Bringing back your cars..."));
    if (g.doing.what == Do::move) say(TR("Moving..."));
    show();
}

}  // namespace cars
