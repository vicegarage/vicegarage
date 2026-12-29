// What the player reads about cars and lots that a save lost. Whole sentences, so that they can be translated (words.h); get: words::get, or english for the log.
#pragma once
#include <string>
#include <vector>

#include "words.h"

namespace lost_texts {

using Get = const char* (*)(const char*);
inline const char* english(const char* text) { return text; }

struct Count {
    int cars = 0, lots = 0;          // that can be brought back
    int unknown = 0;                 // cars whose look is not known, or that this game does not have
    std::vector<std::string> names;  // of the lots, then of the cars
    bool any() const { return cars || lots || unknown; }
    bool can() const { return cars || lots; }
    bool operator==(const Count& o) const { return cars == o.cars && lots == o.lots && unknown == o.unknown && names == o.names; }
};

inline std::string counted(int n, const char* one, const char* more, Get get) { return n == 1 ? get(one) : words::filled(get(more), {{"count", words::Number(n)}}); }
inline std::string cars(int n, Get get = words::get) { return counted(n, EN("1 car"), EN("{count} cars"), get); }
inline std::string both(int cars, int lots, Get get) {
    const std::string c = lost_texts::cars(cars, get), l = counted(lots, EN("1 lot"), EN("{count} lots"), get);
    return !lots ? c : !cars ? l : words::filled(get(EN("{cars} and {lots}")), {{"cars", c.c_str()}, {"lots", l.c_str()}});
}
inline std::string with(const char* text, const std::string& what) { return words::filled(text, {{"what", what.c_str()}}); }
inline std::string message(const Count& c, Get get = words::get) {
    const int cars = c.cars + c.unknown, all = cars + c.lots;
    const std::string s = with(all == 1 ? get(EN("{what} is missing from this save.")) : get(EN("{what} are missing from this save.")), both(cars, c.lots, get));
    return !c.can() ? s : s + " " + (all == 1 ? get(EN("The Cars tab of the ViceGarage app can bring it back.")) : get(EN("The Cars tab of the ViceGarage app can bring them back.")));
}
inline std::string label(const Count& c, Get get = words::get) {
    if (!c.can()) return counted(c.unknown, EN("1 car is missing"), EN("{count} cars are missing"), get);
    return with(get(EN("Bring back {what}")), c.cars && c.lots ? both(c.cars, c.lots, get) : c.lots ? counted(c.lots, EN("1 missing lot"), EN("{count} missing lots"), get) : counted(c.cars, EN("1 missing car"), EN("{count} missing cars"), get));
}
// The app has room for about 90 letters under its list.
inline std::string note(const Count& c, Get get = words::get) {
    if (!c.can()) return c.unknown == 1 ? get(EN("It can't be brought back: its look is not known.")) : c.unknown ? get(EN("They can't be brought back: their look is not known.")) : "";
    const std::string cannot = c.unknown ? " " + words::filled(get(EN("{count} can't be: look not known.")), {{"count", words::Number(c.unknown)}}) : "";
    // the first names, and how many more there are
    const auto list = [&](const std::string& some, size_t from) {
        return from < c.names.size() ? words::filled(get(EN("{list} and {count} more")), {{"list", some.c_str()}, {"count", words::Number(static_cast<long long>(c.names.size() - from))}}) : some;
    };
    std::string s;
    size_t n = 0;
    for (; n < c.names.size(); n++) {
        const std::string more = s + (n ? ", " : "") + c.names[n];
        if (n && list(more, n + 1).size() + 1 + cannot.size() > 90) break;
        s = more;
    }
    return (s.empty() ? "" : words::filled(get(EN("{list}.")), {{"list", list(s, n).c_str()}})) + cannot;
}
inline std::string ask(const Count& c, Get get = words::get) {
    std::string s = with(get(EN("Bring back {what}?")), both(c.cars, c.lots, get));
    if (c.cars) s += std::string(" ") + (c.cars == 1 ? get(EN("It gets its old space if that is free.")) : get(EN("They get their old spaces where those are free.")));
    return s + " " + get(EN("It costs nothing."));
}
inline std::string forget(const Count& c, Get get = words::get) {
    const int cars = c.cars + c.unknown, all = cars + c.lots;
    if (all == 1) return cars ? get(EN("Forget this car? It can't be brought back after that.")) : get(EN("Forget this lot? It can't be brought back after that."));
    return with(get(EN("Forget these {what}? They can't be brought back after that.")), both(cars, c.lots, get));
}
inline std::string done(int cars, int lots, int noSpace, int failed, Get get = words::get) {
    std::string s;
    const auto add = [&](const std::string& t) { s += (s.empty() ? "" : " ") + t; };
    if (cars || lots) add(with(cars + lots == 1 ? get(EN("{what} is back.")) : get(EN("{what} are back.")), both(cars, lots, get)));
    if (noSpace) add(counted(noSpace, EN("1 car has no free space: make room, then ask again."), EN("{count} cars have no free space: make room, then ask again."), get));
    if (failed) add(counted(failed, EN("1 car could not be brought back."), EN("{count} cars could not be brought back."), get));
    return s.empty() ? get(EN("Nothing could be brought back.")) : s;
}

}  // namespace lost_texts
