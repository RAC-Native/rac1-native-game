# Saves

How the game saves, and where the port keeps the saves on a PC.

> **Note:** saving and loading work, but this part may still change. The save files' format, where
> they are kept and their size have not yet been checked by hand, so a later version may move or
> convert them.

## The memory card, as the game sees it

On the PS2 the game saves through Sony's memory card library, `libmc`, which talks to the card
server on the IOP. The port keeps the game's own save code (ported) and replaces the library with a
host stand-in, `src/game/lib/libmc.cpp`: `mc_init`, `mc_get_info`, `mc_open`, `mc_read`, `mc_write`,
`mc_close`, `mc_seek`, `mc_mkdir`, `mc_get_dir`, `mc_chdir`, `mc_delete`, `mc_format`, `mc_sync` and
the rest, each standing in for the library function at its original address. To the game it is a
formatted 8 MB card in port 0, slot 0. Its files are kept in memory and written through to a
directory on the PC, each through a temporary file renamed over the old one (a crash or a full disk never leaves a save
cut short); when the card is inserted, the files already there are read in (a leftover `.tmp` is ignored).
A file that cannot be read then is tried again when the game opens it; until it is read, writing or deleting it answers -5 and the
file stays. With `save0.bin` missing, empty or unreadable the menus show
the five slots as blank and Load fails; the other files stay as they are, and saving into a slot writes only that one. The
game's own operation that makes the save data keeps the files that hold a save.

```mermaid
flowchart LR
    G["The game's save code (ported)<br/>memory_card.cpp, memory_card_ops.cpp,<br/>save_menus.cpp, level_change.cpp"] --> L["libmc stand-in<br/>src/game/lib/libmc.cpp"]
    L --> D["~/.local/share/rac1-native/memcard/<br/>BASCUS-97199RATCHET/"]
    A["advanced.cpp<br/>(the PC settings)"] --> D
```

## What the game writes

