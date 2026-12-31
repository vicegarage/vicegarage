#include "lost_rules.h"

#include <algorithm>
#include <cstring>

namespace lost {
namespace {

// "VGL1", the length, a checksum of all after it; homes, owned, how many things (2 bytes) and witnesses; the witnesses; then 17 bytes for each thing.
constexpr char kMagic[4] = {'V', 'G', 'L', '1'};
constexpr size_t kSummed = 12, kThing = 17;
constexpr uint8_t kNoSpace = 0x7F, kMissing = 0x80;
static_assert(kHead + 4 * kWitnesses + kThing * kMost <= kPieces * kPiece);

uint32_t sum(const char* p, size_t n) {
    uint32_t h = 2166136261u;
    while (n--) h = (h ^ static_cast<uint8_t>(*p++)) * 16777619u;
    return h;
}
template <class T> void put(std::string& to, T v) { to.append(reinterpret_cast<const char*>(&v), sizeof(v)); }
template <class T> T take(const char*& from) {
    T v;
    memcpy(&v, from, sizeof(v)), from += sizeof(v);
    return v;
}
bool in(const std::vector<uint32_t>& all, uint32_t n) { return std::find(all.begin(), all.end(), n) != all.end(); }

}  // namespace

bool everyStory(uint32_t number) {
    // The '70 Ganado, another car the story gives (207709B7), and two cars that come with an edition of the game (the '55 Stanier, the '67 Dominator Buggy): what the
    // stories of three players had in common, two by two (2026-12-27).
    constexpr uint32_t kAlways[] = {0, 0x437C95CC, 0xDECCDBD1, 0x58AA0CBE, 0xFBC312FD};
    return std::find(std::begin(kAlways), std::end(kAlways), number) != std::end(kAlways);
}
void witness(List& l, const std::vector<uint32_t>& others) {
    l.witnesses.clear();
    for (const uint32_t n : others) {
        const bool listed = std::any_of(l.things.begin(), l.things.end(), [n](const Thing& t) { return t.number == n; });
        if (l.witnesses.size() < kWitnesses && !everyStory(n) && !listed && !in(l.witnesses, n)) l.witnesses.push_back(n);
    }
}

std::string pack(const List& l) {
    size_t over = l.things.size() > kMost ? l.things.size() - kMost : 0;
    std::vector<const Thing*> things;
    for (size_t i = l.things.size(); i-- > 0;) {  // from the end: the oldest stay
        if (over && !l.things[i].missing) over--;
        else things.push_back(&l.things[i]);
    }
    std::reverse(things.begin(), things.end());
    if (things.size() > kMost) things.resize(kMost);
    const size_t witnesses = std::min<size_t>(l.witnesses.size(), kWitnesses);
    std::string body;
    put(body, l.homes), put(body, l.owned), put(body, static_cast<uint16_t>(things.size())), put(body, static_cast<uint8_t>(witnesses));
    for (size_t i = 0; i < witnesses; i++) put(body, l.witnesses[i]);
    for (const Thing* t : things) {
        const uint8_t space = t->space >= 0 && t->space < kNoSpace ? static_cast<uint8_t>(t->space) : kNoSpace;
        put(body, t->number), put(body, t->model), put(body, t->place), put(body, static_cast<uint8_t>(space | (t->missing ? kMissing : 0))), put(body, t->look);
    }
    std::string all(kMagic, sizeof(kMagic));
    put(all, static_cast<uint32_t>(kSummed + body.size())), put(all, sum(body.data(), body.size()));
    return all + body;
}
Got unpack(const char* from, size_t size, List& l) {
    l = {};
    if (!from || !size) return Got::nothing;
    if (size < kHead || memcmp(from, kMagic, 3)) return Got::broken;
    if (from[3] != kMagic[3]) return Got::newer;
    const char* p = from + 4;
    const uint32_t length = take<uint32_t>(p), check = take<uint32_t>(p);
    if (length < kHead || length > size || sum(p, length - kSummed) != check) return Got::broken;
    const uint8_t homes = take<uint8_t>(p), owned = take<uint8_t>(p);
    const uint16_t things = take<uint16_t>(p);
    const uint8_t witnesses = take<uint8_t>(p);
    if (things > kMost || witnesses > kWitnesses || length != kHead + 4u * witnesses + kThing * things) return Got::broken;
    l.homes = homes, l.owned = owned;
    for (int i = 0; i < witnesses; i++) l.witnesses.push_back(take<uint32_t>(p));
    for (int i = 0; i < things; i++) {
        Thing t;
        t.number = take<uint32_t>(p), t.model = take<uint32_t>(p), t.place = take<uint32_t>(p);
        const uint8_t space = take<uint8_t>(p);
        t.space = (space & kNoSpace) == kNoSpace ? -1 : space & kNoSpace, t.missing = (space & kMissing) != 0, t.look = take<uint32_t>(p);
        l.things.push_back(t);
    }
    return Got::good;
}

Fit fits(const List& l, int homes, const std::vector<uint32_t>& numbers) {
    std::vector<uint32_t> own;
    const auto add = [&own](uint32_t n) { if (!everyStory(n) && !in(own, n)) own.push_back(n); };
    for (const uint32_t n : l.witnesses) add(n);
    const size_t witnesses = own.size();  // the things don't count here: a loss takes them all
    for (const Thing& t : l.things) add(t.number);
    const auto there = std::count_if(own.begin(), own.end(), [&](uint32_t n) { return in(numbers, n); });
    const bool gone = homes < l.homes;
    if (there >= 2 || (there == 1 && witnesses < 2 && !gone)) return Fit::yes;
    return !there && gone ? Fit::no : Fit::unsure;
}
bool mayOffer(const List& l, int homes, const std::vector<uint32_t>& numbers) {
    return std::all_of(numbers.begin(), numbers.end(), everyStory) || fits(l, homes, numbers) == Fit::yes;
}
std::vector<int> missing(const List& l, const std::vector<uint32_t>& numbers) {
    std::vector<int> out;
    std::vector<uint32_t> seen = numbers;
    for (size_t i = 0; i < l.things.size(); i++) {
        const uint32_t n = l.things[i].number;
        if (!n || in(seen, n)) continue;
        seen.push_back(n), out.push_back(static_cast<int>(i));
    }
    return out;
}

}  // namespace lost
