// When the marks of an impound lot are left over: the car is gone from the save, the marker on the map stayed. No game code here.
#pragma once
#include <cstdint>

namespace impound {

// What was seen at one look. The game marks one spot for each impounded car, no more and no less.
struct Seen {
    bool complete = false;  // every record of the player's cars could be read
    int cars = 0;           // how many there are, of any state
    int impounded = 0;      // of those, how many are in the impound
    int marked = 0;         // impound spots with a marker
};

// Says "clear" only after the same leftover was seen again and again for a while. Any doubt, or one car that really is impounded, starts it over.
class Watch {
public:
    static constexpr uint64_t kWait = 30000;  // ms
    static constexpr int kLooks = 5;
    bool clear(const Seen& s, uint64_t now) {
        if (!s.complete || s.cars <= 0 || s.impounded != 0 || s.marked <= 0 || (looks_ && s.marked != marked_)) return forget(), false;
        if (!looks_++) since_ = now, marked_ = s.marked;
        if (looks_ < kLooks || now - since_ < kWait) return false;
        forget();
        return true;
    }
    void forget() { looks_ = 0; }

private:
    int looks_ = 0, marked_ = 0;
    uint64_t since_ = 0;
};

}  // namespace impound
