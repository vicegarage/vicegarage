// Reading and writing the game's tables.
#pragma once
#include <windows.h>

#include <cstdint>
#include <cstring>

namespace rows {

// The call goes by way of a pointer that is read every time: Clang turns a plain memcpy of a few bytes into a bare read, which its __try does not cover.
inline void* (*volatile g_memcpy)(void*, const void*, size_t) = memcpy;
__declspec(noinline) inline bool copy(void* d, const void* s, size_t n) {
    __try {
        g_memcpy(d, s, n);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
inline uint8_t* memory(size_t n) { return static_cast<uint8_t*>(VirtualAlloc(nullptr, n, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE)); }
inline void release(void* p) { VirtualFree(p, 0, MEM_RELEASE); }
template <class T> T& at(uint8_t* p) { return *reinterpret_cast<T*>(p); }

// A longer list in place of the game's. The list first, then the count: a reader in between sees a good one, a few rows short.
inline void publish(uint8_t* list, uint8_t* count, void* longer, int n) {
    InterlockedExchange64(&at<LONG64>(list), reinterpret_cast<LONG64>(longer));
    InterlockedExchange(&at<LONG>(count), static_cast<LONG>(static_cast<uint32_t>(n) | static_cast<uint32_t>(n) << 16));
}

}  // namespace rows
