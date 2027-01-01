// The Wii U's form of the engine's rac/texture_packs/gs.h: no PCSX2 texture pack on the console (packs.h beside it)
#pragma once
#include "packs.h"

namespace rac::packs {
template<class Primitive> void draw(Primitive&) {}
} // namespace rac::packs
