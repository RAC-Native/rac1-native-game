// src/host/pad_choose.h — the engine's gamepad chooser (rac-engine rac/pad/choose.h, docs/pad-choose.md) as rac1 shares it:
// one Chooser, the host's (orig_main.cpp: host_state gives it every gamepad each host frame and merges player 1's), read and
// changed by the Controls page's Controller row (each local player's own page) and by the split screen's device choice
// (src/game/net/players.cpp, docs/multiplayer-menus.md G3b), always under its lock (with_chooser).
// RAC1_PAD_CHOOSE: 1 when the engine has the chooser; 0 with an older engine (every pad merged, G3b by joystick number).
#ifndef RAC1_HOST_PAD_CHOOSE_H
#define RAC1_HOST_PAD_CHOOSE_H

#if __has_include(<rac/pad/choose.h>)
#include <rac/pad/choose.h>
#include <functional>
#define RAC1_PAD_CHOOSE 1
namespace rac1::host_input {
// orig: (none) — enhancement: `f` run with the host's chooser, its lock held (any thread)
void with_chooser(const std::function<void(rac::pad::Chooser&)>& f);
}  // namespace rac1::host_input
#else
#define RAC1_PAD_CHOOSE 0
#endif

#endif
