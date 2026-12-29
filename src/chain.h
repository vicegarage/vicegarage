// Going in front of another mod's hook. Several mods can do it at the same moment, each on a thread of its own: who comes second goes in
// front of the first, and nobody gives up. The same file in every mod of the ViceGarage family.
#pragma once
#include <windows.h>

namespace chain {

// slot: where the jump to the first hook stands. ours: the hook to put there. was: gets the one behind it, before ours can be called.
// Gives what stood there, or 0 when it never held still.
inline LONG64 front(volatile LONG64* slot, LONG64 ours, void** was) {
    for (int tries = 0; tries < 10000; tries++) {
        const LONG64 there = InterlockedCompareExchange64(slot, 0, 0);
        *reinterpret_cast<void* volatile*>(was) = reinterpret_cast<void*>(static_cast<uintptr_t>(there));
        if (InterlockedCompareExchange64(slot, ours, there) == there) return there;
    }
    return 0;
}

}  // namespace chain
