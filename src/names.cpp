#include "names.h"

#include <atomic>
#include <cstring>

#include "favourites.h"
#include "host.h"
#include "lots.h"
#include "property_rules.h"
#include "realty.h"
#include "rows.h"
#include "words.h"

namespace names {
namespace {

using namespace rows;

// Where the game looks for a text in a list of its tables. The function that calls it is one other mods change too; this one isn't.
constexpr uint32_t kFind = 0x3758400, kFindLen = 14;
constexpr uint64_t kFindSum = 0x91571CA328BBC39Dull;
constexpr uint32_t kGetWords = 0x3756770;  // what a plain text has second in its list of functions

struct Text { void* const* functions; const char* words; };
using Find = Text* (*)(uint32_t tables, void* list, uint32_t key);
Find o_find;
uint8_t* g_base;
Text* g_ours;  // one for each lot, and the line in the app. Never freed, as the game may keep a text
std::atomic<void* const*> g_plain{nullptr};  // the functions of a plain text, from the first of the game's that comes by

Text* hkFind(uint32_t tables, void* list, uint32_t key) {
    Text* t = o_find(tables, list, key);
    if (key == realty::kBuyText && t && g_plain && realty::priorityLine()) {
        g_ours[lots::kLots].functions = g_plain;
        return &g_ours[lots::kLots];
    }
    if ((key == favourites::kAddText || key == favourites::kRemoveText) && g_plain) {
        Text& line = g_ours[lots::kLots + 1 + (key == favourites::kRemoveText)];
        line.functions = g_plain;
        return &line;
    }
    if (t) {
        if (!g_plain.load(std::memory_order_relaxed) && t->functions && t->functions[1] == g_base + kGetWords) g_plain = t->functions;
        return t;
    }
    const int lot = lots::byPlace(key);
    void* const* plain = g_plain;
    if (lot < 0 || !plain) return nullptr;
    g_ours[lot].functions = plain;
    return &g_ours[lot];
}

constexpr int kOwn = 3;  // Set Priority and the two lines of favourites.cpp
constexpr size_t kRoom = 64;
char* g_spare;  // two rooms for each of them in the game's language: the one not in use is written, then it takes over
int g_turn[kOwn];
const char* own(int i) { return !i ? TR("Set Priority") : favourites::words(i == 1 ? favourites::kAddText : favourites::kRemoveText); }

}  // namespace

void speak() {
    if (!g_ours || !g_spare) return;
    for (int i = 0; i < kOwn; i++) {
        Text& t = g_ours[lots::kLots + i];
        char now[kRoom];
        words::fill(now, own(i));
        if (!strcmp(now, t.words)) continue;
        char* to = g_spare + (i * 2 + (g_turn[i] ^= 1)) * kRoom;
        strcpy_s(to, kRoom, now);
        t.words = to;
    }
}

const char* add(uint8_t* gameBase) {
    g_base = gameBase;
    uint8_t code[kFindLen];
    if (!copy(code, g_base + kFind, kFindLen) || rules::checksum(code, kFindLen) != kFindSum) return "another mod uses the same game code";
    constexpr int kTexts = lots::kLots + kOwn;
    uint8_t* m = memory(kTexts * (sizeof(Text) + kRoom));
    if (!m) return "no memory";
    g_ours = reinterpret_cast<Text*>(m);
    for (int i = 0; i < kTexts; i++) {
        char* words = reinterpret_cast<char*>(m + kTexts * sizeof(Text) + i * kRoom);
        strcpy_s(words, kRoom, i < lots::kLots ? lots::kAll[i].name : own(i - lots::kLots));
        g_ours[i].words = words;
    }
    g_spare = reinterpret_cast<char*>(memory(kRoom * 2 * kOwn));
    return host::hook(kFind, reinterpret_cast<void*>(&hkFind), reinterpret_cast<void**>(&o_find));
}

}  // namespace names