The game's save directory is named after the disc's product code, read from the disc's `SYSTEM.CNF`
by `save_names_init` (0x24b410): `BASCUS-97199RATCHET` for the North American disc,
`BESCES-50916RATCHET` for the PAL disc (the two discs' saves are kept apart, as on a console). In it, the card
machine (0x24b690, `src/game/ovl/memory_card_ops.cpp`) writes:

- `icon.sys` and `static.ico`, the icon a PS2's browser shows, copied from the disc;
- `save0.bin` to `save4.bin`, the five save slots;
- a settings file, the game's own options.

**A save slot** holds the sizes of its two kinds of block, then one game block and 20 level blocks,
one per level (`save_blocks_write`, 0x24ce68, in `memory_card_ops.cpp`). Each block is built from a
list of the game's variables to save: the game block from the list at 0x1845c0, the level blocks from
the one at 0x1848c0. Each block carries a 16-bit checksum (`save_checksum`, 0x24cf78, in
`src/game/ovl/level_change.cpp`), written by `save_block_write` (0x24d030) and checked by
`save_block_check` (0x24cff0); a block that fails it is reported as damaged when the slot is read.

**When the game saves:**

- From the menus: the Save and Load pages (`save_menus.cpp`) and the new game's slot choice
  (`new_game_slots_update`, 0x281200).
- On leaving a planet: `level_change_request` (0x24d430, `level_change.cpp`) saves into the slot the
  player chose, if one was chosen.
- From a mod's code: the SDK's `game_save` (ABI 15, [The mod SDK](sdk.md#saving-abi-15)) makes the same save as
  leaving a planet, in play.
- At the start, the boot module checks the card (`boot_card_check`) and shows the PS2's memory card
  screens (game mode 4).

**Checkpoints** are not saves: they live in the game's memory, and dying returns Ratchet to the last
one without touching the card.

## Where the saves are on a PC

The card's directory is, in order of preference:

1. `$RAC1_MEMCARD_DIR`, if set;
2. `$XDG_DATA_HOME/rac1-native/memcard`;
3. `~/.local/share/rac1-native/memcard`.

On Windows, 2 and 3 are `%APPDATA%\rac1-native\memcard`.

(`mc_default_card_dir` in `libmc.cpp`.) So by default the saves are in
`~/.local/share/rac1-native/memcard/BASCUS-97199RATCHET/`. `RAC1_MEMCARD=0` runs without a card
(with `--debug-tools`); an automated headless run only has a card when `RAC1_MEMCARD_DIR` is set.

The files are the ones the game writes, stored as plain files. By default the game itself still reads and writes only
this folder (with `RAC1_SAVE_FORMAT=r1s` its save files go to `.r1s` files instead: below); the converter below moves
saves between it, PS2 memory cards and the port's `.r1s` save files.

## The PC settings next to each save

The port's own settings (see [Settings](settings.md)) travel with the saves without touching the
game's files. Whenever the game writes `save<N>.bin` (a save, a planet change's save, a new game's
first save), `advanced_save_written` writes `save<N>.pc` next to it; whenever the game loads
`save<N>.bin`, `advanced_save_loaded` applies the matching `save<N>.pc` (`src/game/enhance/advanced.cpp`).
The game's own files stay exactly as the game writes them, so the original game would read the
card as before and ignore the extra files.

The format is small and forward compatible, all little-endian:

| Offset | Size | Contents |
|---|---|---|
| 0 | 4 | `R1PC` |
| 4 | 2 | format version (1) |
| 6 | 2 | item count |
| 8 | ... | items: a 2-byte id, a 2-byte size, then the data |

Ids 1 to 5 and 10 are the pause menu's Advanced rows kept with the saves (Quick Select, Aiming, Movement, Fades, Buy All
Ammo; Skip Cutscenes 10); id 37 is the New Game mode (1 Original, 2 Modern; an older save's 3, Experimental, is read as
Modern). Ids 6 and 9 (Vibration, Adaptive Triggers) belong to the machine and are not written; 7 and 8 (the ship selector
and Clank's movement, removed) and 11 (the Voice row, now on the Language page) are ignored when read; 12 (Cut Content)
and 28 (Left-Handed Ratchet), global settings of the main menu, are never written. Id 16 is the Quick Select Rings row; id 0x400 holds quick select rings 2
and 3 and the ring last used ([Advanced](advanced.md#quick-select-rings-1-or-3)); ids 0x200 and 0x300 are the level mods'
and the mods' code's.

Ids 32 to 56 but 37 held the Display and Graphics pages' settings (render resolution, aspect ratio, fit, level of detail,
field of view, the lighting rows, Texture Detail, Shadow Strength, AO Intensity, HUD, Sun Rays, Ambient Particles, Surface
Detail, Grass, the Graphics switch) until 2026-11-02, when the graphics became the machine's settings: they are no longer
written, and a save that has them loads with them read and ignored, the graphics left as they are. None of these ids is
reused. A reader skips ids it does not know and keeps its current value for ids that are missing, so older and newer
versions read each other's files (an older version loading a new save keeps its graphics, as there are none in it). A
save without a `.pc` file keeps the settings as they are.

Each kind of item has an owner, the code that makes it from the game's state and puts it back: the settings
(`advanced.cpp`), the level mods' progress (`level_slots.cpp`), the sessions' (`session_runtime.cpp`), the mods' code's
(`mod_code.cpp`) and the quick select rings (`quick_rings.cpp`). The save system (`src/game/save/save_system.h`) knows the
owners by their chunk (the settings' SETT, the level mods' LMOD, the sessions' SESS, the plugins' PLUG, the rings' QRNG of a
`.r1s`): a save asks each owner in turn to put its items into one list (`ItemList`), written as the `.pc` in the order the
owners put them (the same bytes in both forms), and a load hands each item to the owner that has it and tells every owner
before and after. The card form keeps the `.pc` as it is; the `.r1s` form regroups the items by chunk. Nothing outside an
owner knows an item's layout.

## The saves as `.r1s` files (`RAC1_SAVE_FORMAT=r1s`)

With `RAC1_SAVE_FORMAT=r1s` the running game keeps each save slot as one file, `<saves folder>/save<N>.r1s` (the format:
[the saves' format](formats/README.md); the folder: `$RAC1_SAVES_DIR`, else `saves` in the data folder, as below). Unset,
empty or `card`, the saves stay on the card folder as above; another value is reported once and the card kept. The
`.r1s` form is a test for now: the default does not change.

In this form the game's card machine does not run: the save system (`src/game/save/save_system.h`) answers the
game's Save, Load and New Game pages and the planet change's save itself, as a card that is present, formatted and has
room would, with the same frames and the same words in the game's memory (the traces of a save and of a load are the
card form's). So the card's own screens (no card, an unformatted card, not enough room) and the save directory's making
never come up. For the game's directory of the running disc (`BASCUS-97199RATCHET`, `BESCES-50916RATCHET`):

- the slot lists' summaries come from the `.r1s` files' headers (level, bolts, time, challenge mode, clock);
- a save is read from its `.r1s` into the game (the game's blocks as it wrote them, the blocks' padding bytes too: the
  checksums cover them; the port's items of `SETT`, `LMOD`, `SESS`, `PLUG`, `QRNG`);
- a save written goes into `save<N>.r1s` with the port's items, one file write a save, the file before kept as
  `save<N>.r1s.bak`. A line `[saves] save N stored in ...` says so; when the file cannot be written the game shows its
  error page for a save that failed, and the slot keeps the save before;
- the card folder is never written: neither its `save<N>.bin` / `save<N>.pc` nor its other files (the directory,
  `icon.sys`, `static.ico`, the game's settings file named as the directory, the other directories).

With no card inserted (`RAC1_MEMCARD=0`, or a headless run without `RAC1_MEMCARD_DIR`) the saves are off: the game sees
no card, as in the card form.

**The saves of 0.x versions** are imported at the start, per slot, when the slot has no `save<N>.r1s` (and no `.bak` or
`.tmp` of it) and the card folder has its `save<N>.bin`: the file's sizes, every block's length, end record and checksum
and the record ids (each once in the game's block, the same in all 20 level blocks) are checked, then the save goes into
`save<N>.r1s` with the items of its `save<N>.pc` (the summary marked imported). The card folder's files are left as
they are (an older version still finds them). A damaged save is not imported: the game sees it as it sees it on the
card (a damaged slot), and nothing is written. One line per slot: `[saves] save N imported from ...` or `[saves] save N
not imported from ...: <why>`, then a line with the counts. Once a slot has its `.r1s` the card folder's `save<N>.bin` is
no longer read. A slot that has held a save of the saves folder (imported or saved) gets a marker, `save<N>.used` (one
line of text): it never imports a card folder's save again, so a save deleted stays deleted (the marker is kept when the
slot's save is deleted).

**A write cut short.** A `.r1s` is written to `save<N>.r1s.tmp`, the file before renamed to `save<N>.r1s.bak`, then the
new one renamed to `save<N>.r1s`. If the program stops between the two renames, the next start finds no `save<N>.r1s`:
it takes the `.bak` (the save before), else a `.tmp` that reads whole, with a line. A `.r1s` that cannot be read
(damaged): its `.bak` is taken, with a line; with none (or none readable) the slot is empty, with a line. The damaged
file stays as it is until the slot is saved again.

**A store that fails.** A save that cannot be written (the saves folder not writable or a file standing in its place, a
`save<N>.r1s.tmp` that is a folder, a `save<N>.r1s.bak` that is a folder with something in it) is not stored: one line,
`[saves] save N not stored: <path>: <why>` (or the marker's line below, when the marker is the first step that cannot be done), the game's own error for a save that failed (0x2c, the one the Save page and the
planet change's save show), no crash. The file before is never touched until the new one is whole, so it stays as it was
(a folder that was in the way of a `.tmp` or `.bak` stays too), and the slot keeps the save it had in memory. Once the cause
is gone the next save into the slot works; a `.bak` is then made from the file that was there. With the saves folder
itself unusable, the card folder's older saves are shown (their import is refused with a line) and nothing is written.
A store makes sure of the slot's marker (`save<N>.used`) before it touches the file: a marker that is a regular file
already needs no write; a missing one is written to `save<N>.used.tmp` and renamed. A marker that cannot be written (its
`.tmp` or its own name is a folder, the saves folder cannot be written) fails the store like any other: one line,
`[saves] save N not stored (<path> kept as it was): its marker <path> cannot be written`, the same error as above, the
file before untouched and still the save of the slot. A marker that this store made, followed by a file that cannot be
written, is taken away again, so a failed store never makes a slot look used when it was not before (a marker that was
there stays).

**A card folder with a slot's files missing.** The game makes all five `save<N>.bin` when it makes its directory, so a
missing one comes only from a hand-edited folder. In the r1s form the slot is empty and nothing else changes. In the card
form the game's read of that slot's summary fails (its error 0x16) and its card machine checks the card again; the other
slots' lists and loads are as in the r1s form.

**New Game** writes the disc's default save into its slot like any save, so it becomes a `.r1s`. A slot with no `.r1s`
shows as empty.

`rac1-native --save-list <saves folder>` lists the `.r1s` files; `--save-export` writes one back onto a card (below).

## Converting saves

`rac1-native` converts saves without starting the game (no window, no sound): three commands, given on their own.
Standard output holds only JSON lines, one object a line (the launcher reads them); a failure prints one plain line on
standard error and ends with a non-zero status (2 for a wrong command line). `rac1-native --save-list --help` (or
`--setup --help`) prints the three commands' help.

A **card** is any of:

- a raw PS2 memory card image, an 8 MB `.ps2` file (an emulator's file card, or a card read from a console);
- an emulator's folder memory card (a folder holding `_pcsx2_superblock`, each save directory a sub-folder);
- the port's card folder above (or its game directory itself, `.../memcard/BASCUS-97199RATCHET`);
- for `--save-list` only: a folder of `.r1s` saves, or one `.r1s` file.

The **saves folder** (where `.r1s` files go) is `$RAC1_SAVES_DIR`, else `saves` in the data folder
(`~/.local/share/rac1-native/saves`, `%APPDATA%\rac1-native\saves` on Windows); `--saves-dir <dir>` overrides both.

**`--save-list <card>`** prints one line per save of this game on the card (both regions' directories), e.g.

```json
{"card":"image","dir":"BASCUS-97199RATCHET","slot":0,"region":"ntsc-u","serial":"SCUS-97199","checksums":"good","level":5,"bolts":12345,"play_time":432000,"challenge":0,"clock":"2026-01-15 20:30:00","items":0,"pc":false}
```

`card` is `image`, `folder`, `host` (the port's card folder) or `saves`; `play_time` is in frames (60 a second);
`clock` the time of the save (null when the bytes are not a date); `items` the port's own settings kept with the save
(`save<N>.pc`); `pc` whether the slot has a `save<N>.pc`. A save whose blocks are damaged is listed with
`"checksums":"bad"`, a `why` and null summary fields. For `.r1s` files: `file`, the summary, `items`, `imported` and
`level_mod`.

**`--save-import <card> (--slot N | --all) [--region ntsc-u|pal] [--saves-dir <dir>] [--force]`** turns the card's
`save<N>.bin` (with its `save<N>.pc` when the card is the port's folder) into `<saves folder>/save<N>.r1s`, one line per
save written. When the card holds both regions' directories, `--region` chooses one. Every save asked for is checked
first: a damaged one, or an existing `.r1s` without `--force`, imports nothing. With `--force` the older `.r1s` is kept
as `save<N>.r1s.bak`.

**`--save-export <slot | file.r1s> --card <card> [--slot N] [--region ntsc-u|pal] [--disc <dir>] [--saves-dir <dir>]`**
writes the save back as the game's `save<N>.bin` into the game's directory on the card (slot N: `--slot`, else the
source's). On the port's folder the `save<N>.pc` is written with it (or an older one of that slot removed when the save
has no settings of its own). A card image is never written in place: the new image goes to `<card>.tmp`, the old one
is renamed `<card>.bak`, then the new one takes its name. The region is the save's unless `--region` says otherwise;
a save goes to the other region's directory only when that disc's save lists equal the save's, read from the disc's
extracted folder (`--disc <dir>`, else the setup's `<data>/disc`): its default save, found as the game finds it
(the table of contents' `+0x10` sector and `+0x14` count). The card must already have the game's directory for that
region: the game makes the directory's settings file from its own memory, so on a card without it, save once with the
game (or on the console) first. Close the emulator before exporting to its card: it keeps its own copy in memory.

Examples, on copies:

```
./build/rac1-native --save-list ~/cards/Mcd001.ps2
./build/rac1-native --save-import ~/cards/Mcd001.ps2 --region ntsc-u --all --saves-dir ~/saves-test
./build/rac1-native --save-export 2 --card ~/cards/Mcd001.ps2 --saves-dir ~/saves-test
```

An export has been checked against this project's own card code only (the card's checks, a read back, an image's
error-correcting codes); its acceptance by an emulator or a console has to be tried by hand, on a copy of the card.
