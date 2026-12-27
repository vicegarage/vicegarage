// What the mods and the app scripts say to each other over VISE's event bus, as JSON (family.h). No allocation, nothing of Windows:
// the tests use it as it is.
#pragma once
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "family.h"

namespace family::wire {

constexpr int kVersion = 1;  // the protocol's; the scripts check it

// Writes into a fixed buffer; ok turns false when something didn't fit.
struct Out {
    char* p;
    size_t cap, n = 0;
    bool ok = true;
    void raw(const char* s, size_t l) {
        if (!ok || n + l >= cap) { ok = false; return; }
        memcpy(p + n, s, l), n += l, p[n] = 0;
    }
    void raw(const char* s) { raw(s, strlen(s)); }
    void str(const char* s) {
        raw("\"", 1);
        for (; *s; s++) {
            const unsigned char c = static_cast<unsigned char>(*s);
            char e[8];
            if (c == '"' || c == '\\') e[0] = '\\', e[1] = static_cast<char>(c), e[2] = 0;
            else if (c == '\n') strcpy_s(e, "\\n");
            else if (c < 0x20) snprintf(e, sizeof(e), "\\u%04x", c);
            else e[0] = static_cast<char>(c), e[1] = 0;
            raw(e);
        }
        raw("\"", 1);
    }
    void num(long long v) {
        char b[24];
        snprintf(b, sizeof(b), "%lld", v);
        raw(b);
    }
    void field(const char* name, const char* value) { raw("\""), raw(name), raw("\":"), str(value); }
};

// {"v":1,"mod":"ViceGarage","version":"0.3.3","order":0,"rows":[{"label":..,"state":..,"value":..,"note":..,"select":..,"ask":..,
// "change":true,"slider":true,"place":4}]}. With pages also "pages":true,"page":7,"focus":3,"title":..,"said":.., and "open":true for a row that
// leads to another; there what is empty is left out. Its length, or 0 when it doesn't fit in cap.
struct Word { const char *from, *to; };  // one of the app's own texts in the game's language
// With words, "words":{"No":"..",..} follows the rows.
inline size_t sectionJson(const Section& s, const Row* rows, int32_t count, char* out, size_t cap, const Word* words = nullptr, int32_t wordCount = 0) {
    Out o{out, cap};
    o.raw("{\"v\":"), o.num(kVersion), o.raw(","), o.field("mod", s.name), o.raw(","), o.field("version", s.version);
    o.raw(",\"order\":"), o.num(s.order);
    if (s.pages) {
        o.raw(",\"pages\":true,\"page\":"), o.num(s.page), o.raw(",\"focus\":"), o.num(s.focus), o.raw(","), o.field("title", s.title), o.raw(","), o.field("said", s.said);
    }
    o.raw(",\"rows\":[");
    for (int32_t i = 0; i < count; i++) {
        const Row& r = rows[i];
        o.raw(i ? ",{" : "{");
        if (s.pages) {
            const auto some = [&](const char* name, const char* value) {
                if (*value) o.raw(","), o.field(name, value);
            };
            o.field("label", r.label), some("state", r.state), some("value", r.value), some("note", r.note);
            if (r.does & kCanSelect) some("select", r.select), some("ask", r.ask);
            o.raw(r.does & kOpens ? ",\"open\":true}" : "}");
            continue;
        }
        o.field("label", r.label), o.raw(","), o.field("state", r.state), o.raw(","), o.field("value", r.value), o.raw(",");
        o.field("note", r.note), o.raw(",");
        o.field("select", r.does & kCanSelect ? r.select : ""), o.raw(","), o.field("ask", r.does & kCanSelect ? r.ask : "");
        o.raw(r.does & kCanChange ? ",\"change\":true" : ",\"change\":false");
        if (r.does & kCanChange && r.does & kSlider) o.raw(",\"slider\":true,\"place\":"), o.num(r.place < 0 ? 0 : r.place > 10 ? 10 : r.place);
        else if (r.does & kCanChange && r.options[0]) o.raw(","), o.field("options", r.options);
        o.raw("}");
    }
    o.raw("]");
    for (int32_t i = 0; i < wordCount; i++) o.raw(i ? "," : ",\"words\":{"), o.str(words[i].from), o.raw(":"), o.str(words[i].to);
    o.raw(wordCount ? "}}" : "}");
    return o.ok ? o.n : 0;
}

// The value of "name" in a flat JSON object: where it starts (after the quote of a string), or null.
inline const char* find(const char* json, size_t len, const char* name, bool string) {
    const size_t nl = strlen(name);
    for (size_t i = 0; i + nl + 2 < len; i++) {
        if (json[i] != '"' || strncmp(json + i + 1, name, nl) || json[i + 1 + nl] != '"') continue;
        size_t j = i + nl + 2;
        while (j < len && (json[j] == ' ' || json[j] == '\t')) j++;
        if (j >= len || json[j++] != ':') continue;
        while (j < len && (json[j] == ' ' || json[j] == '\t')) j++;
        if (j >= len) return nullptr;
        if (string) return json[j] == '"' ? json + j + 1 : nullptr;
        return json + j;
    }
    return nullptr;
}

// A plain string value (no escapes in it) into to. False when it's missing, has an escape or is too long.
template <size_t N>
bool text(const char* json, size_t len, const char* name, char (&to)[N]) {
    const char* at = find(json, len, name, true);
    if (!at) return false;
    const char* end = json + len;
    size_t n = 0;
    for (; at < end && *at != '"'; at++) {
        if (*at == '\\' || n + 1 >= N) return false;
        to[n++] = *at;
    }
    to[n] = 0;
    return at < end;
}

// {"v":1,"mod":"X"}: mine, here and gone.
inline bool readMod(const char* json, size_t len, char (&mod)[32]) { return text(json, len, "mod", mod); }

struct Press {
    char mod[32];
    int32_t row, key;
};
// {"v":1,"mod":"ViceGarage","row":3,"key":"right"} (row may come as 3.0: Luau's numbers are doubles). key: left, right or enter; back and open for a section with pages.
inline bool readPress(const char* json, size_t len, Press& p) {
    char key[16];
    if (!readMod(json, len, p.mod) || !text(json, len, "key", key)) return false;
    const char* at = find(json, len, "row", false);
    if (!at || *at < '0' || *at > '9') return false;
    p.row = static_cast<int32_t>(strtol(at, nullptr, 10));
    p.key = !strcmp(key, "left") ? kLeft : !strcmp(key, "right") ? kRight : !strcmp(key, "enter") ? kSelect : !strcmp(key, "back") ? kBack : !strcmp(key, "open") ? kOpen : kNone;
    return p.key != kNone;
}

}  // namespace family::wire
