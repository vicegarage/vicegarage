// Which vehicles the player sold, for what is kept in a file for all saves: when another save is loaded or a new game started, vehicles are gone too, and nothing may be
// forgotten then. Nothing of the game in here.
#pragma once
#include <algorithm>
#include <cstdint>
#include <iterator>
#include <map>
#include <string>
#include <vector>

#include "lost_rules.h"

namespace sales {

class Watch {
public:
    static constexpr uint64_t kWhile = 3000;  // ms
    void saveLoaded() { was_.clear(), gone_.clear(); }
    // All numbers the game has now, twice a second or so. Those that were sold: one vehicle went alone, the others stayed, and it did not come back for a while.
    // The player's only one can't be told: nothing else of this story is there to say that it still is this story.
    std::vector<uint32_t> look(uint64_t now, std::vector<uint32_t> is) {
        is.erase(std::remove_if(is.begin(), is.end(), [](uint32_t n) { return lost::everyStory(n); }), is.end());
        std::sort(is.begin(), is.end()), is.erase(std::unique(is.begin(), is.end()), is.end());
        std::vector<uint32_t> went, sold;
        std::set_difference(was_.begin(), was_.end(), is.begin(), is.end(), std::back_inserter(went));
        if (went.size() > 1 || is.empty()) gone_.clear();
        else if (went.size() == 1) gone_[went[0]] = now;
        for (auto it = gone_.begin(); it != gone_.end();) {
            const bool back = std::binary_search(is.begin(), is.end(), it->first);
            if (!back && now - it->second < kWhile) { ++it; continue; }
            if (!back) sold.push_back(it->first);
            it = gone_.erase(it);
        }
        was_ = std::move(is);
        return sold;
    }

private:
    std::vector<uint32_t> was_;
    std::map<uint32_t, uint64_t> gone_;  // since when
};

// That vehicle off a packed list. False: it was not on it, or this is no list of ours. gone: nothing is left on it.
inline bool strike(std::string& packed, uint32_t number, bool& gone) {
    lost::List l;
    if (lost::unpack(packed.data(), packed.size(), l) != lost::Got::good) return false;
    const auto from = std::remove_if(l.things.begin(), l.things.end(), [&](const lost::Thing& t) { return t.number == number; });
    if (from == l.things.end()) return false;
    l.things.erase(from, l.things.end());
    gone = l.things.empty() && !l.owned;
    packed = lost::pack(l);
    return true;
}

}  // namespace sales
