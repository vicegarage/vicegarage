#include "realty.h"

#include <windows.h>

#include <atomic>
#include <cstring>

#include "favourites.h"
#include "game.h"
#include "host.h"
#include "lots.h"
#include "pictures.h"
#include "property_rules.h"
#include "rows.h"

// How it works: the app keeps a record of each property in its list. For one that isn't the player's own it shows a "Buy" line above the
// other two. An owned lot of ours gets that line too, with words of its own (names.cpp): when the app tells its screen whether the line is
// shown, the answer becomes yes. A press on it sets the order, and the app hears only that the line has the focus: the lines
// stay open, as after "Set destination". A record also names the picture its screen shows; a new one is put there the same way. Buying an owned lot is never passed on to the game, whatever the app asks.
namespace realty {
namespace {

struct Call { uint64_t* args; uint64_t* ret; int32_t argc, retc; };
using Native = void (*)(Call*);
struct Hook { uint32_t at, len; uint64_t sum; };
constexpr Hook kField{0x1517F10, 16, 0x139B8EB661D30F6Cull}, kBuy{0x3E899A0, 16, 0xECF848C6571A3816ull}, kMessage{0x44D1130, 16, 0x3905B7E12BB2C9A8ull};
Native o_buy;
void (*o_field)(uint8_t* field);
bool (*o_message)(uint32_t channel, uint32_t* out);

constexpr uint32_t kPlace = 0x18, kPicture = 0x48, kRecordSize = 0x80;
constexpr uint32_t kList = 0x38, kLinesOpen = 0x60, kBuyShown = 0x61;  // of the app itself
constexpr uint32_t kRoom = 64;
constexpr ULONGLONG kOpening = 2000;  // ms after a property was selected in which its lines open
constexpr uint32_t kSelected = 0xB841988C, kProperties = 0x45021B6F, kBuyLine = 0x7AD19407, kFocus = 0x984750E7, kPhone = 0xC44A10D7;  // a message of the phone's screen: what happened, which one, in which list

bool (*g_isOwned)(int);
void (*g_first)(int);
std::atomic<uint8_t*> g_app{nullptr};  // what the app keeps its state in
std::atomic<int> g_pick{-1};      // the number of the property the player selected last
std::atomic<ULONGLONG> g_pickedAt{0};
std::atomic<int> g_open{-1};      // the owned lot whose lines are open

std::atomic<bool> g_fresh{false};  // a lot has another picture

// The record of that number in the app's list, copied to w. Null when this isn't a list of the realty app's.
uint8_t* recordOf(uint8_t* list, uint32_t i, uint32_t (&w)[kRecordSize / 4]) {
    uint8_t *d = nullptr, *e = nullptr, *r = nullptr, *first = nullptr;
    uint32_t n = 0;
    uint64_t kind = 0, mine = 0;
    const bool is = list && rows::copy(&d, list + 8, 8) && d && rows::copy(&n, d + 0x18, 4) && n <= kRoom && i < n &&
                    rows::copy(&e, d + 0x28 + 8 * i, 8) && e && rows::copy(&r, e + 8, 8) && r && rows::copy(w, r, sizeof(w)) &&
                    rows::copy(&e, d + 0x28, 8) && e && rows::copy(&first, e + 8, 8) && first && rows::copy(&kind, first, 8);
    memcpy(&mine, w, 8);
    return is && lots::sameKind(kind, mine) ? r : nullptr;
}
uint32_t placeOf(uint8_t* list, uint32_t i) {
    uint32_t w[kRecordSize / 4];
    return recordOf(list, i, w) ? w[kPlace / 4] : 0;
}

void showPictures() {  // from the app's script, as when it changes a picture itself
    uint8_t *app = g_app, *list = nullptr;
    uint32_t w[kRecordSize / 4];
    if (!app || !rows::copy(&list, app + kList, 8)) return;
    for (uint32_t i = 0; uint8_t* record = recordOf(list, i, w); i++) {
        const int lot = lots::byPlace(w[kPlace / 4]);
        const uint32_t* name = lot >= 0 ? pictures::nameOf(lot) : nullptr;
        if (name && memcmp(name, &w[kPicture / 4], 8) && rows::copy(record + kPicture, name, 8)) o_field(record + kPicture);
    }
}

// The app has changed something its screen shows. Asked for every app's, so first what costs nothing.
void hkField(uint8_t* field) {
    const int pick = g_pick;
    uint8_t shown[2], *list = nullptr;
    if (pick >= 0 && (reinterpret_cast<uintptr_t>(field) & 7) == (kBuyShown & 7) && (field - kBuyShown == g_app || GetTickCount64() - g_pickedAt < kOpening) && rows::copy(shown, field - 1, 2) && rows::copy(&list, field - kBuyShown + kList, 8)) {
        uint8_t* const app = field - kBuyShown;
        if (const int lot = lots::byPlace(placeOf(list, pick)); lot >= 0) {  // a lot's own number: no other list has it there
            const uint8_t yes = 1;
            if (g_app.exchange(app) != app) game::logf("the realty app is at %p", static_cast<void*>(app));
            g_open = shown[0] == 1 && shown[1] <= 1 && g_isOwned(lot) && rows::copy(field, &yes, 1) ? lot : -1;
        } else if (app == g_app) {
            g_open = -1;
        }
    }
    o_field(field);
}

// A press on one of the lines comes as two messages, the line's and the property's behind it, in either order. When "Set Priority" was
// pressed the app hears instead, for both, that the line has the focus: the property's alone would open the lines once more on top.
// A press on any other line goes to the app as it is. However late the property's comes, it belongs to the line's: every new press, Back
// too, starts with a selection of its own. By the clock it went wrong when the game was slow: the app took it for a press on "Buy".
int pickedLot() {  // the owned lot the player selected last, -1 when it was something else
    uint8_t *app = g_app, *list = nullptr;
    const int pick = g_pick;
    const int lot = pick >= 0 && app && rows::copy(&list, app + kList, 8) ? lots::byPlace(placeOf(list, pick)) : -1;
    return lot >= 0 && g_isOwned(lot) ? lot : -1;
}
bool hkMessage(uint32_t channel, uint32_t* out) {
    static int expected = -1;  // the property whose message is still to come. The game's scripts all run on one thread
    if (channel == kPhone && g_fresh.exchange(false)) showPictures();
    const bool r = o_message(channel, out);
    uint32_t m[3];
    if (!r || channel != kPhone || favourites::message(out) || !rows::copy(m, out, sizeof(m)) || m[0] != kSelected) return r;
    const bool second = m[2] == kProperties && expected >= 0 && expected == static_cast<int>(m[1]);
    expected = -1;
    if (m[2] != kProperties && m[2] != kBuyLine) return r;
    if (m[2] == kProperties && !second) {
        g_pick = m[1] < kRoom ? static_cast<int>(m[1]) : -1;
        g_pickedAt = GetTickCount64();
        g_open = -1;  // its lines say for themselves
        return r;
    }
    const int lot = pickedLot();
    if (lot < 0) return r;
    const uint32_t focus[8] = {kFocus, 0, kBuyLine};
    if (rows::copy(out, focus, sizeof(focus)) && !second) expected = g_pick, g_first(lot);
    return r;
}

void hkBuy(Call* c) {
    uint32_t item = 0;
    if (c->argc >= 2 && rows::copy(&item, reinterpret_cast<uint8_t*>(c->args[1]) + 0x14, 4)) {
        const int lot = lots::byItem(item);
        if (lot >= 0 && g_isOwned(lot)) {
            if (c->ret && c->retc) c->ret[0] = 0;
            return g_first(lot);
        }
    }
    o_buy(c);
}

}  // namespace

const char* add(uint8_t* gameBase, bool (*owned)(int), void (*first)(int)) {
    g_isOwned = owned, g_first = first;
    for (const Hook& h : {kField, kBuy, kMessage}) {
        uint8_t code[16];
        if (!rows::copy(code, gameBase + h.at, h.len) || rules::checksum(code, h.len) != h.sum) return "another mod uses the same game code";
    }
    if (const char* why = host::hook(kBuy.at, reinterpret_cast<void*>(&hkBuy), reinterpret_cast<void**>(&o_buy))) return why;  // first: the line never without it
    if (const char* why = host::hook(kMessage.at, reinterpret_cast<void*>(&hkMessage), reinterpret_cast<void**>(&o_message))) return why;
    return host::hook(kField.at, reinterpret_cast<void*>(&hkField), reinterpret_cast<void**>(&o_field));
}

bool priorityLine() { return g_open >= 0; }
void changed(uint8_t* field) {
    if (o_field) o_field(field);
}
void pictureChanged() { g_fresh = true; }

}  // namespace realty
