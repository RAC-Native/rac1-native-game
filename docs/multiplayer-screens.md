# The game chat: the players and their screens beside the game

Online only. What it does is the engine's, the same for every game: `docs/game-chat.md` of rac-engine has the tiles, the choices and the
places, `docs/screen-share.md` the ways compared, the qualities, the messages and the limits. Here is what RAC1 does with it.

## For the player

**Opening it.** With the chat open (tap or hold T, or hold Select), **Tab** on the keyboard or a tap of **Select** on the pad goes to the
game chat and back. On the pad, holding Select opens whichever of the two was used last. The game goes on exactly as it does while a
message is written, and what was being written is still there on the way back. The players are also beside the lobby and the pause's
Multiplayer page.

**The tiles.** Each player has one: name, ping, what they last wrote, and their screen. The menu under the game has your own choices on
its first row and, on the second, those of the player the tiles are on. Arrows, D-pad or stick, or the mouse.

| Your choices | |
|---|---|
| Share | your game's picture to the others: not the chat, not the tiles, nothing else of the computer. Off at every start and in every new game |
| I share at | the most it goes at: Automatic, Saver, Low, Medium, High, Best (320x180 to 1280x720) |
| 60 a second | instead of 30, from Medium up |
| I receive at | the most you take of the others', for a slow line or processor |
| Open by itself | whoever shares is shown without asking. Off at first |
| Layout | Beside: the game gets smaller and the tiles are next to it. Windows: the game stays as it is, the screens are windows over it. Hidden |
| Side | right, bottom or left |
| Write | the written chat |

| For a player | |
|---|---|
| Watch / Close | their screen, three at most |
| Enlarge / Make small | it takes the game's place, and your game goes on in your own tile |
| Quality | for that player alone |
| Move | with Windows: arrows or stick, Page Up / Page Down or L1 / R1 for the size, Space or Square for the next corner. The mouse drags a window, sizes it by its free corner and closes it by its cross |
| Remove | the host's |

Enter or X changes a choice, Page Up / Page Down or R1 / L1 a quality, the layout and the side both ways. All of it but Share is kept in
`multiplayer.txt` (`game_chat`, `screens`).

**What really goes** is the lower of the two players' choices, and less when the line or the processor does not keep up. While the menu
is open each tile says it. Through the relay a screen is small whatever was chosen (480x270 at 10 a second at most).

**Who can.** Every mode, planet and disc: it is a picture. The host needs a version with it, or the menu says that theirs has not. Players
with 0.9.x join and play as before, and see nothing of this.

## For the developer

- `src/game/net/mp_game_chat.*`: how it looks, and nothing else. It is given the engine's `GameChat` to read and a picture for each member,
  draws with the pages' `HdPainter` on a canvas 448 high over the whole window, and marks what the mouse may press with `hit(box, chat_action(item))`.
- `src/game/net/mp_screens.*`: the one `GameChat` and its lock (`game_chat()->...`), the picture read for the others and put in its place
  (`screens_present`, called by `page_present` before anything of ours is drawn), the mouse. `screens_page()` is the room left for the pages.
- `src/game/net/net_play.cpp`: the engine's `ScreenShare` lives and ends with the chat (`screens_with_chat_locked`), so it is there in the lobby
  and in the play; `net_play_with_screens` lends it under the session's lock. That lock is taken before the game chat's, never inside it.
  `net_lobby.cpp` offers the capability `engine.screen`, not required.
- `src/game/net/mp_hd.inc`: the menu is the chat's editor in another tab (`HdMenu::menu`): the pad is idle, the keys are its own and nothing
  pauses for the same reason as while a message is written. `panel_pad` turns its input into the engine's calls and does what they give back.
- `src/host/orig_main.cpp`: the cursor is free while the tab is open, or while a message is written with windows open, and is the game's
  again afterwards if it was. The menus' mouse follows them where they are drawn (`page_place`). A picture put in a part of the window is not
  the one kept for the pause (`lazy`).
- The game is drawn as large as ever and made smaller once finished, so nothing of the simulation or of its picture's shape changes. In local
  split screen the shared picture is the whole one, with all its views.

The log says `[mp] HD chat: the Multiplayer tab`, `[mp] screen: shared with the other players`, and every ten seconds while somebody watches what
it costs (`[mp] screen: 412 kbit/s now, ...`).
