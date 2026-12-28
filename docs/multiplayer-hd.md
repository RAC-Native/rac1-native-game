# HD multiplayer menus

The in-game path is **Options → Display → HD Menus** (`grid_menus`). It is shared
with the Options grid. With the switch off, the existing Multiplayer pages,
keyboard and overlay keep their usual controls. The developer build needs
`RAC1_NET_LOBBY=ON` and an engine that provides `rac/ui/mp.h`.

## Where the panel lives

* In `title_menu_draw`, after the title set and its camera, one call to
  `mp_menu_surface(MS)` lets a host page take the place of the menu mobys.
  `menu_draw` in pause uses the same hook. The hook recognises the existing
  pages by address and list, publishes a page and a row, and registers the
  previous frame's clickable boxes with `menu_pointer`. The usual pointer
  restrictions on multiplayer still apply.
* `mp_page.cpp` includes `mp_hd.inc` at the boundary between the existing host
  actions and input. The host frame owns the browser, room, text editor, chat
  history, kick question and toast queue. Navigation through the old pages,
  New Game, Load Game, leave and the post-game save prompt still belong to the
  existing menu. Selecting a browser row freezes a destination before the
  Join transition. A list refresh cannot change which game the user chose.
* `HdPainter` records a list of host sprites on a 512 × 448 canvas. The small
  font comes from the same read-only decoder as movie subtitles. The extra
  punctuation is drawn from masks. The audio device mixes short menu cues
  from a separate 989snd player using the title bank on the local disc.
* `page_present` in the host draw pass composites the panel after the scene
  capture and before screenshots. The published sprite list is guarded by
  the display lock. The 4:3 canvas is centred in a wide viewport and the HUD
  chat follows the HUD's width. The menu models allocate no EE pages.
* The chat runs with the original menus too: `hd_frame` then keeps the pages and the toasts off.

## Controls

| Place | Control | Action |
| --- | --- | --- |
| Browser | L1 / R1 | Online, LAN, Recent |
| Browser | Square, Select | Open the code field, switch between code and address |
| Browser | Start, Circle | Refresh, change server |
| Host | Left / Right, Up / Down | Pick a mode or change a value, move between fields |
| Host | Start | Choose a new game or a save |
| Lobby | Cross, Square, R1 | Ready or start, copy the host's code, toggle host archive |
| Lobby | Up / Down, Cross | Select a player, ask to remove, confirm with Cross |
| Lobby or pause Multiplayer | R3, L2 / R2 | Write, move through chat history |
| Play | Tap or hold Select | Map on release, chat after 25 held frames |
| Play | Tap T (the assigned chat key) | Write under the small pane, bottom left, with a physical keyboard |
| Play | Hold T | The large chat window |
| Chat | Enter, Esc / Triangle | Send (the small line then closes, the large window stays open), close; the key does not reach the game |
| Chat editor | R3, Left / Right, Cross | Open quick phrases, select and send |
| Chat editor | Right stick, Page Up / Page Down, mouse wheel | Read older or newer messages (Circle: back to the newest) |
| Chat editor | Tab / Select | The game chat and back: the players and their screens beside the game ([multiplayer-screens.md](multiplayer-screens.md)) |
| Editor | L1 / R1, L2 / R2 | Key layers, caret |
| Editor | Square, Triangle, Start | Delete, cancel, confirm |
| Physical keyboard | Tab, arrows, Backspace, Esc, Enter | Code or address, caret, delete, cancel, confirm |

The slash suggestions enumerate the existing command registry. Sending and
command execution use the normal multiplayer entry points. The existing
archive bridge posts a host marker with the server name. The pane localises
it in sequence and strips the certificate fingerprint. A late joiner can
only see the notice while the marker is available in chat history.

## Reproducing a local test

Use the local relay and directory in [the menu test guide](multiplayer-menus.md).
Start two separate profiles with the same game and engine build. Set
`RAC1_MP_LOBBY_WAIT=2` and `RAC1_MP_PAGE_SCRIPT=1:public` on the host. A
title script of `ddx...x...x...x...dx...x` picks Co-op and loads the first
slot. Use `ddx...x...x..rx...dx...x` for Shared. Send Cross again after
the guest is ready. On the guest, `ddx...x...dx.......x....x` selects
Online, the first available game, then Ready. Use `RAC1_SIM_EXTRA` for
gameplay pad segments and `RAC1_SIM_CHAT` for chat lines. Check both logs
for the start tick, the actual Multiplayer page in pause, and desync counts.
