// The mod's texts in the game's language. The English text is the key: lang/<language>.json holds {"English text": "translation"}, and a
// text that isn't in it, or a language without a file, stays English. The same file in every mod of the ViceGarage family.
#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <initializer_list>
#include <string>

namespace words {

bool look();  // from the mod's script, now and then: follows the game's language. True: it is another one now
const char* get(const char* text);
uint32_t language();  // the game's, as look() saw it last; 0: not yet

// A table of texts read from a language file. No allocation, nothing of Windows: the tests use it as it is.
struct Table {
    static constexpr int kMost = 1536;
    static constexpr size_t kRoom = 128 * 1024;
    const char* from[kMost];
    const char* to[kMost];
    char all[kRoom];
    int count = 0;
    bool read(const char* json, size_t len);  // false: not a flat object of strings, or too big; the table is empty then
    const char* find(const char* text) const {
        for (int i = 0; i < count; i++)
            if (!strcmp(from[i], text)) return to[i];
        return nullptr;
    }
};

// How much of s fits in room bytes without cutting a letter in two.
inline size_t whole(const char* s, size_t l, size_t room) {
    if (l <= room) return l;
    while (room && (static_cast<unsigned char>(s[room]) & 0xC0) == 0x80) room--;
    return room;
}

// Every letter of the texts given that the UI kit's own font lacks, each once. VISE draws those into a picture, and draws it anew when one more is asked for, letting go of the
// old one at once: with text on the screen the game can stop then (B-127). So all of them are asked for before a menu opens.
class Letters {
public:
    static constexpr int kMost = 900;  // VISE takes 1024 from all mods together
    void add(const char* s) {
        while (*s) {
            size_t n = 1;
            const unsigned char c = static_cast<unsigned char>(*s);
            if (c >= 0x80)
                while ((static_cast<unsigned char>(s[n]) & 0xC0) == 0x80 && n < 4) n++;
            if (c >= 0xC4 && n > 1 && n < 4 && count_ < kMost && !has(s, n)) memcpy(each_[count_], s, n), each_[count_++][n] = 0;  // below C4: Latin-1, in the font
            s += n;
        }
    }
    void add(const Table& t) {
        for (int i = 0; i < t.count; i++) add(t.to[i]);
    }
    int count() const { return count_; }
    std::string text() const {
        std::string s;
        for (int i = 0; i < count_; i++) s += each_[i];
        return s;
    }

private:
    bool has(const char* s, size_t n) const {
        for (int i = 0; i < count_; i++)
            if (!strncmp(each_[i], s, n) && !each_[i][n]) return true;
        return false;
    }
    char each_[kMost][4] = {};
    int count_ = 0;
};
void letters(Letters& to);  // those of all our texts in the game's language

struct Part { const char* name; const char* value; };
// "Get {lot} for free?" with its parts filled in. A name that isn't among the parts stays as it is: a slip in a translation shows, and
// does no harm.
inline void fill(char* out, size_t cap, const char* text, std::initializer_list<Part> parts = {}) {
    size_t n = 0;
    const auto put = [&](const char* s, size_t l) {
        const size_t fits = whole(s, l, cap - 1 - n);
        memcpy(out + n, s, fits), n += fits, out[n] = 0;
        return fits == l;
    };
    out[0] = 0;
    while (*text) {
        const char* open = strchr(text, '{');
        const char* shut = open ? strchr(open, '}') : nullptr;
        const Part* is = nullptr;
        if (shut)
            for (const Part& p : parts)
                if (strlen(p.name) == static_cast<size_t>(shut - open - 1) && !strncmp(p.name, open + 1, strlen(p.name))) is = &p;
        const char* end = is ? open : open ? open + 1 : text + strlen(text);
        if (!put(text, static_cast<size_t>(end - text))) return;
        if (is && !put(is->value, strlen(is->value))) return;
        text = is ? shut + 1 : end;
    }
}
template <size_t N>
void fill(char (&out)[N], const char* text, std::initializer_list<Part> parts = {}) { fill(out, N, text, parts); }

inline std::string filled(const char* text, std::initializer_list<Part> parts = {}) {
    char b[800];
    fill(b, sizeof(b), text, parts);
    return b;
}

// A whole number as a part's value.
struct Number {
    char s[24];
    Number(long long v) {
        char b[24];
        int i = 23, k = 0;
        unsigned long long u = v < 0 ? 0ull - static_cast<unsigned long long>(v) : static_cast<unsigned long long>(v);
        b[i] = 0;
        do b[--i] = static_cast<char>('0' + u % 10);
        while (u /= 10);
        if (v < 0) s[k++] = '-';
        memcpy(s + k, b + i, 24 - i);
    }
    operator const char*() const { return s; }
};

}  // namespace words

// Marks a text to translate: lang/en.json lists these. EN: stays English here and is translated where it is shown, by words::get.
#define EN(text) text
#define TR(text) words::get(text)
