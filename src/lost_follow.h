// The list of a save (lost_rules.h) while it is played: when it can be compared with what the game has, and how it follows that afterwards. No calls of the
// game, of VISE or of Windows, and nothing of boats or cars.
#pragma once
#include <algorithm>
#include <cstdint>
#include <utility>
#include <vector>

#include "lost_rules.h"

namespace lost {

struct Seen {  // what the game has now
    std::vector<Thing> things;     // the boats (or cars) that belong on the list
    std::vector<uint32_t> others;  // the numbers of all other vehicles that a save without the mods keeps: the witnesses come from these
    std::vector<uint32_t> known;   // of vehicles that are there too, but may go together with the things: the other mod's, those without a look
    uint8_t owned = 0, homes = 0;
};

class Follow {
public:
    enum class Say { nothing, missing };
    static constexpr uint64_t kSettle = 3000;

    // The list as a save had it, right after it was read.
    void loaded(Got got, const List& l) {
        list_ = got == Got::good ? l : List{}, have_ = got == Got::good, writable_ = got != Got::newer;
        settled_ = false, first_ = strange_ = 0, lostOwned_ = 0, fit_ = Fit::unsure, last_.clear(), lastOwned_ = 0;
    }
    // Every so often, and only when it is certain that the save is in the game. missing: tell the player; once for each load.
    Say see(uint64_t now, const Seen& s) {
        std::vector<uint32_t> numbers = s.others;
        numbers.insert(numbers.end(), s.known.begin(), s.known.end());
        for (const Thing& t : s.things) numbers.push_back(t.number);
        if (!settled_) {  // things can show up late: not before it was the same for a while
            Same is{numbers, s.owned, s.homes};
            std::sort(is.numbers.begin(), is.numbers.end());
            if (!first_ || !(is == same_)) return same_ = std::move(is), first_ = now ? now : 1, Say::nothing;
            if (now - first_ < kSettle) return Say::nothing;
            settled_ = true;
            fit_ = have_ ? fits(list_, s.homes, numbers) : Fit::unsure;
            if (!have_ || fit_ != Fit::yes) list_ = {};
            for (const int i : missing(list_, numbers)) list_.things[i].missing = true;
            lostOwned_ = list_.owned & ~s.owned;
            follow(s, numbers);
            return lostOwned_ || std::any_of(list_.things.begin(), list_.things.end(), [](const Thing& t) { return t.missing; }) ? Say::missing : Say::nothing;
        }
        // A new game from the pause menu reads no save, so nobody says that this is another story now.
        if (another(s, numbers)) {
            if (!strange_) strange_ = now ? now : 1;
            if (now - strange_ < kSettle) return Say::nothing;  // or it was a moment without anything
            list_ = {}, lostOwned_ = 0;
        }
        strange_ = 0;
        follow(s, numbers);
        return Say::nothing;
    }
    void forget() {  // what is missing is not wanted back
        auto& all = list_.things;
        all.erase(std::remove_if(all.begin(), all.end(), [](const Thing& t) { return t.missing; }), all.end());
        list_.owned &= ~lostOwned_, lostOwned_ = 0;
    }
    const List& list() const { return list_; }
    uint8_t lostOwned() const { return lostOwned_; }
    bool settled() const { return settled_; }    // before that the list is the save's own
    bool writable() const { return writable_; }  // false: a later version's, to be left alone
    Fit fit() const { return fit_; }             // of the save's list, once settled

private:
    struct Same {
        std::vector<uint32_t> numbers;
        uint8_t owned = 0, homes = 0;
        bool operator==(const Same& o) const { return numbers == o.numbers && owned == o.owned && homes == o.homes; }
    };
    // Whether all there was a moment ago is gone at once. One vehicle alone may have been sold, and the story may take a home away: then the other things have to say it too.
    bool another(const Seen& s, const std::vector<uint32_t>& numbers) const {
        for (const uint32_t n : last_)
            if (std::find(numbers.begin(), numbers.end(), n) != numbers.end()) return false;
        return last_.size() >= 2 || s.homes < list_.homes || (lastOwned_ && !(s.owned & lastOwned_));
    }
    // The list is what there is now, and what is missing.
    void follow(const Seen& s, const std::vector<uint32_t>& numbers) {
        last_.clear(), lastOwned_ = s.owned;
        for (const uint32_t n : numbers)
            if (!everyStory(n)) last_.push_back(n);
        std::sort(last_.begin(), last_.end());
        last_.erase(std::unique(last_.begin(), last_.end()), last_.end());
        std::vector<Thing> all;
        const auto has = [&](uint32_t n) { return std::any_of(all.begin(), all.end(), [n](const Thing& t) { return t.number == n; }); };
        for (Thing t : s.things)
            if (t.missing = false, t.number && !has(t.number)) all.push_back(t);
        for (const Thing& t : list_.things)
            if (t.missing && !has(t.number)) all.push_back(t);
        list_.things = std::move(all);
        lostOwned_ &= ~s.owned;
        list_.owned = s.owned | lostOwned_, list_.homes = s.homes;
        witness(list_, s.others);
    }
    List list_;
    Same same_;
    uint64_t first_ = 0, strange_ = 0;
    std::vector<uint32_t> last_;  // the numbers at the last look, without those of every story
    uint8_t lostOwned_ = 0, lastOwned_ = 0;
    bool have_ = false, settled_ = false, writable_ = true;
    Fit fit_ = Fit::unsure;
};

}  // namespace lost
