// Short fur on Ratchet (rac-engine docs/fur.md; the engine's rac::fur makes it): which class has which groom
// (data/fur/<name>.txt, our own work; RAC1_FUR_DIR) and how it looks. Off unless asked for: RAC1_FUR=1. Only the modern
// renderer (RAC1_MRP) under OpenGL draws it for now; nothing here enters the simulation.
#pragma once

#include <rac/fur/groom.h>
#include <rac/fur/shells.h>

namespace rac1::fur {

struct Settings {
    bool on = false;
    float length = 1.0f;  // RAC1_FUR_LENGTH: the grooms' lengths by this
    int most = 24;        // RAC1_FUR_SHELLS: at most this many shells
    rac::fur::Look look;  // RAC1_FUR_LOOK="cell lean root tip vary"
};
// orig: (none) — enhancement: the settings, read once
const Settings& settings();
// orig: (none) — enhancement: the groom of a moby class, null without one (or with the fur off)
const rac::fur::Groom* groom_of(int o_class);

}  // namespace rac1::fur
