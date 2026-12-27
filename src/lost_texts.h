// What the player reads about cars and lots that a save lost.
#pragma once
#include <string>
#include <vector>

namespace lost_texts {

struct Count {
    int cars = 0, lots = 0;          // that can be brought back
    int unknown = 0;                 // cars whose look is not known, or that this game does not have
    std::vector<std::string> names;  // of the lots, then of the cars
    bool any() const { return cars || lots || unknown; }
    bool can() const { return cars || lots; }
    bool operator==(const Count& o) const { return cars == o.cars && lots == o.lots && unknown == o.unknown && names == o.names; }
};
inline std::string number(int n, const char* one, const char* more) { return std::to_string(n) + " " + (n == 1 ? one : more); }
inline std::string both(int cars, int lots) {
    const std::string c = number(cars, "car", "cars"), l = number(lots, "lot", "lots");
    return !lots ? c : !cars ? l : c + " and " + l;
}
inline std::string message(const Count& c) {
    const int cars = c.cars + c.unknown, all = cars + c.lots;
    return both(cars, c.lots) + (all == 1 ? " is" : " are") + " missing from this save." + (!c.can() ? "" : std::string(" The Cars tab of the ViceGarage app can bring ") + (all == 1 ? "it" : "them") + " back.");
}
inline std::string label(const Count& c) {
    if (!c.can()) return number(c.unknown, "car is missing", "cars are missing");
    return "Bring back " + (c.cars && c.lots ? both(c.cars, c.lots) : c.lots ? number(c.lots, "missing lot", "missing lots") : number(c.cars, "missing car", "missing cars"));
}
// The app has room for about 90 letters under its list.
inline std::string note(const Count& c) {
    const std::string cannot = !c.unknown ? "" : c.can() ? " " + std::to_string(c.unknown) + " can't be: look not known." : c.unknown == 1 ? "It can't be brought back: its look is not known." : "They can't be brought back: their look is not known.";
    if (!c.can()) return cannot;
    std::string s;
    size_t n = 0;
    const auto rest = [&](size_t from) { return from < c.names.size() ? " and " + std::to_string(c.names.size() - from) + " more" : std::string(); };
    for (; n < c.names.size(); n++) {
        const std::string with = s + (n ? ", " : "") + c.names[n];
        if (n && with.size() + rest(n + 1).size() + 1 + cannot.size() > 90) break;
        s = with;
    }
    return (s.empty() ? "" : s + rest(n) + ".") + cannot;
}
inline std::string ask(const Count& c) {
    return "Bring back " + both(c.cars, c.lots) + "?" + (!c.cars ? "" : c.cars == 1 ? " It gets its old space if that is free." : " They get their old spaces where those are free.") + " It costs nothing.";
}
inline std::string forget(const Count& c) {
    const int cars = c.cars + c.unknown, all = cars + c.lots;
    return std::string("Forget ") + (all == 1 ? cars ? "this car" : "this lot" : "these " + both(cars, c.lots)) + "? " + (all == 1 ? "It" : "They") + " can't be brought back after that.";
}
inline std::string done(int cars, int lots, int noSpace, int failed) {
    std::string s = cars || lots ? both(cars, lots) + (cars + lots == 1 ? " is back." : " are back.") : "";
    if (noSpace) s += (s.empty() ? "" : " ") + number(noSpace, "car has", "cars have") + " no free space: make room, then ask again.";
    if (failed) s += (s.empty() ? "" : " ") + number(failed, "car", "cars") + " could not be brought back.";
    return s.empty() ? "Nothing could be brought back." : s;
}

}  // namespace lost_texts
