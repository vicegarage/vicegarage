// The ViceGarage app on the game's phone, shared by all mods of the ViceGarage family. Every one of them has this same file, family.cpp,
// family_wire.h and app.luau. Each mod writes its own copy of app.luau (with its name on top) into VISE's scripts folder; the scripts
// agree which one of them shows the app, and every mod hands it its section over VISE's event bus (family_wire.h has the JSON).
#pragma once
#include <cstdint>

namespace family {

enum Key : int32_t { kNone, kUp, kDown, kLeft, kRight, kSelect, kBack, kOpen };  // kOpen: the section with pages has come into view
// What a row does: something on Select, another value on Left and Right, whether that value is drawn as a slider at place, and whether Select
// leads to another page of the section.
enum : uint32_t { kCanSelect = 1, kCanChange = 2, kSlider = 4, kOpens = 8 };

struct Row {
    uint32_t size, does;
    char label[96], state[128], value[64];  // left, middle and right on the line. All with room for longer languages than English
    char note[480];                        // under the list while the row has the focus
    char select[96];                       // what Select does, in a few words
    char ask[480];                         // the question before Select does it, empty for none
    int32_t place;                         // with kSlider: 0..10, where the value stands
    char options[192];                     // with kCanChange and no kSlider: every value Right steps through, in order, split by '|'
};
struct Section {
    uint32_t size;
    int32_t order;  // the smaller, the higher up
    char name[32], version[24];
    // Called from VISE's script thread. row is the number in this section.
    int32_t (*rows)(Row* out, int32_t room);
    void (*press)(int32_t row, int32_t key);  // kLeft, kRight or kSelect, the question answered with yes
    // A section with pages of its own: rows gives those of the page shown now, and press also hears kBack (while title is not empty) and kOpen,
    // both with row 0. It is sent only after changed(). page: another number for every page; focus: the row it starts on; said: a line at the bottom.
    bool pages = false;
    int32_t page = 0, focus = 0;
    char title[64] = {}, said[120] = {};
};

void join(Section* mine);  // at the start, the mod's own section first, then others of it. Stay where they are until leave
void changed(Section*);    // a section with pages has other rows now. From the mod's script
void keep();               // from the mod's script, every frame
void leave();              // before the mod is unloaded

}  // namespace family
