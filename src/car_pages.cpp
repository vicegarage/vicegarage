#include "car_pages.h"

#include <algorithm>
#include <cstdio>
#include <cstring>

#include "words.h"

namespace car_pages {
namespace {

using family::Row;
using garages::Car;
using garages::Garage;
using garages::Spot;
using garages::View;

using words::fill;
using N = words::Number;
Row& blank(Row& r) {
    r = Row{};
    r.size = sizeof(Row);
    return r;
}
std::string cars(int n) { return n == 1 ? TR("1 car") : words::filled(TR("{count} cars"), {{"count", N(n)}}); }
int movable(const View& v) { return static_cast<int>(std::count_if(v.cars.begin(), v.cars.end(), [](const Car& c) { return !c.story; })); }

// The cars the player could give a space: the game keeps them, but in no garage.
std::vector<int> without(const View& v) {
    std::vector<int> r;
    for (size_t i = 0; i < v.cars.size(); i++)
        if (v.cars[i].loose && !v.cars[i].story) r.push_back(static_cast<int>(i));
    return r;
}
const char* withoutName() { return TR("Not in a garage"); }

// Where that car could have its space reserved, or has: in one of the mod's lots, where it stands now. A reserved one that is out is not on any page.
Spot reservable(const View& v, uint32_t number) {
    const int c = v.byNumber(number);
    const Garage* g = c < 0 || v.cars[c].story ? nullptr : v.garage(v.cars[c].garage);
    return g && g->lot && v.cars[c].space >= 0 ? Spot{v.cars[c].garage, v.cars[c].space} : Spot{};
}
void reserveRow(Row& r, const View& v, uint32_t number) {
    const Spot at = reservable(v, number);
    const bool is = v.reservation(at) != nullptr;
    fill(r.label, is ? TR("Stop reserving space {number}") : TR("Reserve space {number} for it"), {{"number", N(at.space + 1)}});
    fill(r.note, is ? TR("The space is kept for this car until you sell it.") : TR("No other car is put there, also while this one is out. Ends when you sell it."));
    r.does = family::kCanSelect, fill(r.select, is ? TR("stop") : TR("reserve"));
}

// "A, B and 3 more", as many as there is room for.
std::string names(const std::vector<std::string>& all, size_t room) {
    std::string r;
    for (size_t i = 0; i < all.size(); i++) {
        if (r.size() + all[i].size() + 2 > room) return words::filled(TR("{list} and {count} more"), {{"list", r.c_str()}, {"count", N(static_cast<long long>(all.size() - i))}});
        r += (i ? ", " : "") + all[i];
    }
    return r;
}

void backupRow(Row& r, const View& v, const Backup& b) {
    const int now = movable(v);
    fill(r.label, TR("Back up cars"));
    fill(r.state, "{when}", {{"when", b.when.empty() ? TR("No backup yet") : b.when.c_str()}});
    if (!now) return fill(r.note, TR("This save has no cars to back up."));
    r.does = family::kCanSelect;
    fill(r.select, TR("back up"));
    fill(r.note, TR("Writes your cars to a file: paint, parts, plate and space. For this save and your others."));
    if (!b.when.empty() && b.wrong.empty()) fill(r.ask, TR("Replace the backup? It has {cars} from {date}. This save has {now}."), {{"cars", cars(b.cars).c_str()}, {"date", b.when.c_str()}, {"now", cars(now).c_str()}});
}
void restoreRow(Row& r, const Backup& b) {
    const garages::Restore& w = b.restore;
    fill(r.label, TR("Restore cars"));
    if (b.when.empty() && b.wrong.empty()) return fill(r.note, TR("There is no backup yet."));
    if (!b.wrong.empty()) return fill(r.note, TR("The backup can't be used: {why}."), {{"why", words::get(b.wrong.c_str())}});  // car_file.cpp has the reasons
    const int n = static_cast<int>(w.cars.size());
    if (b.cars == 1) fill(r.state, TR("1 car in the backup"));
    else fill(r.state, TR("{count} cars in the backup"), {{"count", N(b.cars)}});
    if (!w.missing.empty()) return fill(r.note, TR("You need the garages your cars were in. Missing: {garages}."), {{"garages", names(w.missing, 110).c_str()}});
    if (w.noSpace == 1) return fill(r.note, TR("You need 1 more free space in your garages."));
    if (w.noSpace) return fill(r.note, TR("You need {count} more free spaces in your garages."), {{"count", N(w.noSpace)}});
    if (!n) return fill(r.note, TR("All cars of the backup are in this save."));
    r.does = family::kCanSelect;
    fill(r.select, TR("restore"));
    fill(r.note, TR("Brings back the cars this save doesn't have. The others stay as they are."));
    if (n == 1) fill(r.ask, TR("Bring back 1 car? This save doesn't have it. Your other cars stay as they are."));
    else fill(r.ask, TR("Bring back {count} cars? This save doesn't have them. Your other cars stay as they are."), {{"count", N(n)}});
}

int lostRows(const Lost& l, Row* out) {
    if (!l.earlier.empty()) {
        Row& e = blank(out[l.own()]);
        fill(e.label, TR("Bring back lost cars"));
        if (l.earlier.size() == 1) fill(e.state, TR("1 list to pick from"));
        else fill(e.state, TR("{count} lists to pick from"), {{"count", N(static_cast<long long>(l.earlier.size()))}});
        fill(e.note, TR("Pick a time when they were all there. Only cars you don't have come back."));
        e.does = family::kCanSelect | family::kOpens, fill(e.select, TR("open"));
    }
    if (!l.own()) return l.rows();
    Row& r = blank(out[0]);
    fill(r.label, "{text}", {{"text", l.label.c_str()}}), fill(r.note, "{text}", {{"text", l.note.c_str()}});
    if (!l.ask.empty()) r.does = family::kCanSelect, fill(r.select, TR("bring them back")), fill(r.ask, "{text}", {{"text", l.ask.c_str()}});
    if (l.own() == 1) return l.rows();
    Row& f = blank(out[1]);
    fill(f.label, TR("Forget them")), fill(f.note, TR("For cars and lots you don't want back."));
    f.does = family::kCanSelect, fill(f.select, TR("forget them")), fill(f.ask, "{text}", {{"text", l.forget.c_str()}});
    return l.rows();
}

}  // namespace

std::string Pages::title(const View& v) const {
    const Garage* g = v.garage(where_ == Where::toSpace ? to_ : garage_);
    const int c = v.byNumber(number_);
    switch (where_) {
        case Where::garages: return "";
        case Where::earlier: return TR("Lost cars");
        case Where::toGarage: return c < 0 ? "" : words::filled(TR("Move the {car}"), {{"car", v.cars[c].name.c_str()}});
        default: return where_ == Where::spaces && garage_ == kNone ? withoutName() : g ? g->name : "";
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
            fill(r.label, "{name}", {{"name", g.name.c_str()}});
            if (g.spaces == 1) fill(r.state, TR("{taken} of 1 space taken"), {{"taken", N(v.taken(g.item))}});
            else fill(r.state, TR("{taken} of {count} spaces taken"), {{"taken", N(v.taken(g.item))}, {"count", N(g.spaces)}});
            r.does = family::kCanSelect | family::kOpens;
            fill(r.select, TR("open"));
        }
        if (const int loose = static_cast<int>(without(v).size()); loose && where_ == Where::garages) {
            Row& r = blank(out[n++]);
            fill(r.label, withoutName());
            fill(r.state, "{cars}", {{"cars", cars(loose).c_str()}});
            r.does = family::kCanSelect | family::kOpens;
            fill(r.select, TR("open"));
        }
        if (where_ == Where::garages && n + 2 <= room) backupRow(blank(out[n]), v, b), restoreRow(blank(out[n + 1]), b), n += 2;
        return n;
    }
    if (where_ == Where::earlier) {
        for (const Lost::Earlier& e : b.lost.earlier) {
            if (n == room) break;
            Row& r = blank(out[n++]);
            fill(r.label, "{text}", {{"text", e.when.c_str()}}), fill(r.state, "{text}", {{"text", e.what.c_str()}}), fill(r.note, "{text}", {{"text", e.note.c_str()}});
            if (!e.ask.empty()) r.does = family::kCanSelect, fill(r.select, TR("bring them back")), fill(r.ask, "{text}", {{"text", e.ask.c_str()}});
        }
        return n;
    }
    const bool to = where_ == Where::toSpace;
    if (!to && garage_ == kNone) {
        for (const int c : without(v)) {
            if (n == room) break;
            Row& r = blank(out[n++]);
            fill(r.label, "{name}", {{"name", v.cars[c].name.c_str()}}), fill(r.value, "{plate}", {{"plate", v.cars[c].plate.c_str()}});
            r.does = family::kCanSelect | family::kOpens;
            fill(r.select, TR("open"));
        }
        return n;
    }
    const Garage* g = v.garage(to ? to_ : garage_);
    const int mine = v.byNumber(number_);
    for (int i = 0; g && i < g->spaces && n < room; i++) {
        Row& r = blank(out[n++]);
        const int c = v.carAt(g->item, i);
        const char* none = v.usable({g->item, i}) ? TR("Empty") : v.other({g->item, i}) ? TR("Taken") : TR("Not available");
        const garages::Reserved* kept = v.reservation({g->item, i});
        fill(r.label, "{number}  {name}", {{"number", N(i + 1)}, {"name", c < 0 ? kept ? TR("Reserved") : none : v.cars[c].name.c_str()}});
        if (kept && c < 0 && v.byNumber(kept->number) >= 0) fill(r.state, TR("For your {car}"), {{"car", v.cars[v.byNumber(kept->number)].name.c_str()}});
        else if (kept && c >= 0) fill(r.state, TR("Reserved"));
        if (c >= 0) fill(r.value, "{plate}", {{"plate", v.cars[c].plate.c_str()}});
        if (c >= 0 && v.cars[c].story) {
            fill(r.value, TR("Stays")), fill(r.note, TR("The story keeps this car here."));
        } else if (!to && c >= 0) {
            r.does = family::kCanSelect | family::kOpens;
            fill(r.select, TR("open"));
        } else if (to && c == mine && c >= 0) {
            fill(r.value, TR("Here now"));
        } else if (to && !garages::move(v, number_, {g->item, i}).empty()) {
            r.does = family::kCanSelect;
            fill(r.select, c < 0 ? TR("move it here") : TR("swap them"));
            const Car& m = v.cars[mine];
            const Garage* from = v.garage(m.garage);
            if (c >= 0) fill(r.ask, TR("Swap with the {car}? It goes to space {space} at {garage}."), {{"car", v.cars[c].name.c_str()}, {"space", N(m.space + 1)}, {"garage", from ? from->name.c_str() : TR("its garage")}});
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
