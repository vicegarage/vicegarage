// VISE's data of mods in the story saves: blobs under names. It reads a name at a load only when it was asked for before, so ask first at the mod's start.
#pragma once
#include <windows.h>

#include <cstddef>

#include "vise.h"
#include "vise/game_ui.hpp"

namespace saves {
constexpr size_t kPiece = 4096;  // the most under one name
// Null when this VISE has none.
inline const vise_gameui_api_v1* api() {
    static vise_gameui_api_v1 api{};
    if (api.size) return &api;
    using Get = int(VISE_CALL*)(void*, uint32_t);
    const HMODULE core = GetModuleHandleW(L"vise_core.dll");
    const auto get = core ? reinterpret_cast<Get>(reinterpret_cast<void*>(GetProcAddress(core, "vise_core_get_gameui_api"))) : nullptr;
    vise_gameui_api_v1 now{};
    if (!get || !get(&now, sizeof(now)) || !now.available || now.size < offsetof(vise_gameui_api_v1, save_data_set) + sizeof(now.save_data_set) || !now.save_data_get || !now.save_data_set) return nullptr;
    api = now;
    return &api;
}
}  // namespace saves
