// src/host/host_input.h — forwarding header: the host's controls, what the PC's keyboard, mouse and gamepads press on the PS2
// pad, live in the shared engine now, engine/src/rac/input/host_input.{h,cpp} (rac::host_input, the module `input`; its
// docs/a5.md, "The host's controls"), this file's code apart from names. Here: what RAC1 says of its own controls. The window's side
// (polling, the controller database, the cursor) is in orig_main.cpp, which gives the game its packet (g_host_pad_packet).
// The bindings' file: ~/.config/rac1-native/controls.txt, or RAC1_CONTROLS_FILE's.
#ifndef RAC1_HOST_HOST_INPUT_H
#define RAC1_HOST_HOST_INPUT_H

#include <rac/input/host_input.h>

namespace rac1::host_input {

using namespace ::rac::host_input;  // (not an alias: pad_choose.h adds RAC1's chooser to this namespace)

// orig: (host) what the pad's controls do in RAC1, where known (Cross jumps; Square swings the wrench; Start opens the pause
// menu; L3 shows the HUD): for the Controls page and the comments of controls.txt. No defaults of its own; the vibration's
// strength is not in the file (Options has its row). Given to the engine (set_game) before anything else there.
inline Game rac1_controls() {
    using P = PadControl;
    Game g;
    const auto says = [&g](P c, const char* action) { g.actions[static_cast<std::size_t>(c)] = action; };
    says(P::kL3, "Show the HUD");
    says(P::kStart, "Pause menu");
    says(P::kCross, "Jump");
    says(P::kSquare, "Wrench");
    for (const P c : {P::kLeftStickLeft, P::kLeftStickRight, P::kLeftStickUp, P::kLeftStickDown}) says(c, "Move");
    says(P::kNextItem, "The quick select's next item (its ring's while it is open)");
    says(P::kPrevItem, "The quick select's previous item");
    says(P::kChat, "Write to the other players (online)");
    g.chat = true;
    return g;
}

}  // namespace rac1::host_input

#endif
