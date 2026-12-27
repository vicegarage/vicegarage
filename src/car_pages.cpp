#include "car_pages.h"

#include <algorithm>
#include <cstdio>
#include <cstring>

namespace car_pages {
namespace {

using family::Row;
using garages::Car;
using garages::Garage;
using garages::Spot;
using garages::View;

template <size_t N, class... A> void put(char (&to)[N], const char* format, A... a) { snprintf(to, N, format, a...); }
Row& blank(Row& r) {
    r = Row{};
    r.size = sizeof(Row);
    return r;
}
const char* s(int n) { return n == 1 ? "" : "s"; }
int movable(const View& v) { return static_cast<int>(std::count_if(v.cars.begin(), v.cars.end(), [](const Car& c) { return !c.story; })); }

// The cars the player could give a space: the game keeps them, but in no garage.
std::vector<int> without(const View& v) {
    std::vector<int> r;
    for (size_t i = 0; i < v.cars.size(); i++)
        if (v.cars[i].loose && !v.cars[i].story) r.push_back(static_cast<int>(i));
    return r;
}
constexpr char kWithout[] = "Not in a garage";

// Where that car could have its space reserved, or has: in one of the mod's lots, where it stands now. A reserved one that is out is not on any page.
Spot reservable(const View& v, uint32_t number) {
    const int c = v.byNumber(number);
    const Garage* g = c < 0 || v.cars[c].story ? nullptr : v.garage(v.cars[c].garage);
    return g && g->lot && v.cars[c].space >= 0 ? Spot{v.cars[c].garage, v.cars[c].space} : Spot{};
}
void reserveRow(Row& r, const View& v, uint32_t number) {
    const Spot at = reservable(v, number);
    const bool is = v.reservation(at) != nullptr;
    put(r.label, is ? "Stop reserving space %d" : "Reserve space %d for it", at.space + 1);
    put(r.note, is ? "The space is kept for this car until you sell it." : "No other car is put there, also while this one is out. Ends when you sell it.");
    r.does = family::kCanSelect, put(r.select, is ? "stop" : "reserve");
}

// "A, B and 3 more", as many as there is room for.
std::string names(const std::vector<std::string>& all, size_t room) {
    std::string r;
    for (size_t i = 0; i < all.size(); i++) {
        if (r.size() + all[i].size() + 2 > room) return r + " and " + std::to_string(all.size() - i) + " more";
        r += (i ? ", " : "") + all[i];
    }
    return r;
}

void backupRow(Row& r, const View& v, const Backup& b) {
    const int now = movable(v);
    put(r.label, "Back up cars");
    put(r.state, "%s", b.when.empty() ? "No backup yet" : b.when.c_str());
    if (!now) return put(r.note, "This save has no cars to back up.");
    r.does = family::kCanSelect;
    put(r.select, "back up");
    put(r.note, "Writes your cars to a file: paint, parts, plate and space. For this save and your others.");
    if (!b.when.empty() && b.wrong.empty()) put(r.ask, "Replace the backup? It has %d car%s from %s. This save has %d car%s.", b.cars, s(b.cars), b.when.c_str(), now, s(now));
}
void restoreRow(Row& r, const Backup& b) {
    const garages::Restore& w = b.restore;
    put(r.label, "Restore cars");
    if (b.when.empty() && b.wrong.empty()) return put(r.note, "There is no backup yet.");
    if (!b.wrong.empty()) return put(r.note, "The backup can't be used: %s.", b.wrong.c_str());
    const int n = static_cast<int>(w.cars.size());
    put(r.state, "%d car%s in the backup", b.cars, s(b.cars));
    if (!w.missing.empty()) return put(r.note, "You need the garages your cars were in. Missing: %s.", names(w.missing, 110).c_str());
    if (w.noSpace) return put(r.note, "You need %d more free space%s in your garages.", w.noSpace, s(w.noSpace));
    if (!n) return put(r.note, "All cars of the backup are in this save.");
    r.does = family::kCanSelect;
    put(r.select, "restore");
    put(r.note, "Brings back the cars this save doesn't have. The others stay as they are.");
    put(r.ask, "Bring back %d car%s? This save doesn't have %s. Your other cars stay as they are.", n, s(n), n == 1 ? "it" : "them");
}

int lostRows(const Lost& l, Row* out) {
    if (!l.earlier.empty()) {
        Row& e = blank(out[l.own()]);
        put(e.label, "Bring back lost cars"), put(e.state, "%d list%s to pick from", static_cast<int>(l.earlier.size()), s(static_cast<int>(l.earlier.size())));
        put(e.note, "Pick a time when they were all there. Only cars you don't have come back.");
        e.does = family::kCanSelect | family::kOpens, put(e.select, "open");
    }
    if (!l.own()) return l.rows();
    Row& r = blank(out[0]);
    put(r.label, "%s", l.label.c_str()), put(r.note, "%s", l.note.c_str());
    if (!l.ask.empty()) r.does = family::kCanSelect, put(r.select, "bring them back"), put(r.ask, "%s", l.ask.c_str());
    if (l.own() == 1) return l.rows();
    Row& f = blank(out[1]);
    put(f.label, "Forget them"), put(f.note, "For cars and lots you don't want back.");
    f.does = family::kCanSelect, put(f.select, "forget them"), put(f.ask, "%s", l.forget.c_str());
    return l.rows();
}

}  // namespace

std::string Pages::title(const View& v) const {
    const Garage* g = v.garage(where_ == Where::toSpace ? to_ : garage_);
    const int c = v.byNumber(number_);
    switch (where_) {
        case Where::garages: return "";
        case Where::earlier: return "Lost cars";
        case Where::toGarage: return c < 0 ? "" : "Move the " + v.cars[c].name;
        default: return where_ == Where::spaces && garage_ == kNone ? kWithout : g ? g->name : "";
    }
}

int Pages::rows(const View& v, const Backup& b, Row* out, int room) const {
    int n = 0;
    if (where_ == Where::garages && room > 4) n = lostRows(b.lost, out);
    if (where_ == Where::toGarage && room > 4 && reservable(v, number_)) reserveRow(blank(out[n++]), v, number_);
    if (where_ == Where::garages || where_ == Where::toGarage) {
        for (const Garage& g : v.garages) {
            if (n + 3 >= room) break;
            Row& r = blank(out[n++]);
            put(r.label, "%s", g.name.c_str());
            put(r.state, "%d of %d space%s taken", v.taken(g.item), g.spaces, s(g.spaces));
            r.does = family::kCanSelect | family::kOpens;
            put(r.select, "open");
        }
        if (const int loose = static_cast<int>(without(v).size()); loose && where_ == Where::garages) {
            Row& r = blank(out[n++]);
            put(r.label, "%s", kWithout);
            put(r.state, "%d car%s", loose, s(loose));
            r.does = family::kCanSelect | family::kOpens;
            put(r.select, "open");
        }
        if (where_ == Where::garages && n + 2 <= room) backupRow(blank(out[n]), v, b), restoreRow(blank(out[n + 1]), b), n += 2;
        return n;
    }
    if (where_ == Where::earlier) {
        for (const Lost::Earlier& e : b.lost.earlier) {
            if (n == room) break;
            Row& r = blank(out[n++]);
            put(r.label, "%s", e.when.c_str()), put(r.state, "%s", e.what.c_str()), put(r.note, "%s", e.note.c_str());
            if (!e.ask.empty()) r.does = family::kCanSelect, put(r.select, "bring them back"), put(r.ask, "%s", e.ask.c_str());
        }
        return n;
    }
    const bool to = where_ == Where::toSpace;
    if (!to && garage_ == kNone) {
        for (const int c : without(v)) {
            if (n == room) break;
            Row& r = blank(out[n++]);
            put(r.label, "%s", v.cars[c].name.c_str()), put(r.value, "%s", v.cars[c].plate.c_str());
            r.does = family::kCanSelect | family::kOpens;
            put(r.select, "open");
        }
        return n;
    }
    const Garage* g = v.garage(to ? to_ : garage_);
    const int mine = v.byNumber(number_);
    for (int i = 0; g && i < g->spaces && n < room; i++) {
        Row& r = blank(out[n++]);
        const int c = v.carAt(g->item, i);
        const char* none = v.usable({g->item, i}) ? "Empty" : v.other({g->item, i}) ? "Taken" : "Not available";
        const garages::Reserved* kept = v.reservation({g->item, i});
        put(r.label, "%d  %s", i + 1, c < 0 ? kept ? "Reserved" : none : v.cars[c].name.c_str());
        if (kept && c < 0 && v.byNumber(kept->number) >= 0) put(r.state, "For your %s", v.cars[v.byNumber(kept->number)].name.c_str());
        else if (kept && c >= 0) put(r.state, "Reserved");
        if (c >= 0) put(r.value, "%s", v.cars[c].plate.c_str());
        if (c >= 0 && v.cars[c].story) {
            put(r.value, "Stays"), put(r.note, "The story keeps this car here.");
        } else if (!to && c >= 0) {
            r.does = family::kCanSelect | family::kOpens;
            put(r.select, "open");
        } else if (to && c == mine && c >= 0) {
            put(r.value, "Here now");
        } else if (to && !garages::move(v, number_, {g->item, i}).empty()) {
            r.does = family::kCanSelect;
            put(r.select, c < 0 ? "move it here" : "swap them");
            const Car& m = v.cars[mine];
            const Garage* from = v.garage(m.garage);
            if (c >= 0) put(r.ask, "Swap with the %s? It goes to space %d at %s.", v.cars[c].name.c_str(), m.space + 1, from ? from->name.c_str() : "its garage");
        }
    }
    return n;
}

void Pages::home() { go(Where::garages, 0); }
void Pages::show(Spot to) { garage_ = to.garage, go(Where::spaces, to.space); }

void Pages::check(const View& v) {
    if ((where_ == Where::toGarage || where_ == Where::toSpace) && (v.byNumber(number_) < 0 || (v.cars[v.byNumber(number_)].space < 0 && !v.cars[v.byNumber(number_)].loose) || (where_ == Where::toSpace && !v.garage(to_)))) go(Where::spaces, 0);
    if (where_ == Where::spaces && (garage_ == kNone ? without(v).empty() : !v.garage(garage_))) home();
}

Do Pages::press(const View& v, const Backup& b, int row, int key, bool busy) {
    const auto indexOf = [&](uint32_t item) {
        for (size_t i = 0; i < v.garages.size(); i++)
            if (v.garages[i].item == item) return static_cast<int>(i);
        return item == kNone ? static_cast<int>(v.garages.size()) : 0;
    };
    const int garages = static_cast<int>(v.garages.size()), rest = garages + !without(v).empty(), lost = b.lost.rows();
    if (key == family::kOpen) return home(), Do{};
    if (key == family::kBack) {
        const int c = v.byNumber(number_);
        if (where_ == Where::spaces) go(Where::garages, lost + indexOf(garage_));
        else if (where_ == Where::earlier) go(Where::garages, b.lost.own());
        else if (where_ == Where::toGarage) go(Where::spaces, c < 0 || v.cars[c].space < 0 ? 0 : v.cars[c].space);
        else if (where_ == Where::toSpace) go(Where::toGarage, !!reservable(v, number_) + indexOf(to_));
        return {};
    }
    if (key != family::kSelect || busy || row < 0) return {};
    switch (where_) {
        case Where::garages:
            if (row < b.lost.own()) return {row ? Do::forgetLost : b.lost.ask.empty() ? Do::nothing : Do::bringLost};
            if (row < lost) return go(Where::earlier, 0), Do{};
            row -= lost;
            if (row < garages) garage_ = v.garages[row].item, go(Where::spaces, 0);
            else if (row < rest) garage_ = kNone, go(Where::spaces, 0);
            else if (row == rest && movable(v)) return {Do::backup};
            else if (row == rest + 1 && b.wrong.empty() && b.restore.possible()) return {Do::restore};
            return {};
        case Where::earlier:
            if (row >= static_cast<int>(b.lost.earlier.size()) || b.lost.earlier[row].ask.empty()) return {};
            home();
            return {Do::bringEarlier, static_cast<uint32_t>(row)};
        case Where::spaces: {
            const std::vector<int> loose = without(v);
            const int c = garage_ != kNone ? v.carAt(garage_, row) : row < static_cast<int>(loose.size()) ? loose[row] : -1;
            if (c >= 0 && !v.cars[c].story) number_ = v.cars[c].number, go(Where::toGarage, garage_ == kNone ? 0 : !!reservable(v, number_) + indexOf(garage_));
            return {};
        }
        case Where::toGarage:
            if (const Spot at = reservable(v, number_)) {
                if (!row) return {v.reservation(at) ? Do::release : Do::reserve, number_, at};
                row--;
            }
            if (row < garages) {
                to_ = v.garages[row].item;
                const int c = v.byNumber(number_), free = v.firstFree(to_);
                go(Where::toSpace, c >= 0 && v.cars[c].garage == to_ ? v.cars[c].space : free < 0 ? 0 : free);
            }
            return {};
        default:
            if (garages::move(v, number_, {to_, row}).empty()) return {};
            return {Do::move, number_, {to_, row}};
    }
}

}  // namespace car_pages
