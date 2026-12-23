#include "names.h"

#include <atomic>
#include <cstring>

#include "host.h"
#include "lots.h"
#include "property_rules.h"
#include "realty.h"
#include "rows.h"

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

std::atomic<uint32_t> g_tables{0};  // the game's last lookup that found a text: where it looked
std::atomic<void*> g_list{nullptr};
Text* hkFind(uint32_t tables, void* list, uint32_t key) {
    Text* t = o_find(tables, list, key);
    if (t && list) g_list.store(list, std::memory_order_relaxed), g_tables.store(tables, std::memory_order_relaxed);
    if (key == realty::kBuyText && t && g_plain && realty::priorityLine()) {
        g_ours[lots::kLots].functions = g_plain;
        return &g_ours[lots::kLots];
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

// A text's second function writes where its words are at +0x18 of its third argument (kGetWords: a plain text).
using Words = bool (*)(Text*, void*, uint8_t*);
const char* wordsOf(Text* t) {
    __try {
        alignas(16) uint8_t r[0x40] = {};
        reinterpret_cast<Words>(t->functions[1])(t, nullptr, r);
        return *reinterpret_cast<const char* const*>(r + 0x18);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return nullptr;
    }
}

}  // namespace

bool text(uint32_t key, char* out, size_t room) {
    void* const list = g_list.load();
    if (!o_find || !list || !room) return false;
    Text* t = o_find(g_tables.load(), list, key);
    void* const* f = nullptr;
    if (!t || !copy(&f, &t->functions, sizeof(f)) || !f) return false;
    const char* w = wordsOf(t);
    if (!w) return false;
    size_t n = 0;
    for (char ch = 0; n + 1 < room && copy(&ch, w + n, 1) && ch; n++) out[n] = ch;
    out[n] = 0;
    return n > 0;
}

const char* add(uint8_t* gameBase) {
    g_base = gameBase;
    uint8_t code[kFindLen];
    if (!copy(code, g_base + kFind, kFindLen) || rules::checksum(code, kFindLen) != kFindSum) return "another mod uses the same game code";
    constexpr size_t kRoom = 64;
    constexpr int kTexts = lots::kLots + 1;
    uint8_t* m = memory(kTexts * (sizeof(Text) + kRoom));
    if (!m) return "no memory";
    g_ours = reinterpret_cast<Text*>(m);
    for (int i = 0; i < kTexts; i++) {
        char* words = reinterpret_cast<char*>(m + kTexts * sizeof(Text) + i * kRoom);
        strcpy_s(words, kRoom, i < lots::kLots ? lots::kAll[i].name : "Set Priority");
        g_ours[i].words = words;
    }
    return host::hook(kFind, reinterpret_cast<void*>(&hkFind), reinterpret_cast<void**>(&o_find));
}

}  // namespace names
