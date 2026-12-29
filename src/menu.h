// ViceGarage's section in the family's menu (family.h): how cars are parked and where they go. Prices and free lots are in ViceGarage.ini only.
#pragma once

namespace menu {
void join(const char* version);
// From the script: a lot the ini hands out for free (settings.h, give). The caller hands it out.
bool wanted(int lot);      // to be handed out in this save, and not yet
bool isDone(int lot);  // dealt with since the load
void done(int lot);        // handed out, or given up
void forget();             // another save is loaded
}  // namespace menu
