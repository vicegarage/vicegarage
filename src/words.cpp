#include "words.h"

#include <windows.h>

#include <cstdint>
#include <cstdio>

#include "host.h"

namespace words {
namespace {

// The game tells its language as a hash of its short name. A language is in use once lang/<name>.json is in app.rc as LANG_<name>.
struct Language { const char* name; const wchar_t* file; };
constexpr Language kAll[] = {{"en", L"LANG_EN"}, {"fr", L"LANG_FR"}, {"de", L"LANG_DE"}, {"it", L"LANG_IT"}, {"es", L"LANG_ES"}, {"es-mx", L"LANG_ES_MX"}, {"pt", L"LANG_PT_BR"}, {"pt-br", L"LANG_PT_BR"},
                             {"pl", L"LANG_PL"}, {"ru", L"LANG_RU"}, {"ko", L"LANG_KO"}, {"ja", L"LANG_JA"}, {"zh-tw", L"LANG_ZH_TW"}, {"zh-hant", L"LANG_ZH_TW"}, {"zh-cn", L"LANG_ZH_CN"}, {"zh-hans", L"LANG_ZH_CN"}};
constexpr uint32_t hash(const char* s) {
    uint32_t h = 0;
    for (; *s; s++) h += static_cast<uint8_t>(*s), h += h << 10, h ^= h >> 6;
    h += h << 3, h ^= h >> 11;
    return h + (h << 15);
}
static_assert(hash("en") == 0x08659ED8);  // the game's answer in English (2026-12-22)

Table g_table;
uint32_t g_language;

const Language* known(uint32_t language) {
    for (const Language& l : kAll)
        if (hash(l.name) == language) return &l;
    return nullptr;
}
bool load(const wchar_t* file) {
    HMODULE m = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, reinterpret_cast<LPCWSTR>(&g_table), &m);
    const HRSRC r = m ? FindResourceW(m, file, MAKEINTRESOURCEW(10)) : nullptr;  // RT_RCDATA
    const HGLOBAL g = r ? LoadResource(m, r) : nullptr;
    const char* json = g ? static_cast<const char*>(LockResource(g)) : nullptr;
    return json && g_table.read(json, SizeofResource(m, r));
}

}  // namespace

bool look() {
    const uint32_t now = static_cast<uint32_t>(host::native(0x397CA033246E825Aull, {}));  // GET_CURRENT_LANGUAGE
    if (!now || now == g_language) return false;
    g_language = now, g_table.count = 0;
    const Language* l = known(now);
    const bool have = l && load(l->file);
    char b[120];
    snprintf(b, sizeof(b), "the game's language is %s (%08X): our texts are in %s", l ? l->name : "one we don't know", now, have ? "it too" : "English");
    host::log(b);
    return true;
}
uint32_t language() { return g_language; }
void letters(Letters& to) { to.add(g_table); }
const char* get(const char* text) {
    const char* to = g_table.find(text);
    return to ? to : text;
}

}  // namespace words
