// The native calls about vehicles and characters that more than one part of the mod makes. Script only.
#pragma once
#include <cstdint>
#include <cstring>

#include "host.h"

namespace calls {

struct Handle {
    uint64_t a = 0, b = 0;
    explicit operator bool() const { return a || b; }
    bool operator==(const Handle& o) const { return a == o.a && b == o.b; }
};
struct Vec { float x = 0, y = 0, z = 0; };

inline uint64_t s32(uint32_t v) { return static_cast<uint64_t>(static_cast<int64_t>(static_cast<int32_t>(v))); }
inline uint64_t bits(float v) { uint32_t u; memcpy(&u, &v, 4); return u; }
inline uint64_t two(float x, float y) { return bits(x) | bits(y) << 32; }

inline Handle player() { Handle h; h.a = host::native(0x6471F11FF69D8A77ull, {}, &h.b); return h; }                                         // PLAYER_PED_ID
inline Handle vehicleOf(const Handle& ped) { Handle h; h.a = host::native(0xE5D157829F6B52FEull, {ped.a, ped.b, 0}, &h.b); return h; }  // GET_VEHICLE_PED_IS_USING
inline bool exists(const Handle& h) { return h && (host::native(0xD1F0E9882BD42914ull, {h.a, h.b}) & 0xFF); }                             // DOES_ENTITY_EXIST
inline uint64_t modelOf(const Handle& h) { return host::native(0x6DEF2C9A2589560Cull, {h.a, h.b}); }                                      // GET_ENTITY_MODEL
inline Vec position(const Handle& h) {  // GET_ENTITY_COORDS
    uint64_t z = 0;
    const uint64_t xy = host::native(0x6C660BB25792A0F9ull, {h.a, h.b, 0}, &z);
    Vec v;
    memcpy(&v.x, &xy, 8), memcpy(&v.z, &z, 4);
    return v;
}
inline float speed(const Handle& h) {  // GET_ENTITY_SPEED, m/s
    const uint32_t u = static_cast<uint32_t>(host::native(0x5ACC207E04945AEFull, {h.a, h.b}));
    float v;
    memcpy(&v, &u, 4);
    return v;
}
inline bool drives(const Handle& ped, const Handle& v) {  // GET_DRIVER_OF_VEHICLE
    Handle h;
    h.a = host::native(0x9C8175D8D69C4A3Eull, {v.a, v.b}, &h.b);
    return h == ped;
}
// The vehicles round there. Never GET_CLOSEST_VEHICLE: it looks into each one, and one that is just being made or taken away makes it fail with the
// game's lock in its hand, so that the game stands still for good. This only lists them.
template <class Each>
void vehiclesNear(float x, float y, float radius, Each each) {
    const uint64_t set = static_cast<uint32_t>(host::native(0xCCDFF9A55E50E9F7ull, {0}));  // CREATE_ITEMSET
    if (!set) return;
    const uint32_t n = static_cast<uint32_t>(host::native(0xF9ACE1E1A64A83B4ull, {two(x, y), bits(0), bits(radius), set, 2}));  // _GET_ENTITIES_NEAR_POINT: vehicles
    for (uint32_t i = 0; i < n && i < 256; i++) {
        Handle h;
        h.a = host::native(0xE8C8E64C1A873751ull, {static_cast<uint32_t>(host::native(0xF05489EDD8A5D1D3ull, {i, set}))}, &h.b);  // _GET_VEHICLE_FROM_INDEXED_ITEM, GET_INDEXED_ITEM_IN_ITEMSET
        if (exists(h)) each(h);
    }
    host::native(0xEFAB646D8ED43960ull, {set});  // DESTROY_ITEMSET
}

}  // namespace calls
