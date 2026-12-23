#include "looks.h"

#include <windows.h>

#include <cstring>

#include "game.h"
#include "property_rules.h"
#include "rows.h"

namespace looks {
namespace {

using namespace rows;

// How many records there are, room for how many, and the list of their addresses.
constexpr uint32_t kRoom = 0xA4B9C28, kCount = 0xA4B9C2C, kList = 0xA4B9C30;
// A record is 0xE0 bytes: +0 flags, +0x10 its key, +0x14 the seed, +0x18 two ids of the model, +0x20 the list of parts and paint {room, count, address},
// +0x60 the plate.
constexpr size_t kSize = 0xE0;
constexpr uint32_t kMost = 4000;
// The game's own functions for it, with checksums of their first bytes: memory for a record, an empty record, memory for a list, a longer list of records.
struct Code { uint32_t at; size_t len; uint64_t sum; };
constexpr Code kNew{0x4F97130, 12, 0x702FAE38CE737783ull}, kEmpty{0x1A36C70, 12, 0x59FFD713CC0AD409ull}, kMemory{0x4D9C140, 12, 0x5E48B5957A7D6054ull}, kLonger{0x594B170, 12, 0x603FF73D92A38DD1ull};

uint8_t* find(uint8_t* base, uint32_t key) {
    uint32_t n = 0;
    uint8_t* list = nullptr;
    if (!key || !copy(&n, base + kCount, 4) || !copy(&list, base + kList, 8) || !list || n > 100000) return nullptr;
    for (uint32_t i = 0; i < n; i++) {
        uint8_t* r = nullptr;
        uint32_t k = 0;
        if (copy(&r, list + size_t(i) * 8, 8) && r && copy(&k, r + 0x10, 4) && k == key) return r;
    }
    return nullptr;
}

}  // namespace

bool read(uint8_t* base, uint32_t key, car_file::Look& out) {
    const uint8_t* at_ = find(base, key);
    uint8_t r[kSize];
    if (!at_ || !copy(r, at_, sizeof(r))) return false;
    const uint32_t n = at<uint32_t>(r + 0x24);
    if (!n || n > kMost || !at<uint32_t>(r + 0x18)) return false;
    memcpy(out.flags, r, 16), out.seed = at<uint16_t>(r + 0x14), out.base = at<uint32_t>(r + 0x18), out.second = at<uint32_t>(r + 0x1C), memcpy(out.plate, r + 0x60, 8);
    out.parts.resize(n);
    return copy(out.parts.data(), at<void*>(r + 0x28), n * size_t(4));
}

uint32_t make(uint8_t* base, const car_file::Look& look) {
    for (const Code& c : {kNew, kEmpty, kMemory, kLonger}) {
        uint8_t b[16];
        if (!copy(b, base + c.at, c.len) || rules::checksum(b, c.len) != c.sum) return game::logf("no look can be made: the game's code at %X is not what was expected", c.at), 0;
    }
    const uint32_t n = static_cast<uint32_t>(look.parts.size());
    if (!n || n > kMost) return 0;
    uint8_t* r = reinterpret_cast<uint8_t* (*)(size_t)>(base + kNew.at)(kSize);
    void* parts = reinterpret_cast<void* (*)(uint32_t, size_t)>(base + kMemory.at)(16, n * size_t(4));
    if (!r || !parts) return 0;
    reinterpret_cast<void (*)(uint8_t*)>(base + kEmpty.at)(r);
    memcpy(parts, look.parts.data(), n * size_t(4));
    static uint32_t last = 0;
    uint32_t key = (static_cast<uint32_t>(GetTickCount64()) + ++last) * 0x9E3779B1u | 1;
    while (find(base, key)) key += 2;
    for (int i = 0; i < 4; i++) at<uint32_t>(r + i * 4) = look.flags[i] & 3;  // it has its parts and its plate, and nothing else
    at<uint32_t>(r + 0x10) = key, at<uint16_t>(r + 0x14) = look.seed, at<uint32_t>(r + 0x18) = look.base, at<uint32_t>(r + 0x1C) = look.second;
    at<uint32_t>(r + 0x20) = at<uint32_t>(r + 0x24) = n, at<void*>(r + 0x28) = parts, memcpy(r + 0x60, look.plate, 8);
    uint32_t& count = at<uint32_t>(base + kCount);
    if (count == at<uint32_t>(base + kRoom)) reinterpret_cast<void (*)(uint32_t)>(base + kLonger.at)(count + (count >= 2 ? count / 2 : 1));
    at<uint8_t**>(base + kList)[count] = r;
    count++;
    return key;
}

}  // namespace looks
