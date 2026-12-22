#pragma once
// The mouse in the game's own menus (the main menu, the pause menu and its pages, Options' grids, the Vendor): the bridge
// between the engine's rac::ui (its docs/menu-pointer.md) and R&C1's menus; docs/menu-mouse.md. Enhancement: not a port.
// In src/host so that no generated unit depends on it.
//
// The game's thread: each widget's draw registers the boxes of what it draws (item, slider), and frame(), just before the
// page's update, turns what the pointer did into the widget's own selection and into pad 1's presses, so the widget's own
// update does the rest, with its sounds. Nothing changes while the mouse is not touched.
#include <cstdint>
#include <rac/ui/pointer.h>

namespace rac1::menu_pointer {

// --- the host's thread ---
rac::ui::Pointer& pointer();
bool open();       // a menu the pointer works in has run lately (never with Mouse in Menus off: the Controls page, menu_mouse in controls.txt)
bool over_item();  // (the cursor's look)
// Where the frame is in the window, as parts of it (0..1), the menus' width in it and the frame's lines
void view(float x, float y, float w, float h, float xscale, float lines);
rac::ui::Mapping mapping(float window_w, float window_h);

// --- the game's thread ---
void begin();                // the menu's drawing starts: no items yet
void frame(uint32_t ms);     // the menu's state (0x1b9cf0), before its page's update
void vendor_frame();         // the Vendor's screens, before theirs
void answer_frame(uint32_t owner, bool& yes);
void screen_frame(uint32_t accept = 0x40);  // nothing to point at (a message, mode 4; "press start"): a click anywhere is `accept`
// What a widget drew, in its own box's pixels (cut to the box). `action`: pad bits instead of cross, or a kOwn one
void item(uint32_t w, int32_t index, float x, float y, float bw, float bh, uint32_t action = 0);
void button(uint32_t w, float x, float y, float bw, float bh, uint32_t action);
void legend(uint32_t w, uint32_t text, float x, float y, float bw, float bh);  // a line naming a button ("X Select file"): that button
void slider(uint32_t w, int32_t index, float x, float y, float bw, float bh, float track_x, float track_w);
// The same anywhere on the frame, for an owner that is no widget
void item_at(uint32_t owner, int32_t index, float x, float y, float bw, float bh, uint32_t action = 0);
void button_at(uint32_t owner, float x, float y, float bw, float bh, uint32_t action);
// A widget's update: its selection before this frame's, when the pointer has just changed it (else `now`): its sound and
// what follows a move of the selection are then its own
int32_t was(uint32_t w, int32_t now);
// The level a slider is dragged to (0..1), or -1
float dragged(uint32_t w, int32_t index);

constexpr uint32_t kOwn = 0x80000000u;        // an action that is not the pad's
constexpr uint32_t kRing = kOwn | 0x10000u;   // + a place of the quick select's ring
constexpr uint32_t kStyle = kOwn | 0x20000u;  // + a tab of Controls > Style
constexpr uint32_t kMultiplayer = kOwn | 0x40000u;  // + a host-side action
constexpr uint32_t kVendor = kOwn | 0x30000u; // + an entry of the Vendor's list

}  // namespace rac1::menu_pointer
