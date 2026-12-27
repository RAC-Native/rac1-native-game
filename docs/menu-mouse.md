# The mouse in the menus

The main menu, the pause menu and its pages, Options and its grids, the save slots and the Vendor work with the mouse. The
shared part (pointer, items, capture, cursor, and why) is the engine's [menu-pointer.md](../engine/docs/menu-pointer.md);
this page is R&C1's side: `src/host/menu_pointer.h`, `src/game/enhance/menu_pointer.cpp`.

| Mouse | Menus | Vendor |
|---|---|---|
| over an item | chosen | |
| left click | Cross on the item (Circle / Triangle on a question's two answers) | an entry: brought to the cursor, then bought; the quantity's `<` `>`; the box or the prompt: Cross |
| right click | Triangle | Triangle |
| wheel | Up / Down (the planet map: L1 / R1; the Sketchbook and the Epilogue: a page) | Left / Right |
| held on a volume's bar | the volume | |

"Press Start" and the full-screen messages take a click anywhere. Keys and pads work as before, and the first one pressed
hides the pointer until the mouse moves.

## How

- Each widget's draw registers the boxes of what it draws (`item`, `button`, `slider`), in its own pixels: the list
  (`menu_button_draw`), the texts' list, the icon lists and grids, the quick select ring, the settings and switches, the sound
  page, the save slots, the quit page, the lines that name a button ("X Select file", "O Yes": a click presses it), the Options grids, the Vendor's list, prompt and quantity box.
- `frame()` runs just before the page's update. It sets the widget's selection (or asks the game's own change of focus,
  page +0x80, for a widget the pad could reach by its links) and puts Cross, Triangle, Up or Down in pad 1's presses of that
  frame (+0x1a4, +0x1b4, +0x1c4: rebuilt by `pad_build` each frame). The widget's own update does the rest; `was()` gives it the
  selection from before, so the sound and what follows a move (the ship's planet) are its own.
- The host (`host_input_poll`) frees the mouse while `open()` (a menu ran in the last 200 ms), and takes it again when the menu
  closes if the game had it or if it was clicked there. Left, right and the wheel are then the pointer's, not their
  bindings; during a rebinding they are the rebinding's. The other mouse buttons keep their bindings.
- Options > Controls > Mouse > **Mouse in Menus** (On; `menu_mouse` in `controls.txt`, player 1's) turns all of it off: `open()` is
  then false, no pointer shows, and the mouse keeps its capture and its bindings in the menus, as before.
- Off with several players (`mp::players_on()`): net play's menus are pages of their own, already clickable. On again in the
  pause menu, the map and the Vendor a player opens alone online (`g_menu_room`, `src/game/net/room_menu.cpp`): they run on this
  machine's own copy of the game's memory, so the presses never reach the shared world. A menu that is everybody's (one
  computer's split screen, a Vendor shared with a 0.9.x player) keeps the pads and keys only.

Nothing is written to the game's memory while the mouse is not used, so the traces of a run are the same.

## Testing

`RAC1_SIM_POINTER=<n>:<x>,<y>[l|r|u|d|p|o];...` (or `<n>:@<k>...` / `<n>:#<k>...`, the middle of the page's k-th item / button) plays a mouse in a headless run: at the menus' n-th frame the pointer is at x, y of
the 512-wide frame, then clicks (l), right-clicks (r), turns the wheel (u, d), presses (p) or lets go (o). `RAC1_POINTER_LOG=1`
prints each page's items and what the pointer did.
