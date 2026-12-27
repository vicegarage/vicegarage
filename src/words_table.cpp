#include "words.h"

namespace words {
namespace {

struct In {
    const char *p, *end;
    bool take(char c) {
        while (p < end && (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n')) p++;
        return p < end && *p == c ? (p++, true) : false;
    }
};
bool hex4(In& in, unsigned& v) {
    v = 0;
    for (int i = 0; i < 4; i++, in.p++) {
        if (in.p >= in.end) return false;
        const char c = *in.p;
        const int d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
        if (d < 0) return false;
        v = v * 16 + static_cast<unsigned>(d);
    }
    return true;
}
bool string(In& in, char* all, size_t& n) {
    const auto add = [&](unsigned c) { return n + 1 < Table::kRoom ? (all[n++] = static_cast<char>(c), true) : false; };
    if (!in.take('"')) return false;
    while (in.p < in.end && *in.p != '"') {
        if (*in.p != '\\') {
            if (!add(static_cast<unsigned char>(*in.p++))) return false;
            continue;
        }
        if (++in.p >= in.end) return false;
        const char c = *in.p++;
        if (c != 'u') {
            if (!add(c == 'n' ? '\n' : c == 't' || c == 'r' ? ' ' : c)) return false;
            continue;
        }
        unsigned v, low;
        if (!hex4(in, v)) return false;
        if (v >= 0xD800 && v < 0xDC00) {  // half of a pair
            if (in.end - in.p < 6 || in.p[0] != '\\' || in.p[1] != 'u') return false;
            in.p += 2;
            if (!hex4(in, low) || low < 0xDC00 || low > 0xDFFF) return false;
            v = 0x10000 + ((v - 0xD800) << 10) + (low - 0xDC00);
        } else if (!v || (v >= 0xDC00 && v < 0xE000)) return false;
        const bool ok = v < 0x80 ? add(v)
                      : v < 0x800 ? add(0xC0 | v >> 6) && add(0x80 | (v & 63))
                      : v < 0x10000 ? add(0xE0 | v >> 12) && add(0x80 | (v >> 6 & 63)) && add(0x80 | (v & 63))
                                    : add(0xF0 | v >> 18) && add(0x80 | (v >> 12 & 63)) && add(0x80 | (v >> 6 & 63)) && add(0x80 | (v & 63));
        if (!ok) return false;
    }
    if (in.p >= in.end || n >= Table::kRoom) return false;
    in.p++, all[n++] = 0;
    return true;
}

}  // namespace

bool Table::read(const char* json, size_t len) {
    count = 0;
    In in{json, json + len};
    if (len >= 3 && !memcmp(json, "\xEF\xBB\xBF", 3)) in.p += 3;
    int k = 0;
    size_t n = 0;
    if (!in.take('{')) return false;
    if (!in.take('}')) {
        do {
            if (k == kMost) return false;
            from[k] = all + n;
            if (!string(in, all, n) || !in.take(':')) return false;
            to[k] = all + n;
            if (!string(in, all, n)) return false;
            if (*to[k]) k++;  // an empty one is not translated yet
        } while (in.take(','));
        if (!in.take('}')) return false;
    }
    count = k;
    return true;
}

}  // namespace words
