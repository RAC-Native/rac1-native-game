// Short fur on Ratchet (rac-engine docs/fur.md; the engine's rac::fur makes it): which class has which groom
// (data/fur/<name>.txt, our own work; RAC1_FUR_DIR) and how it looks. Options > Graphics >
// Ratchet's Fur (Graphics: Enhanced; on from the preset Medium), or RAC1_FUR. Only the modern renderer (RAC1_MRP) draws it; nothing here
// enters the simulation.
#pragma once

#include <rac/fur/groom.h>
#include <rac/fur/shells.h>

namespace rac1 {
extern int g_fur;  // the option as it is chosen now: 0 off, 1 on (enhance/graphics.cpp, the debug menu, RAC1_FUR)
}
namespace rac1::fur {

// The testing variables
struct Settings {
    float length = 1.0f;  // RAC1_FUR_LENGTH: the grooms' lengths by this
    int most = 24;        // RAC1_FUR_SHELLS: at most this many shells
    rac::fur::Look look;  // RAC1_FUR_LOOK="cell lean root tip vary"
};
// orig: (none) — enhancement: false where the fur is kept off whatever the option says: Direct3D 12 and Metal, until it has been
// seen there (they share Vulkan's path, untested). RAC1_FUR=1 draws it there too, to test it
bool available();
// orig: (none) — enhancement: the option taken for the frame that begins; true when it is not the last frame's (the classes
// drawn then have to be made again, with their hair or without)
bool begin_frame();
// orig: (none) — enhancement: the testing variables, read once
const Settings& settings();
// orig: (none) — enhancement: the groom of a moby class, null without one (or with the fur off)
const rac::fur::Groom* groom_of(int o_class);

}  // namespace rac1::fur
