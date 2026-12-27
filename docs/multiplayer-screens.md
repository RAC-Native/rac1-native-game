# The other players' screens, and the chat's Multiplayer tab

Online only. The engine does the coding, the network and the windows' behaviour: `docs/screen-share.md` of rac-engine has the ways
compared, the messages and the limits. Here is what RAC1 does with it.

## For the player

**The tab.** Open the chat as always (tap or hold T, or hold Select). **Tab** on the keyboard, or a tap of **Select** on the pad, goes
to the Multiplayer tab and back. It has the mode and the planet, the game's code (the host's, with Copy), and the players with
their ping, their screens and, for the host, Remove. The game goes on exactly as it does while a message is written, and
what was being written is still there on the way back.

**Sharing.** "Share my screen" on the first row. It is off at every start and in every new game. While it is on, a line at the bottom of
the picture says so and how many are watching; the others read "... shares their screen". The same row stops it at once. What
is shared is the game's picture: not the chat, not the menus of the Multiplayer pages, not the others' windows, nothing else of the
computer.

**Watching.** "Watch" on a player's row opens their screen in a window, at most three at a time. "Close" closes it.

| | Keyboard and mouse | Pad |
|---|---|---|
| Move | drag it (while the tab or the chat is open), or Move, then the arrows | Move, then the left stick or the D-pad |
| Size | drag its free corner, or Move, then Page Up / Page Down | Move, then L1 / R1 |
| Next corner | Move, then Space | Move, then Square |
| Close | its cross, or Close | Close |

The windows' places are kept in `multiplayer.txt`.

**Who can.** Every mode, planet and disc: it is a picture. The host needs a version with it, or the row says that theirs has not. Players
with 0.9.x join and play as before, and see nothing of this. Through the relay the picture is smaller (320x180, 6 a second).

## For the developer

- `src/game/net/mp_screens.*`: the choices, the windows' drawing (over the whole window, not the 4:3 of the pages), the mouse on them, and
  the picture read (`screens_present`, called by `page_present` before anything of ours is drawn).
- `src/game/net/net_play.cpp`: the engine's `ScreenShare` lives and ends with the chat (`screens_with_chat_locked`), so it is there in the lobby
  and in the play. `net_lobby.cpp` offers the capability `engine.screen`, not required.
- `src/game/net/mp_hd.inc`: the panel is the chat's editor in another tab (`HdMenu::menu`): the pad is idle, the keys are its own and nothing
  pauses for the same reason as while a message is written. `panel_cells` are its choices, `panel_pad` its input, `panel_view` its picture.
- `src/host/orig_main.cpp`: the cursor is free while the tab is open, or while a message is written with others' screens open, and is the
  game's again afterwards if it was. The panel has the mouse before a window under it.
- The simulation does not know of any of it. In local split screen the shared picture is the whole one, with all its views.
- With an engine before it (`__has_include`), the tab is there without the screens.

The log says `[mp] HD chat: the Multiplayer tab`, `[mp] screen: shared with the other players`, `[mp] screen: member 1's watched`, and every ten
seconds while somebody watches what it costs (`[mp] screen: 412 kbit/s now, ...`).
