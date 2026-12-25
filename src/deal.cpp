#include "deal.h"

#include <windows.h>

#include <cstring>

#include "calls.h"
#include "game.h"
#include "records.h"

namespace deal {
namespace {

using calls::s32;
constexpr uint32_t kListType = 0xABC4750, kCash = 0x7C407083, kThing = 0x80000000;

// 5: done. Anything else: it was refused, or had no answer for 5 seconds.
int answer(uint32_t inventory, uint64_t token) {
    int status = 1;
    for (const ULONGLONG end = GetTickCount64() + 5000; GetTickCount64() < end && (status = static_cast<int>(host::native(0x370F26D5ED02CF31ull, {s32(inventory), token}))) == 1;) host::wait(0);
    return status;
}
bool done(const char* what, uint32_t key, int status) {
    if (status != 5) game::logf("%08X could not be %s: status %d", key, what, status);
    return status == 5;
}
void point(uint32_t* to, records::Kind k) {
    const uint64_t at = records::at(k);
    memcpy(to, &at, 8);
}
// One of the game's lists: what it is, how many there are, how big each is, then what each is and the things themselves.
uint32_t* listOf(uint32_t* to, records::Kind of, uint32_t count) {
    const uint64_t what = reinterpret_cast<uint64_t>(host::gameBase()) + kListType, head = records::head(of);
    memcpy(to, &what, 8);
    to[2] = to[3] = count, to[4] = 0x10, to[5] = 0;
    memcpy(to + 6, &head, 8), point(to + 8, of);
    return to + 10;
}
// What the player pays with: cash, out of any of these stacks.
uint64_t cashFrom(const owned::Money& money) {
    alignas(16) static uint32_t pay[16], from[16 + 4 * 16];
    memset(pay, 0, sizeof(pay)), memset(from, 0, sizeof(from));
    uint32_t* s = listOf(from, records::kStacks, money.count);
    for (int i = 0; i < money.count; i++, s += 4) s[0] = kThing, s[2] = money.stacks[i].idLo, s[3] = money.stacks[i].idHi;
    uint32_t* p = listOf(pay, records::kPayment, 1);
    const uint64_t stacks = reinterpret_cast<uint64_t>(from);
    p[0] = kCash, memcpy(p + 2, &stacks, 8);
    return reinterpret_cast<uint64_t>(pay);
}

}  // namespace

bool buy(uint32_t inventory, const owned::Money& money, uint32_t item, const owned::Holder& parent, uint32_t slot) {
    alignas(16) static uint32_t m[64];
    memset(m, 0, sizeof(m));
    point(m, records::kBuy);
    m[2] = 0x05A6C39D, m[4] = 0xE6657B17, m[5] = item, m[6] = kThing, m[8] = parent.idLo, m[9] = parent.idHi, m[10] = slot, m[11] = 1;
    m[12] = 0xC96FEC6B, m[13] = 0xFFFFFFFF;  // the price for buying it
    const uint64_t cash = cashFrom(money);
    memcpy(m + 16, &cash, 8);
    return done("bought", item, answer(inventory, host::native(0x33A0BCDC3D828DE9ull, {s32(inventory), reinterpret_cast<uint64_t>(m)})));
}
bool move(uint32_t inventory, const owned::Vehicle& v, const owned::Holder& parent, uint32_t slot) {
    alignas(16) static uint32_t m[64];
    memset(m, 0, sizeof(m));
    point(m, records::kMove);
    m[2] = 0xDFADCFB3, m[4] = 0x74B31BE3, m[5] = kThing, m[7] = v.idLo, m[8] = v.idHi, m[9] = kThing, m[11] = parent.idLo, m[12] = parent.idHi, m[13] = slot, m[14] = 1;
    return done("moved", v.key, answer(inventory, host::native(0x6B17F62D4AAF7658ull, {s32(inventory), reinterpret_cast<uint64_t>(m)})));
}
bool remove(uint32_t inventory, const owned::Vehicle& v) {
    alignas(16) static uint32_t m[64], info[32];
    memset(m, 0, sizeof(m)), memset(info, 0, sizeof(info));
    constexpr uint32_t kReason = 0x644AFCBE;
    point(m, records::kRemove);
    m[2] = kReason, m[4] = 0x74B31BE3, m[5] = kThing, m[7] = v.idLo, m[8] = v.idHi, m[9] = v.key, m[10] = 1;
    m[11] = 0xB5A20449, m[12] = 0;  // as the game's shop sells one, but for nothing
    point(info, records::kInfo);
    const uint64_t batch = host::native(0x63DA4F4BDF9233AAull, {s32(inventory), s32(kReason), s32(0xFFFFFFFF)});
    host::native(0x3478D513180FEE2Full, {batch, reinterpret_cast<uint64_t>(m)});
    host::native(0xDBEAF62AAB3C57DDull, {batch, reinterpret_cast<uint64_t>(info)});
    return done("removed", v.key, answer(inventory, host::native(0x0F6ED769F4BE5742ull, {batch})));
}

}  // namespace deal
