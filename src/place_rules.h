// When a stored car's record names another place than the space of ours that holds it (B-060): ordering such a car ends half, and it is in no garage then. No game code here.
#pragma once
#include <cstdint>
#include <map>

namespace place {

struct Seen {
    uint32_t number = 0;                  // the car's
    uint32_t lot = 0, slot = 0;           // what holds it
    uint32_t garage = 0, space = 0;       // what its record says
    uint32_t state = 0, usedBy = 0;
    bool wrong() const { return number && lot && slot && !usedBy && !(state & 0xC00) && (garage != lot || space != slot); }  // 0x800: in use, 0x400: impounded
};

// True once the same car was seen wrong in the same way again and again for a while: the game writes the two one after the other when it moves a car.
class Watch {
public:
    static constexpr uint64_t kWait = 3000;  // ms
    static constexpr int kLooks = 4;
    bool look(const Seen& s, uint64_t now) {
        if (!s.wrong()) return since_.erase(s.number), false;
        Since& w = since_[s.number];
        if (!w.looks || w.lot != s.lot || w.slot != s.slot || w.garage != s.garage || w.space != s.space) w = {now, 0, s.lot, s.slot, s.garage, s.space};
        if (++w.looks < kLooks || now - w.at < kWait) return false;
        return since_.erase(s.number), true;
    }
    void forget() { since_.clear(); }

private:
    struct Since { uint64_t at = 0; int looks = 0; uint32_t lot = 0, slot = 0, garage = 0, space = 0; };
    std::map<uint32_t, Since> since_;
};

}  // namespace place
