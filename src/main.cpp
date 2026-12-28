// ViceGarage: a garage of your own in the game's own garage system. A VISE plugin (entry.h).
#include "entry.h"
#include "cars.h"
#include "game.h"
#include "family.h"
#include "host.h"
#include "menu.h"
#include "property.h"
#include "vise.h"

namespace {

constexpr char kVersion[] = "0.6.0";

const char* start() {
    if (!property::supported()) return "this game build isn't supported (1.0.2.1 is needed)";
    if (!property::start()) return "its thread could not be started";
    menu::join(kVersion);
    cars::join(kVersion);
    return nullptr;
}

void stop() {
    family::leave();
    property::stop();
}

void script() {
    game::logf("%s loaded on game build %u", kVersion, host::gameBuild());
    property::script();
}

}  // namespace

const entry::Mod entry::mod{"ViceGarage", kVersion, start, stop, script};

extern "C" __declspec(dllexport) void vise_plugin_start_early(const vise_target_image_info_v1* image) {
    if (image) property::startEarly(reinterpret_cast<uint8_t*>(static_cast<uintptr_t>(image->base_address)), image->coff_timestamp);
}
