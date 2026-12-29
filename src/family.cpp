#include "family.h"

#include <windows.h>

#include <cstdio>
#include <cstring>
#include <memory>
#include <string>

#include "family_wire.h"
#include "host.h"
#include "vise.h"
#include "words.h"

namespace family {
namespace {

// The events (family_wire.h has their JSON). mine: a script asks whether its mod is here; here and gone: the mod's answer and its
// going; ask: the script that shows the app wants the sections; section: one mod's rows; press: a key on one of them; hello: a script
// says it runs (it also answers a mod's "here").
constexpr const char* kNames[] = {"vicegarage.app.mine", "vicegarage.app.ask", "vicegarage.app.press", "vicegarage.app.here", "vicegarage.app.hello"};
enum { kMine, kAsk, kPress, kHere, kHello, kNamed };
constexpr char kGone[] = "vicegarage.app.gone", kSection[] = "vicegarage.app.section";
constexpr int kRows = 160, kSections = 2;
constexpr int kScriptId = 101, kIconId = 102, kSplashId = 103;  // app.rc

Section* g_mine;  // the mod's own section, the first of these
struct Mine { Section* s; char last[32768]; size_t lastLen; } g_all[kSections];
int g_count = 0;
vise_handle_t g_subs[kNamed]{};
bool g_leaving, g_subscribed, g_asked, g_heardScript, g_told, g_otherFirst, g_lettersSent;
ULONGLONG g_firstKeep, g_nextSend;
wchar_t g_script[MAX_PATH], g_icon[MAX_PATH], g_splash[MAX_PATH], g_iconDir[MAX_PATH];
char g_iconName[96], g_splashName[96];  // the pictures as the script names them, under VISE's scripts folder
Row g_rows[kRows];
char g_out[32768];

vise_str_view_t view(const char* s) { return {s, strlen(s)}; }
void say(const char* what, const char* more = "") {
    char b[300];
    snprintf(b, sizeof(b), "%s: the ViceGarage app: %s%s", g_mine ? g_mine->name : "?", what, more);
    host::log(b);
}

bool emit(const char* name, const char* json, size_t len) {
    const vise_host_api_v1* a = host::api();
    return a && a->emit_event && a->emit_event(a->ctx, view(name), {json, len}, 0) == VISE_OK;
}
void emitMod(const char* name, const Section* s = g_mine) {
    char b[96];
    const int n = snprintf(b, sizeof(b), "{\"v\":%d,\"mod\":\"%s\"}", wire::kVersion, s->name);
    emit(name, b, static_cast<size_t>(n));
}

// The app's own texts that this language has, for app.luau.
int32_t appWords(wire::Word* out) {
    // TR("Garage") TR("Cars") TR("Pictures") TR("Boats") TR("Price") TR("No") TR("Yes, {action}") TR("Nothing to set up yet.") TR("One moment...") TR("Back")
    static constexpr const char* kTexts[] = {"Garage", "Cars", "Pictures", "Boats", "Price", "No", "Yes, {action}", "Nothing to set up yet.", "One moment...", "Back"};
    int32_t n = 0;
    for (const char* t : kTexts)
        if (const char* to = words::get(t); to != t) out[n++] = {t, to};
    return n;
}

// The section as it is now, when it changed or when asked to.
void send(Mine& m, bool always) {
    int32_t n = m.s->rows(g_rows, kRows);
    if (n < 0) n = 0;
    if (n > kRows) n = kRows;
    wire::Word own[16];
    const int32_t ownCount = m.s == g_mine ? appWords(own) : 0;
    const size_t len = wire::sectionJson(*m.s, g_rows, n, g_out, sizeof(g_out), own, ownCount);
    if (!len) return say("the section is too big to send");
    if (!always && len == m.lastLen && !memcmp(g_out, m.last, len)) return;
    if (emit(kSection, g_out, len)) memcpy(m.last, g_out, len), m.lastLen = len;  // refused: sent again at the next look
}
void sendAll(bool always) {
    for (int i = 0; i < g_count; i++)
        if (always || !g_all[i].s->pages) send(g_all[i], always);
}

// The letters of all our texts in the game's language, once for each script that asks: it has VISE make them before anything is shown (app.luau).
void sendLetters() {
    static uint32_t of = 0;
    static std::string text;
    const uint32_t now = words::language();
    if (!now || (g_lettersSent && now == of)) return;
    if (now != of) {
        const auto all = std::make_unique<words::Letters>();
        words::letters(*all);
        of = now, text = all->text();
    }
    g_lettersSent = true;
    if (text.empty()) return;
    const std::string out = "{\"v\":1,\"text\":\"" + text + "\"}";
    emit("vicegarage.app.letters", out.c_str(), out.size());
}

void VISE_CALL heard(void* user, vise_str_view_t, vise_str_view_t payload) {
    if (!g_mine || g_leaving) return;  // going: no more sections, or the app would keep a dead one
    char in[512];
    if (payload.len >= sizeof(in)) return;
    memcpy(in, payload.data, payload.len), in[payload.len] = 0;
    char mod[32];
    switch (static_cast<int>(reinterpret_cast<intptr_t>(user))) {
    case kMine:  // a script of ours: is its mod here? Yes, and here is the section, for when it shows the app
        if (wire::readMod(in, payload.len, mod) && !strcmp(mod, g_mine->name)) g_heardScript = true, emitMod(kNames[kHere]);
        break;
    case kAsk:
        g_heardScript = g_asked = true, g_lettersSent = false;
        sendAll(true);
        break;
    case kPress: {
        wire::Press p;
        if (!wire::readPress(in, payload.len, p)) break;
        for (int i = 0; i < g_count; i++) {
            Section& s = *g_all[i].s;
            if (strcmp(p.mod, s.name)) continue;
            if (s.pages) s.press(p.row, p.key);  // it says itself when it has changed
            else if (p.key != kBack && p.key != kOpen && p.row < s.rows(g_rows, kRows)) s.press(p.row, p.key), send(g_all[i], false);
        }
        break;
    }
    case kHello:  // VISE runs our scripts. After a reload of this mod its own copy runs on: the file is written anew only when it changed
        g_heardScript = true;
        break;
    case kHere:  // another mod of the family: the one whose name comes first tells about a missing app
        if (wire::readMod(in, payload.len, mod) && strcmp(mod, g_mine->name) < 0) g_otherFirst = true;
        break;
    }
}

void subscribe() {
    const vise_host_api_v1* a = host::api();
    if (!a || !a->subscribe_event || !a->emit_event) return;
    g_subscribed = true;
    for (int i = 0; i < kNamed; i++)
        if (const vise_status_t s = a->subscribe_event(a->ctx, view(kNames[i]), heard, reinterpret_cast<void*>(static_cast<intptr_t>(i)), &g_subs[i]); s != VISE_OK)
            say("no events: ", vise_status_name(s));
    emitMod(kNames[kHere]);  // for scripts that were there first
}

HMODULE self() {
    HMODULE m = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, reinterpret_cast<LPCWSTR>(&self), &m);
    return m;
}
bool resource(int id, const char*& data, DWORD& size) {
    const HMODULE m = self();
    const HRSRC r = m ? FindResourceW(m, MAKEINTRESOURCEW(id), MAKEINTRESOURCEW(10)) : nullptr;  // RT_RCDATA
    const HGLOBAL g = r ? LoadResource(m, r) : nullptr;
    data = g ? static_cast<const char*>(LockResource(g)) : nullptr;
    size = r ? SizeofResource(m, r) : 0;
    return data && size;
}
// Writes the file only when it isn't so already: VISE loads a script anew whenever it changes.
bool put(const wchar_t* path, const char* head, size_t headLen, const char* body, size_t bodyLen) {
    const HANDLE in = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (in != INVALID_HANDLE_VALUE) {
        LARGE_INTEGER size{};
        bool same = GetFileSizeEx(in, &size) && static_cast<size_t>(size.QuadPart) == headLen + bodyLen;
        static char was[1 << 18];
        DWORD got = 0;
        same = same && headLen + bodyLen <= sizeof(was) && ReadFile(in, was, static_cast<DWORD>(headLen + bodyLen), &got, nullptr) && got == headLen + bodyLen &&
               !memcmp(was, head, headLen) && !memcmp(was + headLen, body, bodyLen);
        CloseHandle(in);
        if (same) return true;
    }
    const HANDLE out = CreateFileW(path, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (out == INVALID_HANDLE_VALUE) return false;
    DWORD a = 0, b = 0;
    const bool ok = WriteFile(out, head, static_cast<DWORD>(headLen), &a, nullptr) && WriteFile(out, body, static_cast<DWORD>(bodyLen), &b, nullptr) && a == headLen && b == bodyLen;
    CloseHandle(out);
    return ok;
}

// The script and its icon into VISE's scripts folder, in VISE's own folder (where vise_core.dll is: VISE runs the plugins from
// copies elsewhere): scripts\vicegarage_app_<mod>.luau, scripts\vicegarage_app\<mod>.png and <mod>_splash.png.
void writeScript() {
    wchar_t dir[MAX_PATH];
    const HMODULE core = GetModuleHandleW(L"vise_core.dll");
    if (!core || !GetModuleFileNameW(core, dir, MAX_PATH)) return say("VISE's folder wasn't found");
    if (wchar_t* cut = wcsrchr(dir, L'\\')) *cut = 0;
    wchar_t lower[32];
    size_t i = 0;
    for (; g_mine->name[i] && i + 1 < 32; i++) lower[i] = static_cast<wchar_t>(g_mine->name[i] >= 'A' && g_mine->name[i] <= 'Z' ? g_mine->name[i] + 32 : g_mine->name[i]);
    lower[i] = 0;
    swprintf_s(g_iconDir, L"%s\\scripts\\vicegarage_app", dir);
    swprintf_s(g_script, L"%s\\scripts\\vicegarage_app_%s.luau", dir, lower);
    swprintf_s(g_icon, L"%s\\%s.png", g_iconDir, lower);
    swprintf_s(g_splash, L"%s\\%s_splash.png", g_iconDir, lower);
    snprintf(g_iconName, sizeof(g_iconName), "vicegarage_app/%ls.png", lower);
    snprintf(g_splashName, sizeof(g_splashName), "vicegarage_app/%ls_splash.png", lower);
    const char *script, *icon, *splash;
    DWORD scriptSize, iconSize, splashSize;
    if (!resource(kScriptId, script, scriptSize) || !resource(kIconId, icon, iconSize) || !resource(kSplashId, splash, splashSize)) return say("the script is missing from the plugin");
    wchar_t scripts[MAX_PATH];
    swprintf_s(scripts, L"%s\\scripts", dir);
    CreateDirectoryW(scripts, nullptr);
    CreateDirectoryW(g_iconDir, nullptr);
    char head[300];
    const int headLen = snprintf(head, sizeof(head), "local MOD = \"%s\"\nlocal ICON = \"%s\"\nlocal SPLASH = \"%s\"\n", g_mine->name, g_iconName, g_splashName);
    if (!put(g_icon, "", 0, icon, iconSize) || !put(g_splash, "", 0, splash, splashSize) || !put(g_script, head, static_cast<size_t>(headLen), script, scriptSize)) return say("its script could not be written to VISE's scripts folder");
    say("script in VISE's scripts folder");
}

// Whether VISE's settings say that it starts no scripts: with that off it doesn't only stop watching their folder (VISE 1.1.0).
bool scriptsOff() {
    wchar_t ini[MAX_PATH] = L"", is[16] = L"";
    const HMODULE core = GetModuleHandleW(L"vise_core.dll");
    if (!core || !GetModuleFileNameW(core, ini, MAX_PATH)) return false;
    wchar_t* cut = wcsrchr(ini, L'\\');
    if (!cut || cut - ini > MAX_PATH - 12) return false;
    wcscpy_s(cut + 1, MAX_PATH - (cut + 1 - ini), L"vise.ini");
    GetPrivateProfileStringW(L"vise", L"enable_luau_watch", L"", is, 16, ini);
    return !_wcsicmp(is, L"false") || !_wcsicmp(is, L"0") || !_wcsicmp(is, L"off") || !_wcsicmp(is, L"no");
}

}  // namespace

void join(Section* mine) {
    if (g_count == kSections) return;
    g_all[g_count++].s = mine;
    if (g_mine) return;
    g_mine = mine;
    writeScript();
    subscribe();
}

void changed(Section* s) {
    if (!g_asked || g_leaving) return;
    for (int i = 0; i < g_count; i++)
        if (g_all[i].s == s) send(g_all[i], false);
}

void keep() {
    if (!g_mine) return;
    if (!g_subscribed) subscribe();
    const ULONGLONG now = GetTickCount64();
    static ULONGLONG nextLook = 0;
    if (now >= nextLook && (nextLook = now + 1000, words::look()) && g_asked) sendAll(true);
    if (g_asked) sendLetters();
    if (g_asked && now >= g_nextSend) g_nextSend = now + 500, sendAll(false);
    if (g_heardScript || g_told || g_otherFirst) return;
    uint64_t half = 0;
    const uint64_t player = host::native(0x6471F11FF69D8A77ull, {}, &half);  // PLAYER_PED_ID
    if (!(host::native(0xD1F0E9882BD42914ull, {player, half}) & 0xFF)) return;  // DOES_ENTITY_EXIST: in a game
    if (!g_firstKeep) g_firstKeep = now;
    if (now - g_firstKeep < 60000) return;
    g_told = true;
    if (scriptsOff()) {
        say("no script answered: enable_luau_watch is off in vise.ini, so VISE starts no scripts");
        host::notify("The ViceGarage app needs VISE's scripts, which are switched off. Set enable_luau_watch to true in vise.ini, then restart the game.");
        return;
    }
    say("no script answered: VISE's Luau plugin (vise-luau.asi) is missing or doesn't load scripts");
    host::notify(TR("The ViceGarage app on your phone needs VISE's Luau scripts (vise-luau.asi, part of VISE's default install)."));
}

// Takes the script away again, so a mod that was removed leaves none behind; the next start writes it anew.
void leave() {
    if (!g_mine) return;
    const vise_host_api_v1* a = host::api();
    g_leaving = true;
    if (g_subscribed) {
        for (int i = g_count; i-- > 0;) emitMod(kGone, g_all[i].s);
        for (vise_handle_t& h : g_subs)
            if (a && a->unsubscribe_event && (h.id || h.generation)) a->unsubscribe_event(a->ctx, h), h = {};
    }
    if (g_script[0]) DeleteFileW(g_script);
    if (g_splash[0]) DeleteFileW(g_splash);
    if (g_icon[0]) DeleteFileW(g_icon), RemoveDirectoryW(g_iconDir);
    g_mine = nullptr, g_count = 0;
}

}  // namespace family
