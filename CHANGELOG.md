# Changelog

What changed in each release. Releases are source only: you build the game with `./setup.sh`
(`setup.cmd` on Windows) from your own disc. Issue numbers refer to this repository's issues.

## Unreleased

### Mods
- **A mod can borrow a texture from another Ratchet & Clank game** you have installed: it is read from your own disc of that game, and the mod
  holds no picture. Without that game, Options > Mods says what the mod needs.
- **A mod's long name in Options > Mods** is shortened where it would touch what the row says ("Needs a game", "Off at restart").
- **Giant Clank in Daino's Arena** has his missiles and his energy bomb again, and his challenge can be played more than once (#283).
  After it a friend can still join, and the way to Quartu still has the planet's own data.
- **The worlds inside a mod's level** (Daino's Arena's Kalebo III) have that planet's own paths, cameras and rails: where the mod's
  level was played before anything had read the planet's, they were the mod's. Put right by itself at the next start.
- **Opening the pause menu or the Vendor while a mod's level is still loading its worlds** (Daino's Arena) could freeze or crash the
  game, above all on a slow machine. The worlds now wait until it is closed.

### Multiplayer
- **Duels**: `/duel` in the chat asks the players in your world for a fight; whoever accepts can be hurt by the others' weapons.
  First to five (#283). Not with a player of 0.9.x in the game: `/duel` is refused then, and a duel ends if one joins.
- **The game chat**: the players of your game as tiles beside it, each with their name, ping, last words and screen. With the chat open (T, or
  Select held), Tab or Select goes there and back, without pausing the game; it is also beside the lobby and the Multiplayer page. The
  tiles go right, below or left, the screens can be windows over the game instead, and one can be enlarged while you play in its tile.
  Select no longer scrolls the chat there: the right stick does.
- **Share your screen**: from there a player can show their game to the others, up to 1280x720 at 30 or 60 pictures a second. Who shares
  chooses how good at most, and so does who watches, for everybody or for one player. Off until you turn it on, in every mode, across
  planets and discs. Players of 0.9.x still join, without it.
- **Joining while the host's level starts over** (the host lost all health, for example) no longer removes you with "every player must start on
  the host's planet": the game joins again by itself. The host needs this version; the one who joins can have 0.9.2.
- **Options in your own language**: a guest whose text language is not the host's saw our option pages (Graphics, Controls, Mods, Skins
  and the others) in the host's. They are in the player's own now, as the game's own texts already were.
- **Joining a player on a mod's level** takes you to that level: before, you landed on the original planet it is built on and never met.
  On a mod's level every player needs this version.
- **Flying to a mod's level from the ship** works in an online game too (Daino's Arena): the map closed and nothing happened. In Co-op the
  others see the level's name and vote, and all of them need the mod; in Shared you go alone. A flight that cannot leave is now said in the chat.
- **Playing together on a mod's level with code of its own** (Daino's Arena) stays in step: the mod's running state, its waves and
  challenges too, goes to each player that joins and is compared while you play. A player whose version cannot do it is removed
  there, and the host is told why. In Shared the session's host needs this version too. Who joins during a wave with
  enemies from other planets, or a challenge on the hoverboard or as Giant Clank, plays on alone until it ends. For mod makers: `sync_declare`, SDK ABI 21 (docs/sdk.md).
- **Joining a player in Daino's Arena** no longer fails over and over when one of you had never played there before, or had broken
  crates there that the other had not.
- **Opening your own pause menu in Daino's Arena** online no longer makes the game stop for a moment to put the players back in step.
- **A player who falls with the Bomb Glove, the Mine Glove or the Glove of Doom in hand** could make the game close for everybody a
  moment after coming back. No longer, when every player has this version: with a player of 0.9.x in the game it still can.
- **Two or more players with a European disc**: the weapon in one player's hand could be drawn from what the other had just loaded, and
  changing weapons could make the game close for everybody. Each player has their own, as with the American disc, when every player has
  this version.
- **Near Batalia's torn banners** two players could be put back in step for nothing: one of them saw a banner's sparks and the other did not.
  No longer, when every player has this version.
- **Entering a friend's room in Shared** with a weapon in hand could make your game close at the first picture of their world, and so could
  being put back in step with the others later on. No longer.
- **Players of different languages** no longer fall out of step when somebody speaks: each hears the lines in their own voice language, and the
  scene goes by the host's.
- **Online the game never stops, in Co-op and in Shared**: not for the pause menu, the map, the Vendor or Quick Select, and not when you
  are alone on a planet either. A friend who arrives comes in at once, whatever you are doing. Offline and on one computer nothing changes.
- **Players no longer walk through each other as Ratchet**, as Clank already did not: you stop against another player, on one computer and
  online. Nobody is hurt outside a duel. With a player of 0.9.x in the game it is as in 0.9.x.
- **The mouse works in your own pause menu, map and Vendor online**, as it does alone.
- **The Vendor opens only for the player who uses it**, as the pause menu does, and the others play on. The PDA too. They are the
  game's own screens, over the world that goes on; the Vendor says nothing and a new weapon's demo is not shown.
- **Starting a game from the waiting room** no longer turns the friends away when the host's save has the music or the effects below full
  volume: they were told the game could not start with them and had to join again. Works with a host or a guest on 0.9.x too.
- **Joining a running game** no longer puts the players out of step for a moment. A Wii U that joins a PC is sent much less, too: the host
  no longer sends its own copy of the level's textures, which each machine reads from its disc.
- **Who arrives on a planet where someone already is starts at the planet's own starting point, with full health**: before, it took the
  other player's place and health. With a player of 0.9.x in the game, the arrival is as in 0.9.x.
- **Two or more players ask less of the processor**: what belongs to each player changes hands only when something reads it. On Kerwan
  0.4 ms less a picture with two players, 0.9 with four. It counts on slow machines; nothing looks or plays differently.
- **The buttons in the online pages are whole and in their own colours**: the right third of each picture was cut off, and it took the text's
  yellow or green.

### Graphics
- **Ratchet's skins on the European 2.00 disc** change his body and trousers too: that disc's two textures differ by a few pixels from the other
  discs' and were left as the game's own.
- **More than 60 pictures a second**: Options > Display > Frame Rate Cap above 60 now does something. The game still runs at 60, with the same
  jumps, aim and saves, and the pictures in between carry its motion on: camera, characters, objects, particles, recorded cut scenes. 120, 144, 165,
  240, 360, 480 or the monitor's own rate, 75 and 90 too, always evenly spaced. When the machine cannot keep up it shows fewer and the game
  keeps its speed. Split screen and Game Speed stay at 60.
- **Two skins have new names, chosen by Anya-Thoughtmane**: Toasty is now Kiln and Faded is now Solder. They look the same, and a skin you
  picked stays picked. Between this version and 0.9.x, online, a player who picked one of
  the two is seen as the original Ratchet.
- **Less delay between the pad and the screen with V-Sync on**, above all on a 60 Hz display: the game waits for the display before it reads
  the pad, and keeps one picture waiting to be shown (`RAC1_FRAME_QUEUE=0`: as before).
- **The Trespasser's message shows the left stick again**: the new sharp letters had the two sticks' pictures the wrong way round.
- **After a crash the game asks how to start.** Before, a crash with Vulkan or DirectX 12 sent every later start to OpenGL without a
  word, until you chose the renderer again. Now your renderer stays, and the next start asks: normally, or in safe mode (OpenGL, 4:3,
  low resolution, no added effect) for that time only, with your settings left as they are. Closing the game with Alt+F4 is not a crash.
- **Dynamic Shadows: Full**: with Per-Pixel Lighting, objects cast shadows from the lamps too, and characters receive them, so a
  lamp's light no longer goes through walls and furniture. On in the preset High. In split screen it acts as On (#238, #256).
- **Metal and paint on the wrench, the weapons and the gadgets**: with Per-Pixel Lighting, their steel mirrors the sky and the ground,
  as Clank's does, and their painted parts shine as if lacquered.
- **The same on the robots, the ships, the metal crates, the ammo cans and the mines** of every level.
- **Rilgar's and Pokitaru's seas rise and fall again with Surface Detail**, smoothly: they were held still, and every few seconds
  Ratchet, his wake and the rings on the water went under them.
- **Reactive Water** (Options > Graphics, off by default): the water around Ratchet takes real waves from what moves in it, from
  bombs and from explosions; what lies under is seen bent through them. With Surface Detail on.
- **Ratchet's gloves, boots, straps and helmet look like leather**: with Per-Pixel Lighting they catch the light, along the creases
  painted on them. His fur and his trousers stay as they were.
- **Glass looks like glass**: with Per-Pixel Lighting, the domes, the tubes and the panes of the levels (Kalebo III's most of all)
  reflect the sky, catch the sun and are easier to see at their edges.

### Settings
- **Pause on Focus Loss** (Options > Display, Off by default): the game waits, without sound, while you use another window, as in
  R&C 2 and 3. It never holds an online game or a lobby.
- **Left-Handed Ratchet** (Options > Game Version, Off by default; Advanced with the original lists): a finished cheat that the
  released game carries but never lists. Ratchet holds the wrench, the weapons and the gadgets in his left hand. Not while
  playing online.
- **Game Speed** (Options > Display, x1.00 by default): play slower, down to x0.50, as in R&C 2, or faster, up to x1.20. The
  menus, the cutscenes, the movies and the loads stay at full speed, and the music and the voices keep their pitch. Not while
  playing online.
- **Anti-Aliasing** (Options > Display, Off by default): FXAA smooths the jagged edges of the 3D world, as in R&C 2. The HUD, the
  text and the menus stay sharp.
- **A graphics preset keeps its name after an update**: settings saved at Low, Medium or High showed Custom when the new version's
  presets had gained a row. They now stay at that preset and get what it gained; settings changed by hand keep their picture.
- **The Italian, French, German and Spanish menus have their accents** (Display, Graphics, Controls, Language, Updates, Bug Fixes,
  Mods, Multiplayer): many texts were written without them.
- **"Mods on: 2" is no longer half hidden** in the Options: on those pages it is drawn under the box of the buttons.

### Sound
- **The sound comes back** when the audio device is unplugged and another is there, when the game was started without one, and
  on Linux when the sound server (PulseAudio, PipeWire) restarts. Quitting the game after the server went away no longer hangs.

### Setup and updates
- **When the game crashes, it says so.** A window tells you that the game had to close and where the report is: a text file in
  the `crash-reports` folder beside your saves, with the game's version, your graphics card and driver and where in the game it
  happened. Attach it to an issue to help us fix it. Your user name is taken out, and nothing is ever sent.
- **When the graphics driver stops, the game says so** and closes, instead of staying on a frozen picture. The next start is on
  OpenGL, as before.
- **The disc image can be gone**: with the image moved or deleted after the first setup, the setup, an update and the launcher's
  Repair no longer stop with an error (the game does not need it).
- **A moved or copied game folder** builds again, from its own sources.
- **A failed update** no longer leaves parts of the new version in the next build, and one interrupted while it copied its files
  no longer stops the next with "local changes".
- Windows: a damaged or outdated DLL beside the program is replaced (#251); **Update** in the menu works in a folder with
  parentheses in its path.
- Windows: a setup stopped while it installed its tools (the window closed, the power gone) is finished by the next one, instead of
  failing until `.toolchain` was deleted; an update that needs a new tool installs it.
- Windows: the update of a game installed from the source ZIP no longer stops with "is not in the subpath of" when it is started from
  an MSYS2 shell or Git Bash.
- Windows: **double-clicking `build\rac1-native.exe`** starts the game: before, a window flashed and closed, as the game looked for its
  files in the wrong folder. When the game cannot start, a message says why.
- **Updates > Check Now says why it failed**, there and in the log, instead of "Offline" for everything: no network, GitHub's limit of
  requests, a version GitHub does not know, a refused certificate, or no Python (#325). A build whose commit GitHub does not know is
  compared by its version, and the check downloads far less.
- Linux: the game's folder can be on an exFAT or FAT32 drive.
- A mod whose `mod.json` had a mistake is on again once it is corrected.

## 0.9.2

A small update. It protects your saves in two cases where they could be lost, and joining a game by address is now the
host's choice: please update.

### Saves
- **Creating save data keeps the saves that are there.** When the first slot's file was missing, empty, cut short or could not be
  read, the game said there was no save data and offered to create it, and saying yes reset all five slots. Now only the slots
  without a save are made, and the others stay as they are.
- **A save the game cannot read when it starts is never written over** (held by another program, no permission, or in a folder
  that is a link): before, the slot looked empty and the next save replaced the good file. Now it is tried again when it is
  needed, and until it can be read, saving there fails with the game's own message.

### Multiplayer
- **New setting: Allow Joining by Address** (Online, Settings), off by default. While it is off, a player on the internet needs your
  game's code, or finds it in the list of games; typing your address alone no longer works. If friends join you by address
  (a port opened by hand on your router), turn it on: the game remembers it. Codes, the list of games and your home network work as
  before, whatever you choose. A player whose address gets no answer is told to ask for the code.

### Setup
- **Windows: a folder the game cannot be built in is refused at once**, before the tools are downloaded (#251): one with accents, or
  with `&`, `^`, `;` or `[` in its path (`(`, `,` and `=` only when the path has no space). The message says what to change. An
  apostrophe in the path works.

## 0.9.1

A multiplayer update. 0.9.1 and 0.9.0 players can still play together: a game with a 0.9.0 player in it simply keeps
0.9.0's behaviour for the fixes below that change the game itself.

### Multiplayer
- **The list of games says more**: each game shows its version, its disc (NTSC-U, PAL 1.00, PAL 2.00, Japanese) and its mods,
  and a game you can't join says why (for example "needs the same disc version") instead of failing after you pick it.
- **Separate mode works between different discs.** Co-op and Shared still need the same disc version: playing them across
  discs is being worked on.
- **Long sessions no longer go out of sync** after a while underwater: the low air warning's beep was started by each
  player's own screen and slowly pulled the machines apart.
- **Leaving during a planet change**: the player who leaves keeps their own inventory, bolts and settings (before, they went
  on with the host's).
- **Four players in Co-op**: a player who rejoined away from the others no longer makes the game resync once (a short hitch
  for everyone): the part of the screen each computer draws was counted as game state.
- The log says which of these fixes a game is using, on every player's computer (useful for bug reports).

### Gameplay
- **Crates**: a counter the crates use was read from the wrong place in memory (the disc's region setting), so crates could
  behave differently on PAL and NTSC-U discs. It is now read where the original game keeps it. (In a game with a 0.9.0
  player, the old behaviour stays, so that both computers agree.)

### Graphics
- **Per-Pixel Lighting**: a slight flicker of the ground and its metal parts while the camera moves is gone (#252).

### Windows
- The setup copies and checks the game's DLLs after every build, also when nothing had to be rebuilt (#251).

## 0.9.0

The game now runs on [rac-engine](https://github.com/RAC-Native/rac-engine), the engine shared by the native ports of
Ratchet & Clank 1, 2 and 3 (the git submodule `engine/`; a zip download fetches it at setup), and it can be played
together, on one computer and online. Install and update it with the
[RAC Native Launcher](https://github.com/RAC-Native/rac-native-launcher): from 0.9 the old `rac1-launcher` files are no
longer attached to the releases. A 0.8 launcher still updates the game, but not itself.

### Multiplayer (new)
- **Play together, up to four players**: in split screen on one computer, on your local network, or over the internet.
  **Multiplayer** on the main menu: **Online** (Host, then a New Game or a save; or Join) or **Local** ([guide](docs/multiplayer.md)).
- **Three modes.** **Co-op**: one world and one planet at a time, the same progress, weapons, ammo and bolts (each player
  keeps their own health). **Shared**: the progress is shared (gold bolts, planets, gadgets, skill points) and each player
  goes where they like, with their own pause menu and Vendor. **Separate**: each keeps their own game, and sees the others in
  the player list.
- **Finding a game**: games on your network and the open games online are listed (the host can keep a game to Friends only);
  a code joins through a relay when two computers cannot reach each other directly. Every player needs the same version.
- **Joining and leaving at any time**: a newcomer waits for the end of a scene, gets the world as it is and plays at once;
  a player who leaves can keep their progress.
- **A chat in the game** (T, or Select held for the large window), the same box everywhere online.
- **The story in two**: Giant Clank is boarded by one player at a time, and so is each Co-op weapon; a player held by another's
  scene rides its moving platform (#202); each player has their own camera and control options, and hears the sounds near them.

### Skins
- **Skins for Ratchet**: Pseudo-Rivet, Toasty and Faded, by Anya-Thoughtmane, in the new Options > Skins page (title and pause, HD Menus
  and original lists). Ratchet stands beside the choice in the pause menu and wears it at once. Each local player has a choice of their
  own; in split screen and online the players without one get different skins, and the others see yours. The original look stays the
  default when playing alone. The skins are recipes over the textures of your own disc: no texture of the game is in the repository
  ([details](docs/settings.md#skins)).

### Menus
- **Grid Menu** (Options > Display) only chooses the Options page as a grid or as the original list. The new pages (Controls,
  Display, Graphics, Gameplay) are always used, and the list reaches all of them.
- **HD Menus** matches the name in RAC2 and RAC3. The switch covers Display and Graphics. Both layouts keep the original equipment icons. Existing `grid_menus` preferences are preserved.
- **The new grid menus are on by default** in Options > Display > HD Menus (On, Off for
  the original lists; after a restart). It was a row of Advanced on the title screen, off by default: that old setting is
  ignored, so everyone starts on the grids ([details](docs/options-ui.md)).
- **The grid menus in multiplayer too**: the pause menu of a split screen's players, of Shared rooms and of Co-op online now has
  the grids instead of the original lists. Online every machine follows the host's choice, taken when the session starts.

- **One chat everywhere online**: the HD box at the window's resolution in the play, the loads, the lobby and the movies, whatever
  menus you or the host use. The older chat in the HUD and the low resolution one in the movies are gone.
- **The large chat window stays open** after a message is sent: Esc or Triangle closes it. Older messages scroll with the mouse
  wheel and the right stick too.
- **The chat in the play**: a tap on T writes under the small box at the bottom left; T (or Select) held opens the large window, now
  without the darker area behind it. "+ Chat" shows only with the small box. Esc or Enter in the chat no longer opens the pause menu.

### Controls
- **The mouse works in the menus.** The main menu, the pause menu and its pages, Options, the save slots and the Vendor: the
  item under the pointer is chosen, the left button confirms, the right one goes back, the wheel moves along the list, a
  volume's bar can be dragged, and the lines that name a button ("X Select", "Exit") can be clicked. The pointer, in the
  menus' colours, shows when the mouse moves and hides when a key or a pad is used. The mouse is no longer captured while a
  menu is open; the game takes it back when the menu closes ([details](docs/menu-mouse.md)).
- **Options > Controls > Controller: choose which gamepad plays.** With two pads connected (an Xbox pad left on beside a
  DualSense) the game merged them and could not be told to use one. Auto (the default) works as before; left / right pick one
  connected pad, Cross waits for a press on the pad you want. Two pads of the same model are told apart. The choice is kept
  (`pads.txt` beside controls.txt); a chosen pad that is unplugged shows "not connected" and the others play until it is back.

### Graphics
- **Per-Pixel Lighting** (Options > Graphics, with Graphics: Enhanced): the light turns smoothly over characters,
  enemies, weapons, vehicles and the world instead of showing their triangles. The game's own lights and colours, worked out on
  each pixel. On in the presets Medium and High; settings already saved keep it off until you choose a preset or turn it on
  ([details](docs/lighting.md#per-pixel-lighting)).
- **Clank and his packs in polished metal**, with Per-Pixel Lighting and Surface Detail on: they mirror the sky and the ground of
  the level; painted parts keep their colour ([details](docs/materials.md)).
- **Ratchet's Fur** (Options > Graphics, with Graphics: Enhanced): short, fine fur on Ratchet's ears, head, body and tail, seen
  when the camera is close. His textures and his look stay the same. On in the presets Medium and High; settings already saved
  keep it off until you choose a preset. OpenGL and Vulkan only for now ([details](docs/enhancements.md)).
- **True black where the game draws nothing.** The frame was cleared to a dark navy (5, 5, 10 of 255), a leftover of the
  first host renderer: the bars around a picture narrower than the window, the frames between two screens and any gap showed it,
  lit on an OLED where RAC2, RAC3 and the movies are off. It is black (0, 0, 0) now, in OpenGL, Vulkan and Metal, and behind a
  level with no sky yet; the render scale's
  target comes from the engine (rac-engine's same fix).
- **Options > Display > Renderer: DirectX 12, on Windows (in testing).** Beside OpenGL and Vulkan, which stays the default; from the
  next start. The same picture as Vulkan, slower in heavy levels for now. When it cannot start the game uses Vulkan and the row says so.
- **Options > Display > GPU: choose the graphics card Vulkan runs on**, for a laptop's integrated and discrete GPU or an
  external one. Automatic (the default) is the best one that works, as before. The choice is kept by name and UUID and takes
  effect at the next start; if that GPU is not there (an unplugged external one) the game starts on Automatic and the log says
  why. The row is greyed with the OpenGL renderer. `RAC1_GPU=<number|name part>` chooses for one run, and the log lists the
  devices (`[gpu] Vulkan devices: ...`). The row shows a short name ("RTX 4070 Ti", "Radeon 890M"; the full name is in its
  help line and the saved file).
- **Leaving the Display page after changing the GPU or the Renderer row asks to restart**: a popup, "Restart Now / Later" (not while stepping the values, and not when the row is set back); Restart Now closes the game and
  starts it again with the same arguments (the pause menu's says that progress since the last save is lost). The debug
  menu's Rendering tab has the GPU choice too, with "In use: <GPU>" and a Restart now button.

### Fixes
- **Thin stripes on the ground in close-ups with Lighting: High** (seen in Novalis' opening scene) are gone: the shadows of
  low shrubs were striping it.
- **Modern shadows no longer draw from outside their buffer** (#210; the likely cause of the GPU resets on a Radeon RX 5700 XT, not
  yet confirmed by the reporter). The objects out of view that still cast a shadow kept their place in a list that is made anew
  when a weapon is taken in hand or a vendor opens. Radeon RX 5000 cards can hang on such a draw. They are now forgotten with the
  list, and the shadow pass refuses a draw outside it.
- **The Hologuise trick at Rilgar's race works again** (#193). Starting the hoverboard race in the Hologuise took
  Ratchet off the board in the original game; the 1.02 Gameplay option (on by default) kept him on it, which closed the
  trick. That change is now its own row, **main menu > Options > Bug Fixes > Hologuise at the Race**, off by default:
  the original behaviour unless you turn it on.
- **New row: Options > Bug Fixes > Final Boss Music** (off by default). With the North American disc's data the last fight's own
  song never starts and Veldin's music goes on (the zone that starts it sits on the wrong edge of the first arena; both
  PAL discs moved it). With the row on, the PAL zone is used.
- **The credits show their pictures again** (#156): they were drawn as text on black, in OpenGL and Vulkan.
- **Options > Bug Fixes: Distant Enemies** (#192; off by default). In widescreen, or with a higher Level of Detail, enemies can be
  seen further away than the game updates them: they stood still, and one hit from afar stayed half way through its death until
  the camera came near. With the row on, what is seen keeps moving.
- **Modern lighting: scenery at the edge of the screen is no longer lit twice** by an explosion's or a shot's light while the point
  lights are drawn per pixel, and scenery that stands in view but that the game does not draw there (its area is not seen) casts
  its shadow again.
- **Vulkan: the terrain's points are placed exactly as the game's on AMD's Mesa driver (RADV).** The terrain's compute shader took
  its rounding from a fused multiply-add, which that driver makes a multiply and an add: nearly every vertex came out slightly
  off (hundredths of a unit at most in the ones looked at). It is now done with integers, the same on every GPU. OpenGL was right.
- **Water Reflections Medium: no more bright, flickering patches on the far sea** (#176), Pokitaru's most of all. The planar
  view's sky keeps the last sky layer's alpha (0 over the haze above the horizon, partial between the clouds), so the water took
  the reflected sky there as nothing and added it over the cube map: an over-bright band with a hard edge that changed with the
  clouds and the camera. Whatever the planar view drew now counts as there (as Low's sky faces already did). Graphics: Original
  and the RT values are unchanged.
- **The hoverboard turns fully with the keyboard** (#186). The board steers toward the stick's direction, so A / D with W
  held asked for half the turn of a stick pushed to the side, and W with the Right arrow did not turn at all. On the board a
  held side key (A / D or the Left / Right arrows) now steers as the stick pushed fully to that side and W / Up is let go
  while it is held (W does not speed the board); S with a side key keeps the sharper turn. A gamepad is unchanged.
- **PAL discs: Ratchet moves left and right again while hanging from a ledge** (#130, #168), on Aridia's construction site
  and the other levels where it failed. The PAL setup left the shimmy's speed tables (and a few other values: the boss
  bar, the race HUD's words) at the NTSC addresses on 13 levels, so the game read a speed of 0. The PAL maps now place them
  by their bytes; NTSC-U is unchanged. Run the setup again to pick it up.
- **An item that cannot be held is no longer equipped from the Quick Select, which crashed the game** (#178). A pack (the
  Heli-Pack, say) in a Quick Select place made the hero load a weapon class it does not have when it was equipped. With the Advanced settings on, a place
  now holds only a held item (a weapon or a gadget such as the Swingshot): any other item shows an empty place and is never
  equipped, and the places of a save that already hold one are emptied once a level is running (`[quick rings] ... emptied` in
  the log, with the Advanced settings on). The Quick Select Rings' new-item rule is the game's: only a held item goes to a free place. Nothing changes for
  a save without such an item.
- **The main menu's Exit button keeps its text and closes the game after a visit to Options > Language** (#187, #137).
  The Language page's texts ran past their memory block into the Exit button's and page's, so the button lost its text and
  choosing it left the menu stuck (Alt+F4 was the only way out). The texts now fit their block. Any disc and language.

- **The setup checks the free disk space before it writes, and says when the disk is full** (#189). A disk that filled
  up during the setup made a step fail with a generic error ("Generating the moby models and textures failed") and could
  leave a half-made install behind. The setup now adds up what its steps still have to write (about 7.5 GB for a first
  setup; a run again needs only what changed) and stops at once with how much is free, how much is needed and where; a
  disk that fills up anyway is reported as "The disk is full", and a step that did not finish is never recorded as made,
  so the next setup makes it again (its record was kept before, when a re-run of a step with some files gone failed).

### Fixes (Windows)
- **A DualSense over Bluetooth should keep working once a level runs** (#191). Vibration and the adaptive triggers turn the pad to a
  kind of input report that DirectInput does not understand, so it worked in the menus only, until it was turned off and on. The
  game now reads the pad itself from then on, and keeps the vibration. `RAC1_DUALSENSE_BT=0` goes back to DirectInput, without
  vibration over Bluetooth. USB is unchanged. Not tested on a real pad yet.
- **Changing a control no longer leaves the Options menu stuck** (#191) when an input is never let go (a pad gone silent, a mouse
  button whose release is lost): the wait for a new key or button ended only once everything was let go. It now ends by itself, and a
  key or mouse button (Mouse 4 / 5 too) can be bound while the pad is stuck. Every system.
- **The setup stops at once in a folder with accents in its path** (#185), with a clear message to move the game to a
  plain path such as `C:\Games\rac1-native`. The build tools live in the game's folder and CMake could not read their
  certificates from such a path: the build failed after the tools' download with "error adding trust anchors from
  file".

### Known issues
- **Leaving during a planet change** (multiplayer): the player who leaves plays on alone with the host's data, and a quick
  rejoin can cause a brief desync that repairs itself.
- The DualSense over Bluetooth fix on Windows (#191) and the Radeon RX 5700 XT fix (#210) wait for a confirmation on the
  reporters' hardware. DirectX 12 is in testing. Everything else is in the
  [issues](https://github.com/RAC-Native/rac1-native-game/issues).

## 0.8.3

A hotfix for Windows.

- **The mouse works again outside the game on Windows** (#175). 0.8.2 took the fullscreen window out of the "always on
  top" band every frame and asked for the focus at the start; on some systems the game's window then could not be dragged,
  got in the way of the debug menu and kept other windows from being clicked, until the game was ended from the Task
  Manager. That handling is off again, as in 0.8.1; `RAC1_WINDOW_NOT_TOPMOST=1` turns it on. The other 0.8.2 changes stay
  (a fatal error still ends the game with its reason in the log).

## 0.8.2

A patch update: Windows fixes from the 0.8.x reports (the window always on top, a frozen window after a fatal error, Vulkan
ray tracing freezing the picture), a shorter freeze at a level's start, Daino's Arena fixes, and a crash log on Linux and
macOS too.

### Daino's Arena (version 0.7)
- **The enemies no longer walk through the walls.** The walkers, the small ones most, went through the low covers and
  vanished inside the hub or a ramp's side; a step through the level's collision is now taken back (or turned along the
  wall), the plugin's walkers follow their path only as far as they can see, and one shut in is put back on the open floor.
- **The Gadgetron robots' weapons are no longer left lying in the arena.** A robot the arena took away (into the lava, a
  challenge's end, Ratchet's death) left its weapon behind for good; it now goes with the robot.
- The setup updates an arena it installed and you have not changed; a `mods/night-arena` you made or changed yourself is
  kept as it is (move it aside and run the setup again to get the new one).

### Diagnostics (Linux, macOS)
- **A crash leaves its reason and frames in the log.** A SIGSEGV, SIGBUS, SIGFPE, SIGILL or abort now writes a `[fatal]` line
  (the signal and the faulting address) and the stack's frames to `build/game.log`, then ends the game as before (a core dump
  where the system keeps them). Until now only an uncaught C++ exception left a line. For the crashes reported when flying
  from one planet to the next (#135, #164), which no log came with.

### Fixes
- **The game window is no longer "always on top".** GLFW makes a fullscreen window topmost on Windows; the game now takes
  the flag off at its start and whenever GLFW sets it again (a restore from the taskbar), so the Task Manager or any other
  window can come in front of it, also while the game is busy or not answering. Its start still asks for the focus
  (else its taskbar button flashes).
- **A fatal error no longer leaves a frozen fullscreen window.** An error nobody handled (a C++ exception, `abort()`, a
  crash) went to Windows' error reporting, which kept the process alive and frozen, its window over the screen, until it
  was killed. It is now written to the log (`[fatal] ...: the game stopped`, with a backtrace), the monitor's desktop mode
  is given back and the game ends at once (exit status 3).
- **Daino's Arena on the PAL disc: "La grande fuga" no longer stops at the portal into Rilgar (or Umbris).** On a disc
  other than the North American one the open engine cannot run other planets' code yet (no contexts), and a world
  section's objects of another planet were then run on the arena's own classes of the same number: a moby callback at a
  wild address, an error, the game stuck. Those objects are now left out (logged as not placed); on PAL the escape's
  Rilgar and Umbris sections come without their planets' objects, the Snagglebeast among them, until contexts exist for it.
- **Water Reflections: Medium (RT) no longer freezes the picture (Vulkan, NVIDIA).** At a level's or a world section's change
  (Daino's Arena's "La grande fuga": every portal) the ray tracing's old structures were destroyed, and its tables freed and
  its descriptor sets written again, in the middle of the frame being recorded, which had already bound them: the GPU then
  read freed memory (the driver's "MMU fault"), the device was lost and the picture stayed still while the game went on (the
  next start falling back to OpenGL). The change is now made at the next frame's start, before anything binds them, the trace
  off until then. Found with the Vulkan validation layer (the command buffer invalid: "VkAccelerationStructureKHR was
  destroyed"); the whole escape, every portal, now runs clean under GPU-assisted validation.
- **A shorter freeze at a level's start.** The modern renderer's world asset and textures are now read and decoded on a
  worker while the loading screen or the story's movies play (Veldin to Novalis: 80 ms warm, 300 to 500 ms from the disk,
  no longer on the main thread at the level's first frame, when the picture froze and the sound went on alone).
- The log has a `[display] last 10 s` line every 10 seconds of play: the pictures shown a second, the late ones and the
  stalls over 100 ms, to read a frame rate report from a player's `game.log`. The world load's time is broken down for every
  level (`[mrpw] level N (...)`), not only a mod's sections.
- The log says when the PC holds an NVIDIA GPU below its speed: a `[gpu]` line at the start (its clocks and power limit)
  and one for every 10 s of play that the system held it while the game kept it busy (a low performance state, the video
  memory at a fraction of its clock, a power limit under the driver's default; the driver's reasons). A laptop held at
  20 W in P5 (the memory at 810 of 5501 MHz) ran the arena at 42 to 55 fps; the same laptop and settings at its full
  35 W ran it at 60. `RAC1_GPU_WATCH=0` turns it off.
- The debug menu's profiler no longer makes the game stutter on Windows: its thread list came from a snapshot of every
  thread of the system (30 to 40 ms on the main thread, twice a second); it is now taken on a thread of its own, every 5 s.

### Development
- The oracle builds on Windows: its trial guards are one portable helper, tested in CI (#167, thanks to Igynx).

## 0.8.1

A small update: new music for Daino's Arena and a shorter frame in the widened view.

- **Daino's Arena has new music: "Awaiting Challenge" by Anya-Thoughtmane** (`examples/night-arena/music/awaiting_challenge.ogg`,
  CC BY 4.0 like the arena's other track, not MIT) plays in the arena while no challenge is on, in place of "Overworld"; the
  challenges keep "Arena Fight". The arena is now version 0.6: the setup updates an arena it installed and you have not
  changed; a `mods/night-arena` you made or changed yourself is kept as it is (move it aside and run the setup again to get
  the new one).
- **A shorter frame in the widened view at LOD Low to Maximum too** (no change to the picture or the game): the renderer's
  second run of the moby pass, for what a 16:9 view adds at the sides, now leaves out the mobys the longer draw distances do
  not change (the same fade, the same model), as it already did at LOD Original: that run 17 to 44 % shorter at Low on the
  four levels measured (a fifth to a half of its mobys), little at High and Maximum, where most of what it draws the game
  does not. The effects' and the draw lists' shadow runs were measured too and left as they are. See docs/performance.md
  (RAC1_PERF_MOBY_EXTRAS_LOD).

## 0.8.0

The release of mods. A `mods/` folder in front of the extracted disc files, texture packs and sound swaps, a Mods menu, and
**level mods**: new levels the ship flies to, with their own geometry, music and objects, and a native plugin (the mod SDK,
ABI 19) that gives them behaviour. The open engine grows with them: sessions with checkpoints, sections joined by portals,
other planets' own worlds, bosses, grind rails and a set-piece kit, Kalebo III's enemies, the hoverboard, Clank and Giant
Clank, more music, saves from a plugin. Mods are welcome, but this is a first version of the mod support: it
will be revised for 1.0, the fully native version, whose typed API replaces `api->ram` and the moby offsets (#145), and mods
made now will very likely need changes to work with it. Daino's Arena comes with the game as an included mod, ready to play
(the setup installs it, no Blender needed): an example of what the current SDK can do, with its championships, a last wave
of 110 enemies and a Giant Clank round. Also new: Vulkan is the default renderer (OpenGL where it cannot start),
Anya-Thoughtmane's lighting batch 4, a frame 17 to 41 % shorter at the default 4:3 and a cheaper widened view, Quick Select
Rings, a Bug Fixes page, movie subtitles, a high precision sound mix, Graphics: Enhanced with the original's lighting, and the
fixes from the 0.7.0 reports (#137, #140, #142, #144).

### Mods and the open engine
- **Mods are welcome; this is a first version (README, SDK docs).** The port is open to mods, and this release is the
  first version of the mod support. It will be revised for 1.0 (fully native, #145), which replaces `api->ram` and the
  moby offsets with a typed API: we already know mods made before it will very likely need changes to work with the
  final version. See [the SDK](docs/sdk.md#the-games-memory).
- Mods, a first step (docs/mods.md): a `mods/` folder next to `assets/`, one folder per mod with a `mod.json` (name,
  author, version, description, priority). A mod's `disc/` files, laid out as the extracted disc files and of the same
  size, are read instead of the disc's; its `textures/<hash>.png` (any size) replace the game's textures by their content
  hash in the modern renderer (the mobys, the world, the sky, the 2D). Main menu > Options > Mods turns each one on or
  off (from the next start; `mods.txt` in the settings' folder); conflicts go to the higher priority and are logged; a
  "Mods on" line at the bottom of the title screen and the main and pause menus while any is on. The debug menu's Dump textures (or
  RAC1_TEX_DUMP) writes the textures with their hashes, to start a pack. Headless runs (the tests, the reference checks)
  never load mods unless RAC1_MODS=1; RAC1_MODS=0 turns them all off.
- docs/mods.md, a modder's guide: a texture mod and a .vag sound swap step by step, the limits, every `[mods]` log
  line and what it means, sharing a mod.
- **Daino's Arena** (`examples/night-arena`), an included mod and an example of what the current SDK can do: a level mod made in Blender, an arena in a lava lake on
  Kalebo III's code, with a plugin running challenges against Kalebo III's enemies (waves, bombs from the sky, flame
  vents, weapon limits, two championships) and, for players who have the Grind Boots, grind rails of its own: a test
  rail and a course of three lanes with mines to jump and Kalebo III's rail mines to break, ending in a last wave; a planet picture of its own
  and a view of the arena on the ship's map; its texts in the game's five text languages. Its scripts write the whole mod (see its README).
- **Mods that come with the game: Daino's Arena is ready to play.** `bundled-mods/night-arena/` holds the exported mod (its plugin source and music stay in `examples/night-arena/`, kept once); the setup installs it into `mods/` when it is missing or older, never over a folder you changed, then composes it and builds its plugin, with no Blender or Python tools; turn it on in Options > Mods. `export_arena.py --bundle` refreshes the shipped copy and the `bundled_mods` ctest fails when it is older than the scripts. No game code changed.

- Level mods: the meshes' vertex colours (`v x y z r g b`, 64 a mesh; a textured material's Kd tints), `offset x y z` /
  `offset auto` (a level made round (0, 0, 0) moved above the collision grid's 0), and the composer's size checks (the
  asset data within the base level's, the objects, the gameplay data). host_meshes.mrpc version 2 (the instances'
  palettes).
- Level mods: objects (`moby <class> x y z [yaw]`: copies of the base level's placements of that class, uids of their
  own; Veldin's crates work), the music (`music <level>`, `music <loop.vag> [<intro.vag>]` read through the level's
  window, `music none`) and another level's sky (`sky <level>`). The composer's version 2 (builds are made again).
- Level mods: several at once, each on a host slot of its own (19, 20, ...) with a row of its own on the ship's list and
  its own items in save<N>.pc. The planet prompt lists the level flown from first; leaving its map (triangle, start)
  lands there. RAC1_LEVEL_MAP_AT=<frame> opens the ship's map in tests.
- Level mods, format 1 (docs/mods.md, "Level mods"): a mod of `"kind": "level"` adds a new level the ship flies to (a
  row under the unlocked planets). Its folder holds our own files only: `level.txt` (names per language, Ratchet's start,
  the ship, the death height, colours), a collision mesh and drawn meshes (OBJ, PNG or colour materials). The setup
  composes it with your disc's files (`rac1-native --setup --level-mods`, also the setup's last step) into
  `assets/generated/mods/<folder>/`: a data file with no terrain of the base level and the collision made from the mod's
  mesh, a gameplay file with Ratchet and the ship only, the meshes the modern renderer draws, its MRP world. The game runs
  it on host level slot 19 over Veldin's code, its files read through a sector window of their own (no disc file
  replaced), with its own lights file, world and state; a memory card save made there is the game's own (Veldin's
  records), and the level's progress goes in save<N>.pc (kept and written back when the mod is off or missing; loading
  such a save then lands on the planet flown from and opens the ship's planet map there). Options > Mods says "Needs
  setup" for a level mod with no or an old build. With
  no level mod on (headless runs, RAC1_MODS=0) nothing changes. RAC1_GOTO=<level.id>@F for tests.
- Mods' code (docs/custom-levels.md): a mod's `plugin/` folder, a native plugin in C against sdk/rac1_mod.h (ABI 1,
  append-only), built by the setup on the player's machine from its source (`--setup --level-mods`, `--mod-plugins`;
  sdk/rac1_mod.cmake's float rules). Callbacks: level start / end, frame, camera, HUD, the level's placed objects'
  updates, new game, its bytes in save<N>.pc, test, shutdown; services: memory (journaled writes, an allocator), mobys,
  collision, the hero, sound, music, smoke, HUD text, camera, pad, random, the port's functions by address. A mod with
  code is off when first found, Options > Mods asks to confirm turning it on ("Contains code."), and shows why one is
  not loaded; a headless run loads code only with RAC1_MODS=1 RAC1_MOD_CODE=1 (RAC1_MOD_TEST for its test callback).
- The mod SDK, ABI 2 (docs/sdk.md, a full reference: every struct, service and callback, the lifecycle, threading and
  replays, the limits, the versions). A level mod can have **object classes of its own**: level.txt's `class` (an OBJ
  model, a hit box or none) and `object` lines (placed, with key=value words for the plugin); the plugin gives a class
  its behaviour (`class_define`: spawn, update, hit, remove, a state per object) and spawns, moves, shows, removes
  objects. Each object is a moby of the game (Ratchet stands on it, his attacks hit it, the game's rays see it) drawn
  with its model by the modern renderer (GL and Vulkan). Also: `collide_ray` (the point, the normal, the moby or object
  hit), `objects_near`, `mobys_near`; damage both ways (`hero_damage`, `hit_send`, `hit_take`; the player's attacks
  reach a class's `hit`); **sounds of the level's own** (`sound` lines: WAV or VAG, made into one sound bank of the
  game's format, played through the game's own sound slots: distance, pan, walls, reverb, 5.1 / 7.1; `sfx_*`);
  **triggers** (`trigger` boxes, the `trigger` callback); `frame_count`. ABI 1 plugins run unchanged. `hero_place` now resets Ratchet to standing, as the game's teleports (it could
  crash after he was hurt). The plugins' `ee_alloc` block is 54 KB (was 56). The level composer is version 3: level
  mods are composed again by the setup.
- Mod SDK: angles a plugin gives (`object_place`, `object_spawn`, `hero_place`, a rotation written then `moby_moved`)
  are folded into -pi..pi. Objects that turn by adding to their angle every frame (the arena's gems and sentries): after a
  few seconds the game's rotation matrix (whose sine folds an angle only once) made them huge, a flat plane across the
  level at Ratchet's height that stayed until the level loaded again.
- Level mods: a custom level is arrived at as a planet. The loading screen's full flight (its sound, the ship and its
  trails, the planet's picture and name at the end), then the ship's landing at level.txt's `ship` and Ratchet stepping
  off; before, the level got Veldin's arrival as the game's first level (a short flight, no landing). `hero auto` (the
  default when there is a ship) starts Ratchet where he steps off the ship; an explicit `hero` place still wins. A
  custom level no longer touches its base level's progress (its visits and time, its gadget in the quick select). The
  level composer is version 4: level mods are composed again by the setup.
- Level mods: pictures of the level's own. level.txt's `picture` (the loading screen's planet, 128 x 128), `banner` /
  `banner.<lang>` (the name under it, 256 x 32; made from `name` and each `name.<lang>` when the mod has none) and
  `map_picture` (the ship's map's picture under the galaxy; made from `picture` when none): PNG files the composer
  scales and turns into the game's 8-bit images. On the ship's map a custom level's row shows its picture, and its
  planet page its planet picture, with none of the base level's planet, missions, gold bolts or Infobot.
- Level mods: **stereo music, and WAV music**. level.txt's `music <loop> [<intro>]` takes a WAV (PCM 8 to 32 bits or
  float, mono or stereo, any common rate: 8000 .. 48000 Hz kept, others resampled) that the composer encodes as the
  game's music (PS-ADPCM, its length made whole ADPCM blocks and its first block independent, so the loop is seamless),
  or a VAG as before, or a stereo VAG of ours (byte +0x1e of the header 2, the channels interleaved in 0x800-byte
  chunks). A stereo track plays on two voices in step, left and right, as one stream of the game's music: its music
  volume, pauses, fades and track changes as the original's. Mono VAGs play as before; the disc's music is unchanged.
  See docs/mods.md, "Level mods", Music.
- Level mods: **Ogg Vorbis** music and sounds. level.txt's `music` and `sound` lines take an `.ogg` (mono or stereo)
  wherever they take a WAV: the composer decodes it (with [stb_vorbis](https://github.com/nothings/stb) v1.22, in
  `third_party/stb_vorbis`) and encodes it as a WAV, its exact length kept, so a seamless loop stays seamless. The game
  never reads Ogg. Daino's Arena's music **"Overworld" by Daino Selvatico** (a stereo Ogg, 44.1 kHz, 110.8 s, `examples/night-arena/music/overworld.ogg`) is under CC BY 4.0, not MIT. See docs/mods.md, "Level mods", Music.
- Level mods: the generated name banner is written in the **game's own font** (read from your disc at setup time),
  the plain font only for letters it has not; the ship's map's planet page of a custom level drops the "Planet" before
  its name and hides "Play Infobot"; on a level on Veldin's code (which has no gold bolt class) the "Found" panels
  show a bolt instead of nothing.
- Level mods: **the base level's enemies**. A `moby` line of a class the base level's missions place now keeps a spawn
  rule, so the object drops its bolts when killed (and is back the next visit); Kalebo III's robots (class 1445) walk
  to Ratchet, fight, die and drop their bolts. level.txt's `spawn <class> <count>` and the mod SDK's **ABI 3**
  (`base_spawn`, `base_moby`, `base_free`) start the base level's objects at run time, for waves, and tell when they
  died. docs/mods.md lists what was tried of Kalebo III's classes; docs/sdk.md, "Base level objects".
- Level mods: **a base level per mod**. `mod.json`'s `level.format` 2 with `level.base` 3 (Kerwan), 4 (Eudora) or
  16 (Kalebo III), besides Veldin (0, format 1's): the level runs on that level's code, with its classes, its enemies,
  its effects. The composer now keeps each block of the base level's asset data by its own extent, so every level of
  the game composes (only the four tested ones are allowed; `RAC1_LEVEL_BASE_ANY=1` with the debug tools tries the
  others). On any base the base planet's progress is untouched and its first-flight story cards and movies (Eudora,
  Gemlik Base, Kalebo III) are left out for the level. level.txt's `base` line is checked against mod.json; with no
  `death_height` the base level's is kept unless it is above the level's floor; a warning when the level reaches below
  Kerwan's or Kalebo III's fixed kill height. See docs/mods.md, "Base levels".
- Level mods: level.txt's **`update_all`** line updates every moby wherever the camera is (the game updates a moby only
  near the camera). On **Kalebo III** as the base, the collision's lava (surface type 3) and deadly liquid (type 1) now act
  on Ratchet (Kalebo's hero code has neither: a hop out, lost at the third), and the ambient particles' `source lava`
  rises from a level mod's type 3 faces too. The `material` / `emissive` lines of a level mod's `lights.txt` apply to its
  meshes (documented: `tie <n>` the mesh's class in meshes.obj's order). See docs/mods.md, "Level mods", "Base levels".
- Mod SDK **ABI 4** (the tables grow at their end: older plugins keep loading): `vendor_open` (the vendor's screens from a
  plugin, on any base level; `call_port` never reached them), `input_hold` (the pad kept from the game while a plugin's
  menu is open: Start and Select still the game's, so pausing and quitting work; `pad_held` / `pad_pressed` read the real
  pad; the buttons held at the release stay out of the game until let go), `hud_rect` (panels), `hud_text_ex` (text up to
  8 times larger) and `hud_text_width`, with left / centre / right anchors that follow a HUD wider than 4:3,
  `base_hunt` (Kalebo III's robots hunt Ratchet anywhere instead of guarding where they started) and `light_add` (a
  plugin's own lights, per frame, drawn by the modern lighting as the hand-placed ones). The plugins' `ee_alloc` block is
  53 KB (was 54). The `hud` callback is no longer called under the vendor's screens. See docs/sdk.md.
- Mod SDK ABI 5 fixes: `weapon_allow` leaves a switch to an allowed weapon under way to finish, so `weapon_allow` of a
  new weapon and `weapon_equip` of it, in either order, end with it in hand (the wrench took its place). The **jetpack
  troopers** (638) on a level mod no longer fly through walls (a move into the level's collision is slid along or flown
  over) and hover half a unit over the floor under them, spawned or dropped; hunting, they fly to their point near Ratchet
  instead of jumping there, a few units apart.
- Mod SDK **ABI 5** (the tables grow at their end: older plugins keep loading): **Kalebo III's enemies** on a level mod with
  a Kalebo III base: `base_spawn` now starts the bomb bots (52), the Gadgetron robots (541), the jetpack troopers (638) and
  the dropships (1356), which on their own level wait for its paths, doors and triggers: the game gives each one paths of
  its own and starts it at once; `base_option` chooses a Gadgetron robot's weapon (bomb launcher, club, flamethrower) and a
  dropship's troopers (up to 4, dropped at its landing point); `base_hunt` makes all four hunt Ratchet anywhere (the
  dropship then stays and fights); `base_handle` gives the handles of the troopers a dropship brought. **The weapons**:
  `weapons_owned`, `weapon_equip` (as the quick select does, refused where it could not open), `weapon_allow` (only some
  weapons selectable: the others left out of the quick select's ring and the next / previous weapon; off at every level's
  start), `ammo_fill`. See docs/sdk.md.
- Mod SDK: while **pause in the quick select** holds the world still (Options > Advanced), the plugins' `frame`
  callbacks, their triggers and the SDK's logic for Kalebo III's enemies and `base_hunt` wait too: a plugin's timers
  stopped running and the enemies it steers stopped sliding while the ring was open.
- **Level mods: classes of other planets** (`import` lines in `level.txt`, the mod SDK's ABI 6): a level mod can bring a
  class of another game level, with what it spawns (its shots, their explosions, its debris), and its plugin starts them
  (`import_class`, `import_spawn`) or brings them in and out during play (`import_load`, `import_release`). They are
  the open engine's first part for level mods (docs/open-engine.md): for now classes that read no paths or groups of
  their own planet, such as Umbris's turret (`import umbris.turret`) and Orxon's spore plant (`import
  orxon.spore_plant`), drawn by the modern renderer. The setup's composer makes the asset pool from your disc when a
  level needs it. See docs/mods.md and docs/sdk.md.
- **Level mods: enemies of other planets** (the mod SDK's ABI 8): imported classes that read their planet's level data
  (the paths they patrol, the areas they watch, the boxes that wake them) now work: they find their planet's data, and
  a spawn gives them level data of their own round where it starts them (their **profiles**, `data/pool/profiles`), which
  the plugin can change (`object_bind_path` with a `path` line of `level.txt` or `path_create`, `object_bind`,
  `group_create`, `object_slots`). Six enemies have names and profiles: Drek's fleet's Blarg trooper
  (`fleet.blarg_trooper`), Gemlik's flying robot, Gaspar's walking robot, Blarg's serpent, Pokitaru's amoeboid and Hoven's
  flying trooper. The parts an object's placement names come with it, and bringing a class in during play no longer
  reloads the level's models (about 1 ms instead of 25). ABI 7 is kept for the rails. See docs/sdk.md and
  docs/open-engine.md.
- **Level mods: sessions** (`level.format` 3, the mod SDK's ABI 9): a level mod can be a **session**, loaded once at the
  arrival. A death no longer loads the level again: Ratchet is back at a checkpoint with his health full, and everything
  else stays as it was (his weapons, ammo and bolts, the plugin's state and the enemies it started, the classes of other
  planets the level brought). The level's placed objects killed since the arrival come back (`respawn reset`, the
  default; a crate broken stays broken) or stay as they are (`respawn keep`); the plugin's new `respawn` callback brings
  back what the battle needs. Checkpoints are `checkpoint` lines in `level.txt` and the SDK's `checkpoint_set` /
  `checkpoint_at`; a save made in a session brings you back to its checkpoint (the plugin's `session_save` /
  `session_load` keep where the player was in it). Sessions run on Veldin's code by default, or on a base level. `moby`
  lines set the slots of their class's profile, and the setup's composer checks them (and imports that would need a
  profile) against the profiles. On the base level's own objects too: `group_create`, `object_bind`, `object_bind_path`.
  Formats 1 and 2 are unchanged. See docs/mods.md ("Sessions") and docs/sdk.md.
- **Level mods: sections and portals** (`level.format` 3, the mod SDK's ABI 10): a session can be made of **sections**
  (`section <name> ... end` blocks in `level.txt`), each with its own collision, meshes, sky, music, lights, fog and
  objects, and Ratchet goes between them through **portals** (boxes he walks into, with an optional fade) without any
  loading: nothing is reset, only the section you are in is drawn, and the others are loaded in the background while you
  play. Each section chooses what happens to its objects when you leave it (removed, frozen or left running); a death
  brings you back at the checkpoint of the section you are in, with that section's enemies back; a save brings you back to
  its section. `moby` lines can now place classes of other planets by name (`moby kalebo.robot ...`). The plugin can load,
  enter and unload sections (`section_enter`, ...) and is told when Ratchet goes from one to another. See docs/mods.md
  ("Sections") and docs/sdk.md.
- **Level mods: another level's sky** (a level's or a section's `sky` line) no longer ends the game or writes where it
  should not: it is now drawn by that level's own sky code, as on its planet, whatever the base level. Before, the base
  level's ran on it: on Veldin's code Umbris's and Gemlik's skies crashed in the sky's draw (Veldin's 256 stars overwrote
  their first layer; Rilgar's and Quartu's have the same room for 128 stars) and the others got Veldin's stars written
  at the bottom of the game's memory.
  All 19 skies were checked on the four bases, as a level's sky and as a section's, on OpenGL and Vulkan. The level
  composer is version 6: level mods are composed again by the setup.
- **Level mods: grind rails, Magneboots walkways and set pieces** (the mod SDK's ABI 11): `level.txt` can have **grind
  rails** (`rail <name> <points>`, or `rails <file.obj>` with one rail per object of a curve exported from Blender), in the
  level or in a section, ridden with the game's own grind (landing on them anywhere, jumping between rails side by side,
  the wrench, flying off the end); `mesh` makes their model and a thin collision strip is added under each. `items
  grindboots magneboots` gives Ratchet those items while he is on the level, never in a save (they are taken back when he
  leaves). Faces of `usemtl type2` in the collision are **magnetic**: with the Magneboots he walks up curves, walls and
  ceilings (on Veldin's code; on Kalebo III's he walks them but looks wrong). A class can have a **collision mesh** of its
  own (`class ... collision <file>`): a deck with walls, an arch. The plugin can find rails and put Ratchet on one, take one
  out (a broken rail), change his speed on it and is told when he gets on, reaches the end and gets off (`rail_find`,
  `hero_rail_attach`, the `rail` callback, ...); fade the screen; take the camera (fixed, looking at something, along a
  path, following) and give it back blended; add hazards (volumes that hurt on a timer); move an object along a path with
  Ratchet riding it (`object_follow_path`). See docs/mods.md ("Grind rails and set pieces") and docs/sdk.md.
- **Level mods: a game planet as a section** (`level.format` 3): a section block with `world <planet>` (`world kalebo`,
  `world 3`, ...) is that planet's world: its scenery drawn exactly as on the planet (modern renderer, OpenGL and Vulkan),
  its collision, sky, music, fog, lights, cameras and grind rails, with no loading screen when Ratchet steps through a
  portal into it. `objects <classes>` (and an optional `box`) brings the planet's own objects along: its enemies fight on
  their own code (Kalebo III's robots walk up, hit, die to the wrench and drop bolts), its crates break; a death there
  brings Ratchet back at the section's checkpoint with its enemies back, and a save there brings you back into it. A world
  takes about 20 MB of memory and is loaded in the background while you play. See docs/mods.md ("Game worlds as
  sections").
- **Level mods: Clank, Giant Clank and the hoverboard** (`level.format` 3, the mod SDK's ABI 12): a section's `hero` line
  runs Ratchet on another planet's own hero code and camera code there, and can make him Clank (`hero orxon clank`), Giant
  Clank (`hero quartu giantclank`: his walk, punches and ground pound, his camera) or put him on Kalebo III's hoverboard
  (`hero kalebo` with the race's board: he gets on it, rides, jumps and wipes out as in the race, with its camera). Leaving
  the section he is Ratchet again, with his health as before; a death in a mode brings him back in it at the checkpoint. A
  plugin does the same at any moment with `hero_build` and `hero_mode`. On a base level whose hero lacks the magnetic walk's
  animation (Kalebo III's), Ratchet on Magneboots walkways now looks right (the animation is taken from Veldin's, from your
  disc). `hero generic` (any format) runs Ratchet on the generic hero code on a Kalebo III base: the game's own lava there
  (he sinks, Cross bounces him out, left in it he is lost), with its animation, instead of the stand-in hop. See docs/mods.md
  ("Hero modes") and docs/sdk.md.
- **Level mods: the Save and Load pages show a level mod's level.** A save made on it showed its base planet (Kalebo III's
  name and picture for a level on Kalebo III's code); now the level's own name, region and picture, as the ship's map shows
  them. With the level's mod off or missing, the pages show the planet loading the save lands on (the one flown from, where
  the planet prompt opens).
- **Level mods: your rail's model and your objects in a planet's world** (format 3): a `rail ... mesh` line of a `world
  <planet>` section is now drawn there, and the level's own objects are there too: `object` lines inside a section block,
  and the objects the plugin spawns, moves (`object_place`) or shows there (main's objects, at main's coordinates, are
  neither drawn nor solid in the planet's world). A world section's rail model comes after
  every other mesh, so it changes no `material tie` index of lights.txt. Level mods are composed again (composer 7).
- **Level mods: your own grind rails in a planet's world** (format 3): a `world <planet>` section takes `rail` / `rails`
  lines in the planet's coordinates, added to the planet's own rails, with their collision strips (a grind continued through
  a portal into Quartu's arena lands Ratchet on its floor); a section without a `hero` line keeps main's (`hero generic`), and
  a base level's enemies hunting Ratchet (Kalebo III's robots) follow him into the world and fight there.
- **Level mods: bosses** (`level.format` 3, the mod SDK's ABI 13): the **Snagglebeast** fights in Umbris's cave as a section
  (`world umbris`, `objects all` in a box round the cave, `boss umbris.snagglebeast`), on its own code, with its health bar
  and portrait. A death in the fight starts it over (Ratchet back at the checkpoint, the boss whole again, no loading
  screen); beating it never ends the game or changes your Umbris: the session goes on, the boss stays beaten for the visit
  (and in a save made there), and your plugin is told (the `boss` callback) to open the way on. Every planet's world as a
  section now also brings that planet's camera code, its HUD pictures (Giant Clank's energy bar in `world quartu`) and its
  own level state as on a first visit: **Gemlik's ship** waits at its pad, Ratchet boards it and flies it as on Gemlik Base.
  See docs/mods.md ("Bosses").
- **Level mods: the screen fades cover an ultra-wide screen.** A plugin's `fade()` and a section switch's fade stopped at
  the 4:3 frame's right side on a widened view (an ultra-wide screen): now the whole width.
- **The mod SDK: the HUD's width** (ABI 14): `hud_width()` says how wide the HUD is (512 units at 4:3, about 683 at 16:9,
  910 at 21:9), so a plugin knows how far its `RAC1_HUD_LEFT` / `RAC1_HUD_RIGHT` elements move and can keep a centred banner
  off a box at the side. docs/sdk.md's "The HUD's area": the HUD is 512 x 416 units (the docs said 448), all of it on the
  screen (`RAC1_HUD_HEIGHT`).
- **Level mods: the hero's missing sounds.** On a level mod on another base than Veldin's, Ratchet's sounds that base's
  bank lacks were silent: with `hero generic` on Kalebo III's base, his burn in the lava and his sinking. They now play,
  from Veldin's bank.
- **The mod SDK: saving from a plugin** (ABI 15): `game_save()` saves the game into the slot the player chose, as leaving a
  planet does (a level mod's level, a session and its checkpoint included), and `game_saving()` says while the save is
  being written, so a mod can save when a challenge ends and show "Saving...". Every plugin's records go into the save
  as in every save. A planet left from a level mod's level no longer saves the items the level lent for the visit.
- **Level mods: the hoverboard outside a race** (the mod SDK's ABI 16). Kalebo III's board ridden on a level mod's own
  geometry or in another planet's world (`world quartu`) ran its race's logic there: the race HUD (lap, time, place), and in
  Quartu's world a fall at once and for ever ("back on the track" of Kalebo III's race); on the mod's own ground its first
  fall or crash killed Ratchet. Now it rides free there: no laps, no race HUD, a fall puts him back on the board where he got
  on (or where the plugin says: `board_return`, `board_fall`), a crash a little before it. In Rilgar's world (`world rilgar`,
  `hero rilgar board`) the race is Rilgar's own (it stood at the start for ever). `board_rule` forces free or race, and
  `board_touching` says which enemies the board runs into (the plugin knocks them down with `hit_send`).
- **Level mods: every zone of a world's section drawn** (`zones all` in a `world` section; level mods must be set up again:
  the composer's version 8). A planet's world shows what the planet itself draws from the camera's place (its zone grid);
  `zones all` draws all of it wherever the camera is, for views the planet never had.
- **Level mods: a planet's world as a section, its objects and effects.** Coming back to main from Umbris's cave with its
  class 529 placed (Ratchet's ship parked there, which makes itself the ship class 533) crashed the game; it now leaves with
  the section's other objects. What a world's objects spawn (a boss's helpers, debris, explosions) leaves with them too, and a
  death takes a boss's out before it comes back. The Snagglebeast's fire rings and the planet's other effects draw with the
  planet's own effect textures (they were the base level's: missing or wrong). A world's objects of a class the base level
  also uses keep reading their planet's paths (Gaspar's 52 on Kalebo III's base). Classes "(the base's)" in compose.log are
  the planet's own (the same model, sounds and code).
- **Level mods: a planet's world in a section looks and films as the planet** (level mods must be set up again: the composer's
  version 9). Umbris's cave: its lava is animated again (its sea, an object of a class with no model, can now be placed:
  `objects ... 460`), and its boss camera turns toward the Snagglebeast instead
  of away from it (the level's cameras naming an object now name it where the section placed it). Batalia's rail camera no
  longer shakes (its own code and the engine now see the same rails). Testing: `RAC1_SESSION_SAVE_AT` no longer leaves the
  game on the card's notice (mode 4) on a level mod off Veldin's base.
- **Level mods: Rilgar's hoverboard race in its world's section films as on Rilgar.** Its race camera stayed high over the
  track (about 2.9 units over Ratchet instead of 2.1, 5.9 at the finish line, up to 18 in a fall instead of 8), looking down
  at the floor: its code kept the camera over Kalebo III's height, the base level's. Now the same camera as on Rilgar, frame
  for frame. Testing: `RAC1_HERO_STATE` also prints the camera's place and type.
- **Level mods: a section put back as at its first entry** (the mod SDK's ABI 17; a challenge played again). The objects a
  section's visit killed stay killed, and a boss beaten stays beaten, for the whole visit of a session: a challenge that
  uses a planet's world (Batalia's mines, the Snagglebeast) found them gone the second time. `section_reset(name)` puts a
  section that is not the current one back: its killed and beaten objects placed again at its next entry (their spawns
  gone, its bosses to beat again, what they wrote in the level's records cleared), and a `fresh` word on a section's line
  in level.txt does it at every entry. A save holds a section put back as fresh. Tested on Umbris's cave (the boss and its
  crates), on a section of the mod's own and with saves. Nothing changes for the original or for a mod that does not use
  them; the composer's version stays 9 (the word is written only for the sections that have it).
- **Level mods: loading a save while a session runs no longer crashes entering a planet's world; two sections of the same planet are
  refused.** A load from the pause menu inside a session (a level mod of the open engine) and then a visit to a section that is a
  planet's world (Umbris's cave) crashed the game: the objects put back in play at the entry included one of a class with no model or
  data of its own (a class of code alone), whose position update read a table at the bottom of memory, harmless until a load had left
  something else there. Those objects are no longer updated that way, as at their placement. Separately, a mod with two sections of the same
  planet's world (two `world umbris`) crashed when a boss was beaten in one: the planet's level state is one copy in the game, so
  the composer now refuses such a `level.txt` with a message saying to use one section with several entries. Nothing changes for
  the original or for a mod that does neither; the composer's version stays 9 (mods need no recompose).
- **Level mods: the base level's own planet as a section** (`world kalebo` on a mod whose base is Kalebo III). The composer
  refused it ("level 16's world is the base level's"); the section now brings the planet back for a visit, its geometry,
  collision, rails (its long rail), sky, music, zones and level data from your disc, with the mod's own put back at the return (the
  arena can send Ratchet down Kalebo III's rail 1 and back). The planet's level data (its cameras, paths, volumes, rails) is a registry of
  its own, which the base level's own objects, being the session's view, could not be. Put `hero kalebo` in the section when
  main runs `hero generic`: the generic hero code does not ride the long rail to its end. Nothing changes for the original or for
  a mod that does not use it; the composer's version stays 9 (no mod needs a recompose).
- **Many mobys at once: a crash with about 110 enemies fixed; limits logged and documented.** With a crowd of mobys in a level
  mod (the arena's last round: 110 enemies of five planets) the game died with `Pointer resolution out of bounds: 0x10000004`.
  The cause: the frame's packet buffer (two rings of 1.4 to 1.7 MB) was filled by the moby draw loop up to its limit, and the passes
  after it, the mobys' drop shadows (up to 0x3d000 bytes) and the particles, wrote on through the skinning ring and out of the
  buffer's end into the HUD's tables. The shadows and the particles now stop before the buffer's end (a shadow or a particle less),
  and so does the moby draw loop's skinning ring (a moby less); a frame the original drew without overflowing is unchanged. A moby
  spawn past the moby array and a frame whose mobys do not all fit are logged (`[mobys] the moby array is full`, `[render] the
  frame's packet buffer is full`). The limits (about 300 mobys alive in a session, about 100 drawn per frame) are in the SDK's Limits.
  Nothing changes for the original's levels; no recompose.
- **Level mods: a death no longer leaves the player's weapons behind, and a plugin's Giant Clank no longer dies by itself** (the mod
  SDK's ABI 18: `hero_energy`). The soft reset of a session left in play what Ratchet's weapons and equipment had spawned
  (the Glove of Doom's hand and agents, the Mine Glove's mines, the Drone Device's drones, the Decoy, the Taunter, the Visibomb,
  the Devastator's and every other projectile, his pack, helmet and boots) and cleared the player block that remembers them: the
  game spawned them again beside the old ones, which went on running with nothing to tell them the hero had been reset (frozen
  agents, a second hand moby posing his arms, a game that crashed on aiming). A level's start clears them with the whole moby array;
  the soft reset now takes out everything the hero spawned and what his spawns spawned (tracked in a session from the arrival), and
  gives back the animation layers his moby held, before his state is cleared. Separately, a Giant Clank entered by a plugin
  (`hero_mode(RAC1_HERO_GIANT_CLANK, ..)`, level.txt's `hero ... giantclank` line) on a Kalebo III base started with an energy bar
  of 0, since the game's start of the form (energy 200) is Veldin's and the base's own hero code was taken: he fell (state 0x62,
  a death) ten to fourteen seconds later. He starts with 200 now, and `hero_energy(set)` reads and refills it. Nothing changes for
  the original or for a mod that is not a session; mods need no recompose (the composer's version stays 9), a plugin using
  `hero_energy` is built for ABI 18.
- **Level mods: a plugin's Giant Clank works on a mod's own geometry** (rockets, energy bomb, walls, landings, Ratchet on his
  shoulder). On the arena (a Kalebo III base) the plugin's Giant Clank walked over the 6-unit wall, hung in the fall state (0x5c) for
  as long as the player watched, showed Ratchet on his shoulder as a flickering heap and had rockets and an energy bomb that
  were never seen and hurt nothing. Four causes, none in Quartu's own code. A hero context (`hero_build(15)`) joined the
  overlay's own hero build instead of replacing it, so the dispatch lines Quartu's build has no row for ran Kalebo III's
  hoverboard motion, ground and slot code: the hero code of the context's level now runs alone; Kalebo III's Ratchet class has not
  the sequence (0x81) Ratchet plays riding on a mode's object: filled from the donor core as the other missing sequences; the
  missiles (`15:256`), the bomb's shock (`15:1523`) and the jump's light shaft (`15:1427`) are spawned by the hero's code, not
  by class 419, and the base had none: imported with the mode (three class slots), taken out with it; and the body of Giant Clank
  (his collision capsule, which grows from Ratchet's size in two seconds) stayed small and hovering when the mode was entered in
  the air or just after a landing: given at once then. Switching the hero code in one section per challenge (the board, then
  Giant Clank, then the board) works. A new test aid: `RAC1_HERO_DETAIL=1` with `RAC1_HERO_STATE=<n>` prints his capsule, contacts
  and Ratchet's own moby. The original, the arena's Rilgar race and Kalebo world run frame for frame as before; mods need no
  recompose (the composer's version stays 9), no new ABI.
- **Level mods: more music, kept through sections and deaths (SDK ABI 19).** level.txt's `music_track <name> <loop> [<intro>]`
  lines (as many as wanted, the `music` line's formats: WAV, Ogg Vorbis or VAG, stereo, an intro then its loop) and the
  plugin's `music_track(name, fade_frames)`: the track instead of the level's music, a fade out first; while it plays a
  section switch does not put the section's music on and a death (a soft reset) does not restart it. `music_track(NULL, ...)`
  brings back the level's music (the current section's), and leaving the level ends it; `music_track_now()` says which plays.
  The composed output of existing mods is unchanged (no recompose needed); the original runs as before.

### Graphics
- Graphics: Enhanced, Lighting: Original (#138): the original game's lighting and drop shadows with the modern lighting's sun
  off everywhere (as in a level's interiors), the other rows still on top: Ambient Occlusion, Surface Detail, Water
  Reflections (RT too), Grass, Ambient Particles, Secondary Lights. Shadow Strength, Shadow Distance, Dynamic Shadows and Sun
  Rays need the sun: greyed with a help saying why, their values kept. Graphics: Original and the presets are unchanged
  (`lighting_quality 3` in the preferences; 0.7.x reads it as High). The debug menu's Enhancements tab switches it live.
  See docs/settings.md#lighting-original.
- Widescreen, the space fights (Pokitaru, Gemlik Base's fight with Qwark, Drek's fleet; #82): the target reticles of ships
  in the widened view's side bands are drawn there instead of being cut at the 4:3 frame's edge (or missing), and with
  Options > Display > HUD wider than 4:3 the fights' radar and missiles move toward the edges as the other side elements
  do. The game's state is unchanged; a 4:3 view is unchanged. See docs/rendering.md, "The space fights' HUD".
- HUD wider than 4:3: a help message wider than the 4:3 frame (Spanish prompts on Gemlik's gold weapon cases, #82) is
  drawn whole over the wider view instead of being cut at the frame's sides, as the original cuts it.
- Vulkan's safety net: every Vulkan 1.3 device is tried, best first, before OpenGL (a laptop's integrated GPU when the
  discrete one lacks something); a Vulkan start that crashed (in its first 600 frames) or a lost GPU (#113's case) sends
  the next starts to OpenGL until the Renderer row is chosen again; Options > Display > Renderer shows the renderer
  running ("Vulkan (OpenGL)") and its help why, in the four languages; the launcher shows the game's reason after it closes. Fake failures
  for testing: RAC1_VK_FAIL, RAC1_VK_MARKERS. See docs/vulkan.md#when-vulkan-cannot-start.
- Options > Display > Renderer's help no longer calls Vulkan experimental (the four languages).
- Renderer now Vulkan by default; set OpenGL in Options > Display to go back. A preferences file whose Renderer row was
  never chosen (`renderer auto`, new; 0.5.0..0.7.x wrote `renderer opengl` as their default, read as auto once) plays
  Vulkan in a window, OpenGL when Vulkan cannot start or the safety net says not to try, the row showing the renderer
  running; choosing the row writes it with `renderer_set 1`, and `renderer vulkan` stays. Headless runs stay OpenGL
  (RAC1_RENDERER=auto takes the auto path headless too). 0.7.x reads `auto` as OpenGL.

### Lighting (the optional modern lighting)
- Lights: Anya-Thoughtmane's lighting batch 4: most levels rebalanced and every level marked more fully, with the areas, details
  and other parts the earlier batches could not reach (`data/lights/classes.txt` and the light files of eighteen levels);
  batch 4.1 fills a few spots it missed on levels 11 and 16.
- Modern lighting, sun shadows (#74, a likely cause; not yet confirmed by the reporter): an object the game hides stops
  casting a shadow. The shadows of objects out of view are cast from a copy of how they were last drawn, and that copy
  was kept while the object stayed alive and in place even after the game hid it: on Quartu, Ratchet and Clank while Giant
  Clank stands in for them, and other objects of the arena hidden in place. Original rendering is unchanged.
- Ambient Particles, the `lava` material (#136): a tagged texture's faces give embers whichever way they face, so the lava on
  the sides of a moby (Drek's broken plateaus in Veldin's finale) or of a tfrag / tie now gives off embers too; only the faces
  turned up or down did. The collision's lava (Umbris, Gaspar, Orxon) is unchanged; the shipped levels have no such lines.
- Ambient Particles: the `lava` material gives lava particles (#136): tfrags, ties and shrubs whose texture a level's line
  marks lava (points on their faces, read once per level) and mobys marked lava (points on their posed faces each frame,
  moving with them) add to the collision's lava of Umbris, Gaspar and Orxon; a level with the material and no `source lava`
  line draws embers from it. Nothing changes without the material or with Ambient Particles Off (docs/particles.md, From
  the lava material).
- Level light files: `sun_rays_strength <0..2>` scales the Sun Rays option's strength on that level (its added light and
  limit; 0 none, 1 without the line), set in the debug menu's Sun tab (Sun Rays strength on this level) and saved with the
  file (#121: the tutorial's rays were too strong). See docs/lighting.md, Sun rays.

### Gameplay
- **Movement = Strafing / RAC 3** (the Modern preset) on the hoverboard: L2 and R2 are the board's tricks again (#28). The
  strafe took them on the board too (and Aiming = Modern turned R2 into circle), so only the R1 and L1 tricks could be
  done and the skill point Tricky (the Twisty McMarx: R1, L1, R2 and L2 in one jump) could not be earned with those
  settings. On the board (Rilgar and Kalebo III) the pad is now the original's whatever the Movement row; Original is
  unchanged.
- **Aiming = Modern / Modern, No Zoom on magnetic surfaces** (#136): on the Magneboots' walkways the modern controls
  now leave the hero to the original's rules: L2 no longer turns him (aiming there turned his whole frame off the wall,
  so he could come off the walkway) and the camera is no longer held on the aim (it acted like the aiming view);
  R&C 3's run speed, turn and stop rules, made for flat ground, wait too. Off the walkway everything is as before.
- **Bug Fixes: Hydrodisplacer Faucets** (#131; main menu > Options > Bug Fixes, off by default): stepping onto Rilgar's
  first Hydrodisplacer faucet (or Hoven's first) from some sides and pressing circle, Ratchet started the faucet's
  animation, slipped off it and the water stayed; circle then did nothing until he stepped off and on again or put the
  Hydrodisplacer away. It is the original game's own bug (the faucet's pull lands him exactly on a seam of its collision);
  with the row on he stays on the faucet.
- **Quick Select Rings** (Options > Advanced in the pause menu: 1 / 3, 1 by default; New Game's Modern turns it to 3):
  three quick select rings as in the later games. While the ring is open, L1 / L2 show the ring on the left and R1 / R2
  the one on the right (those presses never reach the game), with the L1 / R1 arrows and three dots above the ring; it
  opens on the ring last used. The pause menu's Quick Select page edits each ring (L2 / R2 change it, its number in the
  wheel); the same weapon may be in several rings. A new weapon that finds ring 1 full goes to ring 2, then 3. Ring 1 is
  still the game's (its save unchanged); rings 2 and 3 are kept in the save's `save<N>.pc`. A plugin's `weapon_allow`
  blanks its disallowed weapons in every ring. See docs/advanced.md.
- Main menu > Options > Bug Fixes (right after Advanced): a page for fixes of the original game's own bugs, each its own
  row, all Off by default (the original's behaviour, unchanged byte for byte), kept in the preferences only
  (RAC1_BUG_FIXES=<n>,... for testing). First row, Race Music After Quitting (#132): quitting Rilgar's hoverboard race
  from its results screen brings the planet's music back, with the call the race's other endings make; the original
  kept the race's music playing on the planet. See docs/advanced.md#bug-fixes.
- Main menu > Exit: the main menu's last entry, below Updates, closes the game after a confirmation in the
  game's own style (the pause menu's Quit Game page: Circle Yes, Triangle No), the same way as closing the window
  (Alt+F4) does. Translated ("Esci", "Beenden", "Salir"); pad, keyboard and mouse through the bindings. Only on the PC
  versions (none on Android or consoles); the pause menu's Quit Game still returns to the title. See
  docs/settings.md#exit-main-menu.
- Cut Content, Kerwan's citizens (#136): they play the grind boots seller's own idle (Nebula G34's "Fred Prime",
  the sequence his update plays while he waits: crouched, the hands together, 1 s loop) instead of his stiff standing one
  where only the head moved; they stand 0.25 lower so the crouch keeps their feet on the ground. Read from the disc as
  before; nothing changes with the item off.
- Movie subtitles (Options > Language > Movie Subtitles, Off by default; RAC1_MOVIE_SUBTITLES for testing): the original
  shows none over its movies; the game shows SubRip files from `assets/movie-subtitles/` in the game's subtitle look, in
  the text language. The setup makes them on request with speech to text from the disc's own sound tracks
  (`./setup.sh --movie-subtitles [all|en,it,...]`, asked once by an interactive setup; Whisper in `assets/stt/`, or an
  OpenAI-compatible server with `--stt-url`): names given as hotwords, cues cut at
  sentences; an edited file, or one the setup did not make, is never written again. A missing or broken file shows
  nothing and logs a line. See docs/movie-subtitles.md.
- Clank and Giant Clank strafe and aim like Ratchet (#129): with Movement Strafing or RAC 3, L2 held keeps him facing
  the aim while he walks in any direction, standing, walking and jumping (it worked in his jump only), the right stick
  turns the aim, and with Aiming Modern (or Modern, No Zoom) the view is the aim's and R2 is circle; his kicks and
  punches go where he faces. No reticle (he has no weapon), L1 still his first-person view.

### Audio
- Sound in 5.1 / 7.1: the few world sounds the game plays without a pan (Kalebo III's class 471, Rilgar's 855, Kerwan's
  574, Quartu's and Drek's fleet's 655) are placed around the listener by their direction like the other world sounds,
  and the ambience beds tied to the camera (the level emitters of type 4 / 5: Batalia, Hoven, Novalis and others) are
  spread over all the speakers instead of the front left / right. Stereo and mono are unchanged sample for sample, and
  nothing the game reads changes (RAC1_RAMHASH identical). See docs/audio.md, "Surround: 5.1 and 7.1".
- Options > Sound > Mix (Original by default, High Precision): the voices, their volumes, the reverb and the master
  volume mixed in float without the SPU2's 16-bit truncations and clamps, a look-ahead limiter at the end instead of
  clipping, the sound device opened in 32-bit float; also in 5.1 / 7.1 and for the movies' sound. Only the output
  samples change: the voices' states and everything the game reads are computed as before (RAC1_RAMHASH identical).
  RAC1_AUDIO_MIX=hp for testing. See docs/audio.md.

### Discs
- 1.02 Fixes, more of the later build's fixes (each its own number for RAC1_FIXES102): 15 the cutscenes (none started
  inside one, the underwater view put aside over a scene, the draw lists emptied at its end), 17 the ship's scenes
  skipped with circle too, 18 Aridia's sand sharks burst when killed, 19 the hoverbike races' place / poses / flips in
  the game's language and singular, 20 Blarg's far breaking object without its debris, 22 Rilgar's race: the music back after it and its skill
  point told. See docs/advanced.md.
- 1.02 Gameplay, two more (RAC1_GAMEPLAY102): 14 the Decoy Glove's decoy pushed off by Ratchet swimming into it, 21
  Rilgar's rising water carries Ratchet swimming in it. The level objects' other 1.02 changes are listed in
  docs/advanced.md, with why each is left out.
- Japanese voices: the boot's logo movie played the Japanese disc's own logo movie's sound, another edit (8.8 s against
  the 14.5 s pictures): its later part early, then silence before the pictures ended. A movie takes the Japanese disc's
  sound only when it is the same cut (the last group of pictures' time code the same on both discs); the logos and the
  credits (16 s shorter in Japan) keep the text language's sound.
- PAL disc 2.00: the title screen's sounds are the right ones again (#137): the region table placed the title's sound
  tables 0x100 bytes off (data/regions/SCES-50916-2.00.txt, the boot module's run from 0x186100 as on PAL 1.00), so the
  menu played other sounds of the title's bank. The setup runs again on its own after the update.
- PAL disc 2.00: the menus' own texts are the right ones (#137): that disc added five credits lines to its text tables,
  so every text from them on has a higher number; the texts the port's code names by their North American number (the
  Sound page, the save slots' "EMPTY", the memory card's and the quit dialogs' Yes / No, the skill point and Enter
  ship messages, the races' place names) are taken to the disc's (`TXT()`, src/game/ovl/ovl_reloc.h).
- PAL disc 2.00: a level's start clears its own variables and only them (#137's region table): the clear began where the
  table guessed Veldin's variables start, off by up to 0x30 bytes on 2.00, so on Kerwan and Oltanis it zeroed the last
  constants of the level's data, and on Novalis and Batalia it left a few variables from the level before.

### Launcher and setup
- **The development channel follows the `dev` branch** (#141): the work lands on `dev` first and is merged into `main`
  from time to time, so following `main` missed the newest changes. The update check (Main menu > Updates) now counts
  the commits on `dev` the installed build lacks, and an update on Development checks out `dev` (a clone on `main` or
  on a release's tag switches to it; a zip download gets `dev`'s source zip; local commits are never overwritten). The
  launcher's Development channel downloads `dev` too, from its next release. The Updates page and the notice say `dev`.
- Launcher, Settings: Movie subtitles (the languages, for every setup), Make movie subtitles, Install subtitle pack (the
  .srt files of a .zip into `assets/movie-subtitles/`), and Enable debug tools (the game started with `--debug-tools`).
- Setup: glslc is required on Linux and Windows (the private MSYS2 installs shaderc), the build configured with
  RAC1_VULKAN=REQUIRED; a build made without glslc is configured again once glslc is installed (it kept a renderer
  without shaders before); a warning when no Vulkan driver is installed.
- Linux launcher: a dark theme (#99): it follows the desktop's light or dark setting (it was always light), or
  Settings > Theme chooses Light or Dark.

### Platforms
- Windows: the specifications (docs/platforms.md, #67): Anya-Thoughtmane's minimum, recommended and maximum machines for Windows
  players, with the note that the maximum settings still have their own issues on Windows 11.

### Performance
- **A shorter frame at the default 4:3** (no change to the picture or the game): with the settings as they come - Aspect Ratio
  4:3 Original, LOD Original - the renderer still decoded the frame's world (its terrain, ties and shrubs) from the game's draw
  commands on an emulated VU1, and the frame waited for it. The game's own world passes now tell the renderer what they drew,
  and it makes those draws from that: a frame 17 to 41 % shorter on the eight levels measured (Kerwan 3.8 to 2.4 ms, Kalebo III
  3.8 to 2.2, headless). It then stopped copying and reading those commands a second time: its thread is a quarter less busy,
  and the frame up to 9 % shorter again where it still waited for it (Gaspar 2.5 to 2.3 ms). 16:9 and the LOD slider were not
  affected: the renderer decides the world itself there. See docs/performance.md.
- **A shorter frame in widescreen at LOD Original** (no change to the picture or the game): with the view wider than 4:3
  the renderer ran the game's whole moby pass a second time each frame, to draw what the 4:3 view leaves out at the sides.
  That second run now draws only those extra mobys - about a fifth of the mobys at 16:9 - and takes the others from the pass the game
  ran: the game's thread 5 to 11 % less busy and the frame 3 to 6 % shorter on the six levels measured at 16:9. At the LOD
  slider's other settings the whole pass still runs again, but the renderer no longer decodes each moby's draw commands a
  second time (the game's draw loop tells it what it wrote): that run 18 to 29 % shorter at LOD High. See
  docs/performance.md.
- **A faster game frame** (no change to the pictures or the game): the game's own code takes 27 to 34 % less time a frame
  and a frame at 16:9 with LOD High 16 to 18 % less. The PS2's float rules are no longer applied by hand at every
  operation where the processor's mode already gives them (the VU0's and the FPU's adds and multiplies), the memory
  accessors are no longer a call each, and work the renderer repeated every frame is done once (the reflections' cull
  boxes with reflections off, the tfrags' opacity table, Vulkan's copy of every tie's colours, a megabyte of the game's
  memory copied for readers that were off). See docs/performance.md.
- Faster widened view and LOD slider: the second moby pass (the one that fills the 16:9 sides and draws LOD High's farther
  mobys) keeps the poses of mobys whose animation did not change instead of computing them again, its scene observers copy
  what they read in one go, and it no longer saves and restores the whole moby list's memory each frame.
  On Kerwan at 16:9 with LOD High that pass went from 2.2 to 1.5 ms a frame (the game thread 7.5 to 6.9 ms), at LOD
  Original 0.68 to 0.54 ms.
  The same game state and picture (RAC1_PERF_POSE_MEMO, RAC1_PERF_SCENE_READS, RAC1_PERF_LOD_PATCH = 0 to compare); see
  docs/performance.md.
- The moby pass's draw loop (both the game's own pass and the widened view's second one) runs a faster form of the same code:
  the VU0 registers as a local copy and the memory reached without a call per access. About 15 % of the loop's time (Kerwan
  widened at LOD High: the second pass 1.08 to 1.01 ms a frame). The same game state and picture (RAC1_PERF_MOBY_DRAW=0 to
  compare, =2 to check one against the other).
- Vulkan: the driver's compiled pipelines kept between starts (`vk_pipeline_cache.bin` in the settings' folder; not
  headless unless RAC1_VK_PIPELINE_CACHE=1).
- The memory accessors and the VU0 macro ops forced inline in the ported and generated code (CMake `RAC1_INLINE_HELPERS`, off
  by default for now): the world passes' time 15 to 37 % less, but the game code as a whole about the same, a program 2.5
  times bigger and a build twice as long; the same game state. See [Performance](docs/performance.md).
- The world passes' three culls (tfrag, tie, shrub) written by hand from the original routines, organised by what they do, the
  VU0 registers kept in a local copy: the world passes' time 30 to 45 % less (10 to 24 % with the helpers inline); the same
  game state, proved by an oracle batch (480) and by a check mode (`RAC1_WORLD_CULL_FAST=2`); `RAC1_WORLD_CULL_FAST=0` runs
  the transliterations as before.
- The tfrag lighting (the relight of the lit world pieces each frame, and of all of them at a level's load) written by hand
  in the same way: on Nebula G34, whose flickering light relights them every frame, its time 61 % less (0.51 to 0.20 ms a
  frame); the same game state, proved by an oracle batch (481) and a check mode (`RAC1_WORLD_LIGHTING_FAST=2`);
  `RAC1_WORLD_LIGHTING_FAST=0` runs the transliteration as before.
- The moby drop shadows' VU0 routines (their points, tubes, quads and packets) and the sky's (its vertices, triangles,
  sprites and spheres) written by hand in the same way: the moby pass, where the shadows are made, 9 to 14 % less on the
  levels with shadows, the sky about a quarter less in the sampler; the same game state, proved by oracle batches (482, 483)
  and check modes (`RAC1_DROP_SHADOWS_FAST=2`, `RAC1_SKY_FAST=2`; `RAC1_HAND_CHECK_EVERY=n` checks one call in n); `=0` runs
  the transliterations as before.
- The loading screen's flight between the planets no longer runs the mobys' VU0 skinning, which the modern renderer does not
  use there (as in play): the flight's main thread about a third of what it was (`RAC1_MRP_SKIP_FLIGHT=0`: as before).
- The texture uploads written into the GS memory model (the MRP chain reader's, libgraph's) skip a piece of a transfer that
  writes what its last identical write left into memory nothing changed since, instead of swizzling it again pixel by pixel:
  the chain worker's uploads up to 0.6 ms a frame less (Kerwan 0.75 to 0.19 ms; Hoven, whose uploads change every frame,
  little); exact, the same picture and game state (`RAC1_PERF_UPLOAD_MEMO`; `=2` checks every skipped piece).
- The direct world: when the host makes every tie, shrub and tfrag draw (the LOD slider off Original or a widened view), the MRP
  scene worker no longer copies and walks the world passes' chain ranges; the pass constants and GS registers the host's draws
  take from them are read in place by a scan of the ranges' VIF codes: the scene worker's walk 0.3 to 1.7 ms a frame less
  (Kerwan widened 1.65-2.03 to 0.35-0.39 ms; at 4:3 Original with `=3` 3.7-5.0 to 0.2); the same scene field by field
  (`RAC1_PERF_DIRECT_WORLD=2`, 0 differences over the 19 levels at 16:9 and 32:9), the same picture and game state.
  `RAC1_PERF_DIRECT_WORLD=3` does it at the game's own 4:3 Original too (the host deciding the world there: a slightly different
  picture). The CPU tfrag fallback (`RAC1_TFRAG_CPU`) draws the host's decisions instead of running the tfrag pass a second time.
- The profiler's CSV splits the workers' time into parts (the chain reader's uploads and VU1 programs, the scene worker's
  decisions, capture, walk and triangles). See [Performance](docs/performance.md#drawing-without-the-chains).

### Fixes
- **Gaspar: the lava torn across the sky down in the cave** (#144). The lava sea's surfaces are drawn from the game's own
  screen matrix; when that differs from the frame's by a hair (the camera easing in the cave, a zoom: some dozens of frames
  at a time) the renderer took them for a surface with a matrix of its own and sent their points through the inverse of the
  frame's matrix, which on Gaspar turns a hair into points tens of thousands of units away: big stretched red sheets across
  the view. A matrix that is the frame's times one common factor now counts as the frame's, its points the world's. The
  Original picture and every other level are as before.
- **Level of Detail Maximum: Pokitaru's sun shadows** (#144). At Maximum the mobys' draw distance was unlimited, past the
  renderer's far plane too, and a Pokitaru object the game keeps out of sight (class 1161, a model 38000 units across with its
  culling sphere far away) was drawn: nothing showed, but the shadow cache cast it, a flat shadow over the whole level. The
  mobys' distance now stops at the far plane (4000 units, or the game's own value when larger). The Original picture and
  every other level of detail are as before.
- **Windows: the build failed in `mod_code.cpp`** (#142): the mod SDK's sound fields were named `near` and `far`, which
  `<windows.h>` defines as nothing. Renamed.
- **No more long freeze before the main menu** (after the intro movie, skipped or not) with Corrected Texts on (Options >
  Advanced): finding the corrected strings compared each data disc's text table with the game's again for every one
  of its strings, 20 to 30 s on the game's thread. Each table is now compared once: 0.4 s, the same strings corrected.
- Vulkan: **no more long freezes when a level loads** (after the intro movie, before the main menu; any planet). Every
  texture level a load sent to the GPU was a submit of its own and a wait for it (about 1600 for Veldin): alone each wait
  is short, but with another program using the GPU (another game, a second copy) each lasted as long as that program's
  work, up to 40 s in all. The uploads made between two frames now go together in one command buffer, submitted with the
  next frame without a wait. Veldin with a heavy GPU program beside it: 6.8 + 8.7 s before, 0.03 + 0.13 s now.
- HUD wider than 4:3, the hoverboard races (Rilgar, Kalebo III; #132): the bottom bar ("Lap", "Time", "Place") stays
  whole and centred as in 4:3. Its two HUD elements were moved apart as a left and a right one, so the bar split and
  "Place" was drawn over "Time".
- Windows setup: "lld: error: unable to find library -lmsvcrt" while CMake tests the compiler (#140, #88): a file of
  MSYS2's C runtime package was missing although the package counted as installed, and the setup never installed it
  again. `tools\windows\toolchain.ps1` now checks the runtime packages' files (`pacman -Qk`: crt, headers, winpthreads,
  libc++, libunwind, compiler-rt) and installs again the ones missing a file; a configuration that still fails that way
  says which library is missing and what to do. See docs/setup.md.
- The world's opaque draws (RAC1_PERF_OPAQUE) keep the late depth test in their first pass on OpenGL and Vulkan: with the
  early one, a Radeon (radeonsi and RADV) drew a few pixels of foliage differently from one run to the next in a widened
  view (Veldin at 16:9 / 32:9). The picture is now the same every run; the 4:3 reference pictures are unchanged.
- Vulkan: the mobys' shadow casters get OpenGL's depth bias (it was left unset, whatever the driver had: shadow acne or
  gaps on mobys depending on the GPU); the validation layer's other errors fixed (the occlusion's and the sun rays'
  pipelines made for their own targets' formats, discard's helper-invocation feature enabled and checked, the dummy
  depth images' transfer usage, the particles' objects destroyed at the end).
- Water Reflections Medium (RT) and High (RT): no more flickering line under Pokitaru's far islands, at Hoven's posts and along
  the shores: the seas read the half-resolution trace texel by texel, each kept where its distance is the one the pixel's own
  water has there, instead of filtered reads that mixed a texel's distance with its neighbour's or an empty texel's (whether
  they matched hung on where the pixel fell among the texels, which changed with every step of the camera).
- Water Reflections Low: the far sea mirrors the sky, as Medium's does, instead of a flat dark patchwork with stepped edges
  (Daino on Pokitaru at 5120x1440): the sky's cube faces were read by an alpha the sky's blended layers leave at 0 over the
  lower sky and the horizon, and the probe's horizon - the islands' silhouettes - was spread over all the water past its
  sphere. Medium's picture is unchanged.

### Debug tools (`--debug-tools`)
- **Debug menu: the Profiler tab's frame rate was wrong without the overlay.** The tab alone could show several hundred fps
  where the overlay showed 60: a turn of the host's loop that came before the next game frame was due (it runs no game
  frame, draws nothing and waits) was counted as a frame of a millisecond or two, and without the overlay the profiler
  recorded mostly those. Such a turn is no longer a frame: its wait belongs to the frame being recorded, so the tab and
  the overlay now count the frames shown and agree (checked headless: 59.7 and 59.8 fps where the tab said 75.8).
- Debug menu, **Hoverboard anywhere**: the board no longer falls through the ground at speed (#120; Kerwan's avenue at full
  speed went through the street within seconds) and slides along walls: the collision query's hit normal, which is not of
  unit length, is now normalised before the ride's floor and wall tests.
- Debug menu, Textures tab: the grid's last column of thumbnails is no longer cut at the right edge (#120): the row's width
  left out each thumbnail's frame padding.
- Profiler (debug tools): with the frame extrapolation on, the Profiler tab and its overlay show the pictures presented
  a second beside the fps (which count host frames, one a game step there), and the CSV has a `pictures` column.
- Debug menu, Textures tab: every tie texture is listed and can be taken in hand (#136, #121). A tie class's texture prims
  all named the class's first texture (the world files' decoder read each prim's TEX0 word, 0 in every class, for its local
  texture; the game gives prim t the remap's byte t): the tab listed a class under its first texture alone, the crosshair's
  preview pulsed that texture, and a `tie <class> tex <t>` line with t above 0 marked the class's first texture. Each prim
  now takes its own texture at the level's load (checked against the game's registers on every level). With Graphics
  Enhanced, the 80 shipped tie lines with t above 0 now mark the texture they name, and the automatic tie emitters judge
  each texture of a class (docs/lighting.md, the Textures tab).
- Debug menu: Kill Ratchet no longer crashes the game when Clank is the hero (#136): Clank gets his own death (state 0x47).

### Code clean-up
- **The renderer's code, cleaned up** (no change to the pictures or the game): functions nobody called removed from the
  Modern Rendering Pipeline (MRP) and the older renderers, and docs/rendering.md rewritten to say plainly what the MRP is
  and is not: the game's code still produces its draw commands, the MRP interprets them with its own OpenGL / Vulkan
  drawing, and it never rasterises through an emulation of the PS2's graphics chip.

## 0.7.0

New discs and new ways to use them: the European Platinum re-release (PAL 2.00) runs as the game's
disc, the setup finds the disc images in `assets/iso/` by itself and lists them in the launcher, and
other releases' discs can be added as data discs, for the Japanese voices (Options > Language >
Voice) and the later discs' corrected texts. Three optional Advanced rows bring the later build's
own fixes (1.02 Fixes, 1.02 Gameplay) and the corrected texts to the North American disc, and Cut
Content brings back Kerwan's citizens and Eudora's Transport Ships. Options are reorganised (Display
and Graphics as the machine's settings, one Original / Enhanced switch with a preset, Language, a
two-step New Game). Also new: Water Reflections (Low, Medium, and on Vulkan with ray queries Medium
(RT) and High (RT)), grass, MXAO, Anya-Thoughtmane's lighting batches 1 to 3, a direct mouse, the
mouse wheel and weapon cycling, an experimental controller vibration (with the DualSense's
triggers), Skip Cutscenes, macOS on Apple Silicon (a contributor's Metal renderer), a cheaper frame
on the CPU and the GPU, and the fixes from the 0.6.0 reports. The modern lighting and the other
graphics additions are optional and off by default (Graphics: Original). The Vulkan renderer is no
longer experimental: it is an optional renderer, OpenGL still the default; the ray-traced
reflections need it on a GPU with ray queries. Playtested on Linux.

### Graphics
- Options > Display and Graphics are the machine's settings: kept in the preferences only, set from the main menu and the
  pause menu, never written to a save nor changed by loading one (older saves' picture and Graphics items are read and ignored).
- Options > Display: Aspect Ratio and HUD step only over the values the display shows differently: 16:9 on a 16:9 screen is
  Fill Screen's picture (a 16:10 screen still has it, with bars), and a HUD as wide as the view or wider is Fit Screen's. 4:3 Original and Fill Screen /
  Fit Screen are always there, so a HUD narrower than the view can always be picked (16:9 or 21:9 on a 32:9 view, 4:3 on 16:9).
- Options: the Graphics page split in two. **Display** (Renderer, Display Mode, Monitor, Window Size, V-Sync, Frame Rate Cap,
  Render Resolution, Aspect Ratio, Fit to Screen, HUD, Field of View, Level of Detail, Texture Detail) and **Graphics**: one switch
  **Graphics: Original / Enhanced** (Original, the default, is the original's picture whatever the rows under it hold; switching
  keeps every row, so A/B is one press), a **Preset** (Low, Medium, High; Custom when the rows match none), then every addition:
  Lighting (Low, Medium, High: no Original value any more), the shadows, lights, occlusion, sun rays, Surface Detail, Grass
  and Ambient Particles, which before stayed on with Lighting Original. Old preferences and saves: Lighting Original reads as
  Graphics Original (Lighting High), Low to High as Enhanced with that value. The preset High has Grass High too. The debug menu's Enhancements tab has the same switch and preset at its top.
- Options > Graphics, the preset High (also offered by New Game's graphics window): Ambient Occlusion MXAO instead of GTAO, Sun
  Rays Low instead of High (too strong; stronger ones by hand). Rows set to the old High now show Custom.
- Options (pause menu): Display has a picture of its own, the game's Help menu picture for Moves (Ratchet gliding over a city),
  no longer Graphics' "GFX". The main menu's Options list shows no pictures.
- Water: no Water row any more (Daino after Novalis and Rilgar: Surface Detail's water over the game's own looks better); old
  preferences' `water` and saves' item 52 are read and ignored. Kept from its four rounds, under Surface Detail (Low or High): the
  tagged seas drawn still, at the middle of the heights the game's swell gives them - drawn with the GS's integer depth, the
  waterline stepped up and down at the shores, the "lampeggio" (the picture only) -, and no clear trapezoids around Pokitaru's
  islands (its sea drawn over its texture's average where nothing lies under it, and far away). The seas tagged `water` on Rilgar,
  Pokitaru, Hoven and Novalis (the gorge's water and its waterfall, the river of the first walk, the stream and pools by the landing
  pad, the basins, the cave's water columns) get Surface Detail's water. Lava and quicksand get a slow relief with Surface Detail.
- Water Reflections (Options > Graphics, Low or Medium; Low in the preset Low, Medium in Medium and High): Surface Detail's water no
  longer mirrors the screen's last picture (pretty standing still, broken as soon as anything moved: a hole under Ratchet, worst in
  a jump, flashing - Daino at Rilgar's harbour). Low: cube maps of the sky and the far scenery from fixed probes, one per zone of
  the level (128 units) and body of water, never drawn over (filled in only where they hold nothing), read along the reflected ray met
  with a sphere around the probe: nothing near (the yellow sign post on Rilgar's dock no longer lies on the water far out) and nothing
  that moves on its own; Medium: the frame's world, sky and mobys drawn again mirrored about the water's plane at half resolution,
  Ratchet reflected, the cube maps where the water is not flat or the mirrored view has nothing (the sky above the game's view, which
  it never draws). OpenGL and Vulkan; `water_reflections` in the preferences.
- Water Reflections Medium lighter at the same look: the mirrored view drawn unlit (the game's own colours), only over the rectangle
  the water covers, and without the ties and shrubs outside it or under the water.
- Water Reflections Medium (RT) (Options > Graphics; Italian "Medio (RT)"): phase 2's ray-traced reflection as a value of the row,
  shown only on Vulkan with ray queries and non-uniform sampled-image indexing (a saved one elsewhere plays as Medium, logged);
  `water_reflections 2` in the preferences (0 Low and 1 Medium unchanged). The device's ray tracing is turned on whenever it has it,
  so the value works when picked during play (the level's structures made then); `RAC1_RT=1` / `0` stays the testing override. The
  acceleration structures' compaction barrier no longer names the copy stage (a validation error without ray tracing maintenance 1)
  ([Rendering](docs/rendering.md#water-reflections-medium-rt)). Before it became a value it was tested behind `RAC1_RT=1`: phase 0
  traced the static world (ties, shrubs, tfrags) and took the hit's colour from the frame's picture, phase 2 shaded the hit from its
  own triangle at half resolution ([Rendering](docs/rendering.md#ray-tracing-phase-2); `RAC1_RT_SHADE`, `RAC1_RT_BLUR`, `RAC1_RT_CONE`).
- Water Reflections High (RT) (Italian "Alto (RT)"; `water_reflections 3`), RT phase 3: the mobys in the trace too - skinned by a
  compute pass into world space, a bottom-level structure per moby kept / refitted / rebuilt, their instances in the top level's
  dynamic partition, shaded from the moby's texture and lit colours; about 0.4 to 0.7 ms more than Medium (RT) on a Radeon 890M;
  `RAC1_RT_MOBYS`, the profiler's Ray tracing: mobys stage ([Rendering](docs/rendering.md#ray-tracing-phase-3-the-mobys)).
- Grass (Options > Graphics, off by default): the ground tagged as grass gets a fine relief of blades (Low, no geometry) and a few very
  low layers of blades near the camera (High), in the texture's colours, bending with the wind and away from Ratchet. Seeded on Veldin,
  Novalis and Kerwan.
- Grass High: no blades through the dirt paths laid over the meadow (a stencil of where the grass is the ground seen), no straight
  edge where they end, faded per pixel out to 40 units instead of 24 (no visible boundary while walking), and subtler: Low's own tufts
  grown into narrow blades with lighter tips.

### Lighting (the optional modern lighting)
- Lights: Anya-Thoughtmane's lighting batch 1 (#102) merged line by line: metal for the vendor, the bolts, the OmniWrench, the
  Magneboots and the pilot's helmet on every level, materials and lamps on Veldin, Novalis (the waterworks, the bridge), Aridia
  (most of its metal, the spot lamps, their sun 38.6 / 16.7), Kerwan (the gold surfaces, the landing pad's lamps, the street lamps
  a little dimmer, its motes taken out), Eudora and Rilgar (a light experimental rain), Umbris's, Batalia's and Gaspar's particles,
  Orxon's ash, embers and snow (in place of its dust), and on Hoven no Sun Rays and faint motes beside the snow.
- Lights: Anya-Thoughtmane's lighting batches 2 and 3 and their Test 3 tweaks (#102, #120) merged line by line: metals, emissive
  surfaces and lamps from Blarg to Veldin's finale, more moby classes for every level (crates, teleporters, foot switches, robo-birds),
  Ratchet's own roughness (on every level, in `classes.txt`) and the stone-like 100 roughness surfaces on Veldin and Novalis, Al's shop on Kerwan, Batalia's deck and
  ground as metal (no puddles), Gaspar's ash falling, Hoven's white ash in place of the motes, Pokitaru's fireflies off, ash on
  Gemlik and rain on Oltanis; our water, grass, particles and aimed lines kept.
- Lights: Eudora's ambient particles, fireflies and motes (Daino's).
- Lights: an `emit` line can be aimed (`aim dx dy dz cone`): a spot lighting only what is in front of it. Clank's eye lights on Novalis
  shine forward from his eyes and no longer light Ratchet's head behind him (also dimmed: intensity 0.35, radius 0.45).
- Materials: a material can glow too (`glow <strength> [threshold]` on its line, or an emissive line for the same texture): a metal
  with a lit bulb in its texture is both, not emissive alone.
- Materials: the `grass` type (docs/materials.md).
- Ambient Occlusion: MXAO and MXAO 1/2 (Options > Graphics), Anya-Thoughtmane's suggestion (#101, #118, #120): smooth normals over a
  wider footprint so low-poly shrubs, terrain and Drek's Fleet get soft creases instead of jagged lines, a Vogel disc of taps over
  a depth pyramid (OpenGL and Vulkan).

### Gameplay
- New Game: two windows in the game's style. The first, **Original / Modern**, sets the gameplay rows only (Modern: Quick
  Select Pause, Aiming Modern, Movement RAC 3, Buy All Ammo, Vibration High, Adaptive Triggers, Skip Cutscenes Always;
  Original: all off); the second, the **graphics preset** (Current, preselected; Original; Low; Medium; High), sets the
  Graphics page only. The Display page is never touched. Experimental is gone: its saves load as Modern, graphics left alone.
- Options > Advanced: the main menu's page holds only the global settings (none yet: no entry until there is one); the
  gameplay rows are a playthrough's, on the pause menu's page and kept with the save.
- Main menu > Options > Advanced > Cut Content (Off by default; global, kept in the preferences, read at a level's load):
  Kerwan's citizens "Fred 1 / 2 / 3" (classes 915..917, 14 placements) stay instead of retiring on their first frame and
  turn to face Ratchet near them (no collision); each is put on the ground under its
  placement at its first update (seven stood 0.03 to 0.25 above it). `RAC1_CUT_CONTENT=fred` for testing
  (docs/advanced.md, "Cut Content"). Port inventory: the Bolt Thief's "second behaviour", the Snagglebeast's unreferenced
  draw, L18:0x2ea1f8, the oxygen element, Orxon's turning citizen and the unregistered item classes corrected.
- Cut Content: Kerwan's citizens no longer stand in their rest pose with the arms out (#128): they play the idle of
  Nebula G34's citizen (class 1105, the same skeleton), read from the player's disc at the level's load and put in their
  classes' sequence slot from host memory; without it they keep the rest pose (docs/advanced.md, "Cut Content").
- Cut Content: Eudora's Transport Ships (class 484, `RAC1_CUT_CONTENT=ships`): their update ported from the beta build
  (retail's retires them): hidden until Ratchet enters their box, they fly their path and drop the enemies placed for
  them (Circular Saw Enemies, Blarg Troopers), two with a short scripted camera (docs/advanced.md, "Cut Content").
- Options > Language > Voice (Same as Text, the default; English, French, German, Spanish, Italian; Japanese with the
  Japanese data disc): the spoken language apart from the text's, for the dialogue, the scenes, the Vendor, the movies
  and Ratchet's efforts (`voice_language` in the preferences, `RAC1_VOICE_LANGUAGE`; docs/settings.md, "Voice").
- Options > Language, in the main menu and the pause menu: Text (the game's language, main menu only, as the game's own
  page), Voice and Subtitles as left / right rows; Subtitles can be set before New Game, is kept in the preferences and
  put in every new or loaded game (docs/settings.md, "Language").
- Mouse: a Direct mode, the new default (Options > Controls > Mouse Mode): the mouse turns the camera, and the aim while
  strafing or aiming, by an angle proportional to its movement (raw motion where the system has it), with no stick
  simulation, acceleration or speed cap; its own Aim Sensitivity while aiming; Stick keeps the earlier simulated right
  stick (#117).
- Keyboard and mouse defaults: the right mouse button aims (L2), the thumb button and F swing the wrench, Left Ctrl also
  crouches, and the mouse wheel (a new kind of binding on the Controls page) goes through the weapons (#117, #61).
- Next Weapon / Previous Weapon: two new actions (the wheel and X by default, bindable on the pad too) that put the
  quick select's next or previous weapon in hand without opening it, or move its ring's selection while it is open (#61).
- Advanced > Vibration (experimental; Off, Low, High; High with New Game's Modern): the gamepad vibrates for damage, death, hard
  landings, nearby explosions, each weapon's shot (by weapon), the wrench's hits, bolts and the ship's flight, through the
  kernel's force feedback on Linux and XInput on Windows, with no new library; the game's state is only read (#10).
- Vibration: each event a short pulse with a crisp end (the motors used to keep the last, weakest strength of a fade
  until the next event on Linux: the kernel's ff-memless ignored a stop right after an upload); a DualSense driven
  through its own output report (Linux hidraw, Windows HID): its two actuators as left and right, so explosions, hits,
  the thrown wrench and flying enemies are felt from their side (#10).
- Advanced > Adaptive Triggers (experimental; Off, On; a row shown only when the pad in use is a DualSense, kept as the machine's preference;
  On in Modern): L2 and R2's resistance by weapon with Modern aiming, the light bar by health; on Linux the pad's hidraw node
  needs a udev rule, else the kernel's force feedback is used and the log says so (docs/input.md) (#10).
- Advanced > Skip Cutscenes (Original, Always; Always with New Game's Modern): Start skips every in-engine scene and
  movie on every planet, through the game's own skip, as on Veldin and in Challenge Mode.
- Advanced > Aiming: Modern, No Zoom, Modern aiming at the normal camera distance, as Ratchet & Clank 3's lock-strafe (#70).

### Discs
- The European PAL disc version 2.00 (the "Platinum" re-release, a later build, 1.02) is supported as the game's disc:
  its own region table `data/regions/SCES-50916-2.00.txt` (chosen by the boot executable's sha1), with a unit for the base
  executable's core, which that build moved (loaded back at the North American addresses when the game starts:
  `src/game/ovl/region_core.cpp`). Its changed functions that the port generates are translated from its own code (stand-ins), so
  they carry the 1.02 build's behaviour; those the port has by hand run the North American port, where the 1.02 Fixes and 1.02
  Gameplay rows bring the 1.02 changes ported so far, as on the other discs.
  New `tools/overlay_match/region_maps.py check-core`. Its stand-ins' jump tables find their `case` labels (on Rilgar
  a stand-in's switch fell through to its default every frame, leaking its stack frame until the EE stack reached the
  level's data: the crash on arrival) (#64, #127).
- Corrected Texts (main menu > Options > Advanced, Off by default, global; RAC1_CORRECTED_TEXTS for testing): with the
  North American disc, the European and English strings the later discs correct (the Italian memory card messages' French
  wording, the Spanish map legend in Italian, French ammo messages, a German card message...: 73 strings) shown as the PAL
  disc 2.00, the PAL disc 1.00 or the Japanese disc has them. Those discs give "the corrected texts" as data discs: a PAL
  disc beside the North American one is now taken, only its levels' gameplay files extracted (about 11 MB).
- 1.02 Fixes (main menu > Options > Advanced, Off by default, global; RAC1_FIXES102=<n>,... for testing): the later
  build's own fixes ported onto the North American code, first batch: New Game keeps the sound settings, explosions leave
  moby slots free, at most 20 Glove of Doom agents, the Thruster-Pack's jump sound, an animation's next frame kept in its
  sequence, Ratchet's colour pulse in cutscenes, the talk prompt, the pause menu's goals and counter.
- 1.02 Gameplay (main menu > Options > Advanced, Off by default, global; RAC1_GAMEPLAY102=<n>,... for testing): the later
  build's fixes that change how the game plays, ported onto the North American code (the levels' own copies too): the
  RYNO's targets from the target list, the Visibomb's steering ending in the talk / vendor state, deadly ground for
  Ratchet in the Hologuise, the hoverboard's ride-off and quicksand in a vehicle, the guards of the characters that take
  Ratchet's input, his tilt to the ground, the Hologuise's use. The weapons' generated code takes host calls on the North
  American build's functions only (`host_ntsc`, `tools/codegen/gen_asm.py`).
- Setup: without `--iso`, every disc image in `assets/iso/` (whatever its name; and the ones the setup already knows) is
  identified by its boot executable's sha1 and picked: the game's disc (the one already set up, else NTSC-U, else PAL
  1.00, else PAL 2.00), the data discs that give something (the Japanese disc; a PAL disc beside the North American one),
  the others not used with one line saying why (a PAL disc beside the PAL game's disc, the pre-release builds, a second
  image of a release). An image added later is
  picked up by the next setup (`--check` says so); `--iso` / `--data-iso` still win; `--remove-data-disc` forgets one data
  disc, `--discs` prints the choice. The setup no longer removes the other region's live link in `assets/iso/`
  (docs/setup.md, "Which disc images").
- Data discs: `./setup.sh --data-iso <image>` (repeatable, kept for the next setups; `--no-data-discs` forgets them) adds
  another release's disc as a source of data only; the Japanese disc (SCPS-15037) is extracted into its own folder and
  gives the Japanese voices (docs/setup.md, "Data discs"). Discs are told apart by their boot executable's sha1: the PAL
  disc 2.00 is no longer taken for 1.00, and the Japanese disc's serial is SCPS-15037 (not SCPS-15055).
- The setup no longer extracts again, at every run, a data disc it finds again in `assets/iso/`.

### Launcher and setup
- Launcher: Settings > Disc images lists the disc images the setup finds and what each one is for (game disc, data disc,
  not used and why); **Add a disc image...** adds one where it is (its path in `assets/iso/more-discs.txt`, nothing
  copied), **Remove the data disc** removes one (`--remove-data-disc`). With no image chosen, the setup picks the game's
  disc itself (docs/launcher.md, "Settings").
- Launcher: a new launcher is downloaded only once the player says yes, and checked against the SHA-256 the release lists for
  it before it replaces the running one; the Windows launcher's file properties name its company, product and description, and
  each release has a `.sha256` file beside each launcher. docs/launcher.md says how to check the file and report an
  antivirus false positive (F-Secure's `Drop.Win64.APC.HEUR`, #115).

### Platforms
- macOS on Apple Silicon (#119): a Metal renderer, the Vulkan renderer's code on a Metal layer, its shaders made from the
  Vulkan GLSL at build time (glslc and SPIRV-Cross: `brew install shaderc spirv-cross`, which the setup asks for); NEON for the
  vector units' SIMD, checked bit for bit against SSE (`tests/neon/vu_neon_equiv.cpp`); the POSIX layer on macOS; the movies
  with Homebrew's FFmpeg. The game state over a five-level run hashes the same as on Linux. See [Metal](docs/metal.md).

### Performance
- The world's draws that cannot fail the alpha test (opaque textures and vertex colours) drawn with early depth testing and
  without the alpha test's second pass, OpenGL and Vulkan: the world's GPU time about a fifth to a third less (Novalis 0.97 to
  0.81 ms, Pokitaru 1.85 to 1.36 headless); the same picture (`RAC1_PERF_OPAQUE`). See [Performance](docs/performance.md).
- The MRP chain reader: the GS memory's 16 / 8 / 4-bit addressing by tables, an indexed texture's palette decoded once, an
  effect's textures taking turns at one address keeping their GPU texture, the DMA data read in place, and the VU1 program
  ports found without hashing their code again after each upload: its time a frame about halved (Novalis 1.2 to 0.5 ms); the
  same game state (`RAC1_PERF_GS_MEM`, `RAC1_PERF_VU1_LOOKUP`, `RAC1_PERF_XGKICK`).
- The world's preparation: the level's texture table no longer copied three times a frame, a tie / shrub packet repeated for
  the next instance reusing the previous one's work, the tfrag lists' and program 7's working memory kept, program 7's
  vertices made once instead of once per triangle corner (`RAC1_PERF_TEXTABLE`, `RAC1_PERF_PKT_MEMO`, `RAC1_PERF_TFRAG_ALLOC`,
  `RAC1_PERF_VU7`); the same picture.
- Kerwan, Rilgar, Umbris, Batalia, Gaspar and Oltanis: the levels' palette blend (two palettes mixed into a texture each frame)
  works out each palette entry once instead of once per texel: about 0.12 to 0.035 ms a call on Kerwan; the same game state
  (`RAC1_PERF_PALETTE_BLEND`).
- The collision segment test's triangle loop and the moby transform clamp each VU operand once instead of at every op (the same
  values; `RAC1_PERF_VU_CLAMP`).
- The generated game code's VU0 operations skip building the VU0 flags in the routines that never read them (176 of the
  generated files): the game code about 5% less time a frame (Veldin 1.25 to 1.18 ms); the same game state (`RAC1_PERF_VU0_NF`).
- Ambient Occlusion MXAO lighter (no stored level 0: the pyramid from level 1, the face's normal and the near taps from the
  depth's gathers): 5120 x 1440 on a Radeon 890M, Vulkan 6.5 to 4.8 ms, OpenGL 8.2 to 6.2 ms; MXAO 1/2 a little less; the other
  modes unchanged (`RAC1_AO_PROF` times each pass).
- The EE journal's pages appended without a zero fill, and the moby observer's record made in place (`RAC1_PERF_COPIES`); the same
  picture and game state.
- Tried and left off by default, the gain too small to measure here (each exact or nearly so; docs/performance.md): the sky drawn
  after the leading opaque tfrag batches (`RAC1_PERF_SKY_LATE=1`), a cache of the Euler conversion's rows
  (`RAC1_PERF_EULER_CACHE=1`), a cache of the mobys' collision meshes for the segment test (`RAC1_PERF_COLL_MESH=1`).

### Fixes
- Surface Detail's water put back where the lighting batches' reformat (2a468fe) left its lines out: Rilgar's harbour and canals,
  Novalis's gorge, stream, waterworks and cave columns, Hoven's water under the town (they drew as the game's water, no reflection).
- Windows: a game folder on a drive that is not NTFS (exFAT, FAT32: an external drive) lost `clang.exe` (#126, #88): MSYS2's
  clang package has it, `clang-cpp.exe` and the two `x86_64-w64-mingw32-clang*.exe` as hard links to `clang++.exe`, which
  those drives cannot hold. `toolchain.ps1` (and the launcher, before it runs an older one) copies the missing linked files
  from their target (`lld.exe`, `llvm-cov.exe`, `unzip.exe`, `libdeflate-gzip.exe` too), says when the drive is not NTFS,
  and names the drive's file system in the antivirus message when it is still missing.
- Options > Graphics > Monitor: two monitors with the same name ("Generic PnP Monitor" twice) are told apart by their place on
  the desktop ("Generic PnP Monitor (at 1920,0)"), so the one chosen is the one the game opens on after a restart (#111).
- Vulkan: the world's push constants are 128 bytes, not 144, and the ambient occlusion's 176 bytes of parameters are in a
  uniform buffer: past the 128 bytes some drivers (Intel's) have, which can draw a level black (#113). At the start the log
  names the device and checks every feature, limit and target format the renderer relies on: a missing one is named and the
  game opens with OpenGL; without `shaderFloat64` the tfrags are made on the CPU, and a lost device is said in the log (#113).
- OpenGL: the ties, foliage and mobys (Ratchet too) no longer vanish or turn into floating pieces of terrain and dark shapes from
  one frame to the next on some integrated GPUs (an Intel UHD 620 under Windows, #113): each draw now finds its data through an
  instanced vertex attribute instead of `gl_BaseInstance`. The same picture elsewhere.
- Intel GPUs (a UHD 620 under Windows, #113): with Vulkan the tfrags (the terrain) are made on the CPU on an Intel GPU of
  generation 9 or older, whose doubles are slow, and elsewhere a level's first tfrag dispatch is split into short submits and
  timed (too slow: the CPU from then on; `RAC1_TFRAG_CPU`); the world's texture loop is bounded so a driver cannot hang on it.
  With Intel's Windows OpenGL driver the world's and mobys' multi-draws go as single draws (`RAC1_GL_SINGLE_DRAWS`, the same
  picture); the log names the OpenGL driver and its uniform limits, and a world or moby program that does not link says so.
- Vulkan and Metal: the timing of a level's first tfrag dispatches now decides on every level: the chunks of a frame of
  fewer than 64 tfrags (the first frames of most levels: Kerwan, Rilgar, Hoven, Drek's Fleet...) are filled up with the
  frame's own tfrags again instead of left out, so the slow-GPU fallback to the CPU (`RAC1_TFRAG_CPU`) is no longer
  skipped there (#113, found in #116).
- Setup: a build folder configured for a compiler that a system update has since replaced is configured afresh, and a build
  that fails in a kept build folder is tried once more from a fresh configuration before the update gives up: an update no
  longer needs a new game folder (#114).
- The levels' seas near the camera: on OpenGL a clipped triangle reaching behind the eye was drawn through it in some frames
  (Pokitaru, swimming among the posts: the near water white or dark every few frames, with any lighting and any option); it is
  now cut at the near plane, as Vulkan did, and Vulkan draws the near water it had left out.
- Water: Novalis's water gets its material every frame and after any save's load: a sea's `surface` line now names its effect
  texture, not the GS block it is given that frame (which moved with what was drawn before it; the river lost its material a
  quarter of the time, Rilgar's canals a third). The level files' lines re-derived; a line naming a block still works as before.
- Water: Pokitaru's sea no longer flashes at the far islands' and the rocks' feet with Surface Detail High: the picture's
  reflection faded to the sky's where a pixel covers more than about half a unit of water, Surface Detail's ripples faded wave by
  wave where finer than the pixel (the glint widened instead);
  still camera at the start's dock, 32:9: the far sea's flashing pixels 14 533 -> 1 578 (Surface Detail Off: 1 889).
- Materials: a level takes 254 emissive surfaces and materials, not 30: past the 30th the lines were dropped ("metal rendering
  gives up after a set number of marked metals", #102), and with Anya-Thoughtmane's batches 2 and 3 seven levels ran out (Gemlik 76
  of 202, its bolts among them). A `classes.txt` line takes a slot only on the levels that have its class; the slots' table is a
  storage buffer now (OpenGL and Vulkan), the Vulkan lighting uniform buffer 5632 bytes.
- Materials: a polished metal (roughness under about 0.4) no longer shows a sharp, jumping mirror of the last frame: the picture
  is mixed in less and blurred, a hit is tested more tightly, and a moby never mirrors its own last pose (#102).
- Materials: a metal's mirror is dimmed in the sun's shadow and on the faces turned from the sun (#102).
- Lights files: a line the game does not understand is said in the log at the level's start.
- Lights: a light on a moby's joint (`emit moby ... joint <n>`) is placed in the joint's own frame, so it follows the joint where
  the editor put it: before, the frame's origin was the model's origin carried by the joint, and the light swung round with the
  joint - Clank's green eyes on Novalis lit in front of and under Ratchet, the Kerwan dogs' eyes the ground (#102). The editor's
  pick takes the joint that carries the surface at the point and the moby whose surface is nearest; Anya-Thoughtmane's joint lines
  were converted (Clank's eyes now on Clank, moby 601 joint 4; the dogs' on their eyes, joints 53 and 54; the vendor's light on
  joint 30, Aridia's spot lamps on joint 3, the rest unchanged in place).
- Debug menu: changing level (the Levels tab, `RAC1_GOTO`) during a movie stops the movie first, as its skip does: its sound
  no longer plays on and its last picture no longer stays on the screen over the next level (#101). Testing: `RAC1_MOVIE_AT`.
- Debug menu: the free hoverboard's jump plays once (take-off, in the air, landing) and goes back to riding, as the race board's
  on Kalebo III: before, the riding played the jump's animation on a loop. Every jump is the same, 0.93 up and 0.6 s long, as
  the race board's, whatever the frame's length; a held cross does not jump again (#101).

### Debug tools (`--debug-tools`)
- Debug menu: an Enhancements tab switches the lighting, the shadows, the lights, the occlusion, the sun rays, the materials, the
  emissive surfaces, the ambient particles (by kind) and the grass live, with each one's profiler time; "Save as
  my settings" keeps them. The light editor has an Aim for the lights per class; the profiler has a Grass stage.
- Debug menu, Enhancements: a Water reflections row (Off, Low, Medium) next to Surface Detail, live, with its cost; "Save as my
  settings" and the preset combo take it (Off is saved as Low: the Graphics page has Low and Medium); under it, with Medium, the
  planar view's resolution (1/2, 1/3, 1/4; this run only).
- Debug menu: the levels' seas (water, lava, sand) can be picked and given a material (Lights tab, aimed or clicked; Textures tab,
  "Seas drawn"); a distant surface can be picked; the ambient particles have a tab of their own, with Solo per line.

## 0.6.0

The modern renderer draws the whole game itself: the GS replica no longer runs beside it, and the
HUD, the menus and the levels' water, lava and sand seas are drawn natively too. The setup extracts
the whole disc into `assets/disc/`, and the game reads those files, no longer the disc image. Also
new: Anya-Thoughtmane's lighting passes, emissive surfaces, surface materials and the mobys lit by
the point lights for the modern lighting, the light editor's new tools, optional ambient particles
(rain, snow, embers, dust), the Vendor's Buy All Ammo option, a game frame about a fifth cheaper on
the CPU and less GPU time, the setup on the Steam Deck and other immutable Linux systems, and the
fixes from the 0.5.0 reports. Playtested on Linux; the Vulkan renderer and the modern lighting are
experimental.

### Graphics
- **The levels' water, lava and sand seas** (VU1 program 7's surfaces: Rilgar's harbour, Gaspar's lava sea, Aridia's sand sea,
  Hoven, Umbris, Novalis, Kalebo, Drek's fleet..., the levels' baked shadow meshes and the nanotech orbs) are drawn by the modern
  renderer from the game's own geometry, in the world's projection: no side cut or wedge in a widened view, fogged as the GS fogs
  them, and with Lighting not Original they take the sun's shadows, the point lights, and emissive / material lines (`surface`).
  `RAC1_MRP_SEAS=0` for the old path. OpenGL and Vulkan.
- **The GS replica out of the modern renderer:** it reads the frame's chain itself (`mrp_chain`, on a worker of its own) and
  draws the HUD, text, menus, fades and the menus' pictures with OpenGL or Vulkan (`mrp_2d`), the same pictures as before (the
  reference images unchanged, the game's state the same); the Vendor's screens' item and monitors are the modern renderer's mobys
  now; a new level's first frame keeps the loading screen's picture. The replica stays the faithful reference (`RAC1_MRP=0`,
  "VU emulation"; `RAC1_MRP_CHAIN=0` to compare).
- **Ambient particles** (Options > Graphics > Ambient Particles: Off by default, Low, High): our own dust, ash, embers,
  fireflies, light dust in the sunlight, rain with splashes and snow, per level from its light file (`particles` lines,
  editable in the debug menu's Sun tab); Batalia's rain and Hoven's snow drawn in place of the game's own while it is on. OpenGL
  and Vulkan. See [Ambient particles](docs/particles.md).
  - After the first playtest: embers and ash can rise from the level's lava itself (`source lava`, `rise`: points on the open
    lava faces of the level's collision near the camera, drifting slowly in the air's currents), as Umbris's (the
    Snagglebeast's cave) and Gaspar's now do, none away from the lava or indoors; the wind is steady unless a line asks for
    gusts (`gust`); Hoven's snow is a calm, light snowfall; Batalia has rain only, and it shows over the sea behind it.
  - No rain, snow or ash under a roof - Batalia's covered hall, Hoven's rooms, any tunnel or ledge -, and no splashes or
    materials' rain rings there: the level's collision seen from above (the height of its topmost face, read once per level on
    a thread of its own) keeps them out, softly at the openings; no box to place by hand. See
    [Ambient particles](docs/particles.md#under-a-roof).
- **Sharper menus:** the menus' render targets (the Vendor's monitors, the pause menu's item models) are drawn at the window's
  scale, their text and models as sharp as the rest of the 2D (`RAC1_2D_RT_SCALE=1` for the PS2's size, the original's softer
  look). The Vendor's screens' text, icons and item pictures are smooth again, as before the chain reader (they were blocky at
  any window larger than the PS2's: the panels took the nearest filter, the moby programs' last texture state was missing).

### Lighting (the optional modern lighting, still experimental)
- **The levels' own suns from Anya-Thoughtmane's lighting pass** (#90, #101), set with the debug menu's Sun tab: Veldin,
  Novalis, Kerwan, Eudora, Umbris, Gaspar, Orxon, Pokitaru, Hoven, Gemlik Base, Quartu, Kalebo III, Drek's fleet and the Veldin
  finale get a sun of their own or a new one (to playtest); Aridia keeps its sun from the skybox's planet. See
  [The level's own sun](docs/lighting.md#the-levels-own-sun).
- **Anya-Thoughtmane's second lighting pass** (#102) on Veldin to Rilgar: emissive surfaces, lamps by class and by hand, merged
  with ours. More lamps light the world on Veldin and Novalis (nanotech crates, fires, plasma beams, landing pad, eyes, bombs),
  and lights per object class follow the objects the game spawns later. Novalis's Buzzers light with their green eyes, and the
  Blarg ship (Novalis's drop ship, Gemlik's ships of the skill point) lights from its orange and blue lamps, which glow, instead
  of from inside its hull.
- **Ratchet and the other mobys are lit by the point lights:** the lights placed by hand, the lights per class and the
  automatic emitters, per pixel as the world (they had only the game's own lights; #110). OpenGL and Vulkan.
- **Emissive surfaces:** a level's light file can mark a texture (`emissive <tfrag|tie|shrub|moby> <class> tex <n>
  [strength] [threshold]`) that keeps the original lighting's brightness where the sun's shadows and the relighting would darken
  it (lamps, screens, panels painted in textures), marked in the debug menu's Lights tab; Veldin's domed building lamps and
  Novalis's landing pad lamps, neon tubes and bulbs are marked (#102).
- **Surface materials**, a new Options > Graphics row Surface Detail (Off, the default; Low; High). A level's light file tags a
  texture `material <tfrag|tie|shrub|moby> <class> tex <n> <type> [a] [b] [c]` - metal, wet, puddle, lava, water, mud,
  quicksand - lit and animated over the PS2 texture (specular with Fresnel, wet ground with puddles and rain ripples, a slow
  flow); High adds reflections from the last frame's picture and the lava's heat shimmer. `rain on` and `sky r g b` per level.
  Tagged in the debug menu's Lights tab. Batalia's platform, railings and buildings (metal) and its paved ground (puddles, rain)
  and Umbris's swampy ground (mud). The puddles, ripples, rain rings and the lava's pulse are placed by an exact integer noise,
  the same on every GPU and driver. A metal's roughness works as it reads - low is polished, a sharp highlight and a clear
  mirror of the sky (and on High of the picture), high is brushed (#101). See [Materials](docs/materials.md).
- **Sun Rays off per level:** a level's light file can turn them off there (`sun_rays off`; the debug menu's Sun tab has a
  checkbox for it, saved with the file). Off on Blarg's station, Rilgar, Batalia and Oltanis, from Anya-Thoughtmane's lighting
  pass (#101). See [Sun rays](docs/lighting.md#sun-rays).
- **Ambient Occlusion at half resolution:** every mode has a 1/2 variant too (SSAO 1/2, SSAO+ 1/2, HBAO 1/2 beside GTAO 1/2),
  upsampled by the blur with the full resolution's depth: about 45 % less on Vulkan at 5120 x 1440, a little softer; the full
  resolution stays each mode's default. See [Lighting](docs/lighting.md#ambient-occlusion).
- **The light editor** (debug menu, #101): click on the picture to pick a surface or an object part (the crosshair stays), a
  light added at the clicked surface (just off it along its normal), lines for a moby class on every level
  (`data/lights/classes.txt`, a "For every level" box; a level's own line wins), a moby light on a joint of its pose (`emit moby
  ... joint <n>`, for the Buzzers' flight), and a Textures tab: the level's tfrag, tie, shrub and moby textures as thumbnails
  with their classes, a click to mark one emissive or give it a material. Its Save no longer changes the numbers of a level's
  light file: each Save took one unit off the last digit of the `emit` lines' offsets, colours and aim (the game rounds toward
  zero, as the PS2 does, and the file was read and written so), and the file's comments and lines now stay where they were.
  See [Lighting](docs/lighting.md#the-light-editor).

### Gameplay
- **Buy All Ammo** (Options > Advanced, Off by default): an All Ammo entry first in the Vendor's list, as in Up Your Arsenal:
  one purchase fills every weapon's ammo through the game's own purchase steps, or with too few bolts as much as they pay for,
  weapon by weapon in the list's order. The entry is an item of the game's own list, so it scrolls, highlights and wraps as the
  weapons do, and the Vendor's and the PDA's screens open on it. See [Advanced options](docs/advanced.md#buy-all-ammo).
- **New Game's presets:** Experimental turns on every graphics enhancement at its top (GTAO, Sun Rays High, Surface Detail
  High, Ambient Particles High; Original and Modern turn them off); Modern and Experimental turn on Buy All Ammo, Original off.

### Launcher and setup
- **The whole disc extracted:** the setup extracts the disc into `assets/disc/` (about 6,800 files, 3.9 GB: the levels' data,
  the scenes, the dialogue, the music and the movies, cut along the disc's own tables), each file checked against the image,
  and the game reads those files instead of the disc image: it no longer needs the image once the setup has run (keep it for
  the updates that regenerate from it). Done again only when the disc image changes (`--force disc` to redo it); a game
  started without the files says to run the setup again. `RAC1_READ_ISO=1` reads the image itself, to compare, and
  `rac1-native --setup --compare-disc` reads every sector both ways. See [Setup](docs/setup.md#the-discs-files).
- **The Steam Deck (SteamOS), Bazzite and other immutable Linux systems:** the setup sees that the build's packages cannot be
  installed there and gives the commands that build the game in a distrobox (or toolbox) container instead (exit status 20;
  `--check-system` checks the system only), and the launcher offers to set up that container, builds the game in it and starts
  it from it, with a script to add to Steam for the Gaming Mode (#108, #109). See
  [Setup](docs/setup.md#steam-deck-bazzite-and-other-immutable-systems).
- The game writes `progress.json` in its data folder for the
  [RAC Native launcher](https://github.com/RAC-Native/rac-native-launcher): the planet played, the planets reached, the share
  explored and the time played (thanks @mat-f96, #107). See [The launcher](docs/launcher.md#progressjson).
- The setup no longer trusts its record of a step whose files were deleted since (`assets/generated`, or part of it: the moby
  or world assets, the generated code, the overlay maps, the boot executable): it says which is missing and makes it again,
  instead of leaving the game without the modern renderer's assets until `--force`. The game says so at start too when those
  assets are missing, and points to `./setup.sh`.
- `./setup.sh --update` on the development channel no longer resets a local `main` that has commits of its own (after a
  stable update had checked out a release); `--update --native-arch` is kept for the rebuild; Ninja builds show their progress
  on Linux too.
- The launcher: Cancel right after a task starts stops it on Windows too; restoring a saves backup only writes inside the
  memory card's folder; the status of a running task is no longer replaced by a late refresh.
- The update check on the development channel offers main's latest commit even when it is more than 250 commits ahead.

### Performance
- **The game's update on a thread of its own** while the main thread draws the pipelined frame (a window's default): the host
  frame costs the update plus the frame's preparation, its drawing beside them; the game's state the same, word for word. With
  the two changes below, a game frame costs about a fifth less (Rilgar 12.2 to 9.7 ms, Kerwan 13.8 to 12.0 ms, headless at a
  2528 x 686 window with LOD 3 and the modern lighting), the main thread's own work about half. The debug menu's Display tab
  (Game update on its own thread), `RAC1_GAME_THREAD`. See [Performance](docs/performance.md).
  - The MRP world's triangles and batches are built on the scene's worker, no longer on the main thread when the frame is drawn
    (`RAC1_MRPW_BUILD_THREAD=0` for the old way).
  - The moby joints' pose (0x250fe0) keeps the VU0's registers in SIMD registers through its hot loops, two matrix chains at
    once on a CPU with AVX2: about a quarter less time for the joints and skinning, the same results bit for bit
    (`RAC1_VU0_SIMD=0` for the old way; oracle batch 470).
  - A pipelined frame's modern lighting and ambient particles read the game's memory as it was when the frame was prepared (a
    copy), no longer the next update's.
- The chain worker's time with the modern renderer: Rilgar at 5120 x 1440 3.8 to 2.4 ms a frame, Gaspar 6.2 to 5.3 (program 7's
  kicks no longer assembled, the effects of a widened view's real ranges no longer kept, the texture uploads written a transfer
  at a time).
- **The sun's shadows:** the mobys over a cascade's static cache are put back and drawn in up to four rectangles instead of one
  around them all, and the two far cascades' mobys are drawn every other frame in turn: the cascades' GPU time 2.1 to 1.3 ms on
  Rilgar, 2.4 to 0.6 on Kerwan, the same shadows (a far cascade's moby shadow a frame late every other frame)
  (`RAC1_SHADOW_CLUSTERS=1`, `RAC1_SHADOW_FAR_EVERY=0` for the old way). The cascades draw only the moby parts that reach them:
  about a tenth less again (Rilgar 1.7 to 1.5 ms, Kerwan 2.2 to 2.0), the same shadows (`RAC1_SHADOW_PART_CULL=0` for the old
  way). OpenGL and Vulkan.
- The modern lighting's world at 5120 x 1440: the second pass of an alpha-tested batch (its failing pixels, no depth written)
  is tested LESS, so the pixels the first pass drew are not shaded again: the world's GPU time 10 to 15 % less (Rilgar 5.3 to
  4.8 ms, Kerwan 12.5 to 10.9); a few pixels in a million (a failing pixel exactly on another surface's depth) are no longer
  drawn (`RAC1_MRPW_P2_LESS=0` for the old way). OpenGL and Vulkan. See [Performance](docs/performance.md#gpu-round-3).
- Vulkan: the ambient occlusion reads the 3D's depth where it is instead of copying it every frame: GTAO at 5053 x 1371 about a
  quarter less (Rilgar 4.1 to 3.1 ms of GPU, Kerwan 5.0 to 3.9; GTAO 1/2 2.8 to 1.7), the same picture
  (`RAC1_AO_DEPTH_COPY=1` for the old way). See [Lighting](docs/lighting.md#ambient-occlusion).
- Vulkan: the last frame shown (the pause menu's and the fades' picture) is copied only when something reads it, not every
  frame: 0.6 ms of GPU at 5120 x 1440, the same pictures (`RAC1_LAZY_CAPTURE=0` for the old way).
- The 2D's textures are kept and reused: a texture decoded again with the same pixels (the title's menus', every frame) stays
  the same image, and a changed image refills a free GPU texture of its size; the boot to Kerwan held 1835 GPU textures (2293
  in a windowed run) where it now holds 9, the pause menu made a texture and remade a render target every frame and now makes
  none. The same pictures. `RAC1_2D_TEX_STATS` counts them.
- The texture caches (the decoded textures, the 2D's, the effects' atlas, the GS replica's) are emptied at each level change:
  they no longer grow from level to level (about 40 MB less resident memory after a 10-level chain).

### Fixes
- When the computer falls behind (or with V-Sync on a 75 Hz display) and a frame runs two or more of the game's frames, the
  frame after no longer reuses the undrawn frame's drawing data without what it needs: the game no longer freezes at Aridia's
  arrival, and no stray graphics programs run on Kerwan, Rilgar and other levels (#104).
- Windows: the build failed with MSYS2's current Clang ("'gnu::noinline' attribute cannot be applied to types" in
  moby_joints.cpp, #112).
- Widescreen: Rilgar's water near the camera no longer loses a wedge (a dark band across the water, the sea bed showing
  through) or shows a flat, stretched patch: the large water triangles that cross the whole 4:3 frame were stretched as if they
  were full-screen 2D, their corners past the frame's sides moved to the window's edges.
- Vulkan: the effects (glows, trails, smoke, the levels' seas) no longer make a new graphics pipeline for every batch of every
  frame, never freed: the game's memory no longer grows the longer it runs (Kerwan, 2400 frames: 403 to 370 MB), and the
  effects' draw costs a quarter of what it did.
- Vulkan: a few frame-timing fixes: objects freed between two frames (a level's load) wait for the frame that may still use
  them, the shadow maps' views are no longer freed while a frame draws into them (a Shadow Quality change), each swapchain
  image has its own "rendering finished" semaphore, the per-frame buffers are aligned as the GPU asks (Intel and other GPUs
  that need more than 16 bytes), and the debug menu's overlay no longer recreates the render scale's images every frame. The
  tfrags' resident colours are a buffer per frame in flight: a frame's colours were written while the frame before's compute
  shader could still read them (a one-frame colour glitch was possible).
- The settings files (graphics, Advanced, controls, the console's language), the memory card's saves and the setup's copy of
  the boot executable are written to a temporary file and renamed over the old one: a crash or a full disk while writing no
  longer leaves a file cut short (a save lost, or the settings back to their defaults).
- Windows: with the game's update on its own thread (the default in this release), the game's coroutine is no longer resumed
  from a thread that is not a fiber (undefined in Windows' fiber API, most likely a crash; found by reading the code).
- Options > Sound's 5.1 / 7.1: the reopened audio device's thread gets real-time priority again, as at start.
- The game no longer reads its Advanced settings file every frame while the title's logos and intro play.
- `RAC1_PROGRESS` is honoured in a normal (windowed) run too, as the launcher's page says; it was dropped without
  `--debug-tools`.

### Debug tools (`--debug-tools`)
- **Hoverboard anywhere** (Player tab): on Rilgar and Kalebo III, gets Ratchet on the hoverboard race's board where he stands,
  as the board itself does when he walks up to it, and off again when unticked. On every other level, a free board (Kalebo
  III's board drawn on Ratchet's feet, his own board animations read from Kalebo III's data, our own riding with the game's
  collision): the stick steers and speeds up, cross jumps; in the water, below the level, in a pit or after a long fall he is
  back on foot on the last solid ground. No race rules. OpenGL and Vulkan. Testing: `RAC1_HOVERBOARD_AT`.
- The Profiler with Vulkan: the sun cascades' stage is closed where OpenGL closes it (left open, the GPU's work after the
  world's draw without a stage of its own counted as the cascades'), and the point lights' cube shadows have their own stage.
  The chain stages and worker are named for whichever reader runs ("Chain worker", "2D, HUD").

### Code clean-up
- Removed code nothing used any more: the first GS renderer (`GsRenderer`, `gs_state`: its `GsPrimitive` also clashed with the
  VU interpreter's), the old VIF unpacker, the first VU0 helpers (`runtime/kernel/vu0.cpp`), the level loader's file-path
  variants, unused helpers in the movie, sound, memory and format code, the temporary `RAC1_VU7_WHERE` trace.
- Bounds checks that could overflow (the level files', the disc's directory records, `ByteReader`), the job pool safe if two
  threads ask it at once, the VU profiler's clock on ARM64, compiler warnings.
- `RAC1_MRP_CHAIN_CHECK=1` compares the modern renderer's reading of each frame's chain with the GS replica's, field by field.
- Docs checked against the code: env-vars.md's defaults, the update settings' place (Main menu > Updates), the setup's PAL
  disc, the launcher's buttons, and other out-of-date statements.

## 0.5.0

The first release from the [RAC-Native](https://github.com/RAC-Native) organization on GitHub: the
project moved to <https://github.com/RAC-Native/rac1-native-game> (the old address redirects), and
the updater, the update check and the launcher use the new address. Windows is no longer
experimental: players have played through the game on it, and the new launcher, attached to the
release, installs and updates the game with a double-click on Windows and Linux. Also new: an
experimental Vulkan renderer (opt-in), a widescreen HUD, the modern lighting reworked (the level's
own sun, sun rays, six ambient occlusion modes), 5.1 and 7.1 sound, less CPU time for the game's
own update, and the fixes from the 0.4.0 reports. Playtested on Linux; the Vulkan renderer is
experimental.

### Graphics
- **Vulkan (experimental, opt-in):** a new Graphics row, Renderer (OpenGL, Vulkan), draws the game
  with Vulkan 1.3 instead of OpenGL 4.6, from the next start; `RAC1_RENDERER=vulkan` for one run.
  Everything the modern renderer draws is there (the world, the mobys, the effects, the modern
  lighting with its shadows, occlusion and sun rays, the HUD and menus), the debug menu and its
  Profiler too. OpenGL stays the default, and the game falls back to it when Vulkan cannot start.
  Its shaders are compiled when the game is built, with `glslc` (an optional package the setup now
  lists). See [Vulkan](docs/vulkan.md).
- **Vulkan:** the pause menu opens at once, as with OpenGL (the game stopped for about a fifth of a
  second first: the paused picture was read from slow memory about 50 times).
- **The full frame, always:** the Overscan row is removed. The thin slivers the game itself leaves
  at the frame's edge as a HUD element slides away (the Suck Cannon's gauge, the air meter), which a
  TV hid, are not drawn. Older settings and saves with the row load fine.
- **Widescreen:** water, lava and the sand sea are cut at the sides of the widened view in fewer
  places (Gaspar's lava): the game's own on-screen test now sees the wider view. A few surfaces are
  still cut, listed in [Rendering](docs/rendering.md#widescreen-and-render-scale).
- **Widescreen:** the Visibomb's camera view is green with scan lines across the whole screen, and
  its out-of-range static covers the whole screen too (both stopped at the 4:3 middle).
- **Widescreen:** Aridia's sand sea near the camera is no longer dropped at the sides of a very wide
  view (32:9).
- **Widescreen HUD:** a new Graphics row, HUD (4:3 Original, 16:9, 21:9, 32:9, Fit Screen), spreads
  the HUD over a wider box when the 3D is widened: the ammo, the quick select and the other elements
  the game puts at the left move left, the bolts, the air meter and the others at the right move
  right; health and the centred messages stay. On a 32:9 screen, 16:9 or 21:9 keeps it within a
  glance of the middle. 4:3 Original, the default, is the original's layout.
- The title menu's frames and the Vendor's monitors line up at any Field of View and in widescreen
  (#68).
- Text scaled up by the modern renderer no longer shows thin lines from the neighbouring letters
  (#76).
- Faster: the Gadgetron Vendor's screens and some of the GPU work; no more hitch when the pause
  menu opens.
- **V-Sync and the frame-rate cap:** with the cap on Unlimited the pictures now come on the game's
  60 a second, as with the caps of 60 and above (they came at the end of each frame's work, unevenly
  on a 240 Hz display). The debug menu's stats overlay counts the pictures presented (it counted the
  host loop's turns, about 120 for 60 pictures), and the log says what V-Sync was set to and what the
  swaps do. See [Settings](docs/settings.md#graphics).

### Performance
- **Less CPU time for the game's own update** (the EE code, on one thread as on the PS2), the game's
  state the same bit for bit: the VU0 macro ops keep their flags in registers through the mobys'
  joints and the moby draw loop, and the renderer's moby scene (the chains' decoding, the draw lists'
  transforms) is built on several cores (`src/jobs`, deterministic). With the modern lighting at
  5053x1371 and the widened view, the game's update went from 14.2 to 12.1 ms a frame on Kerwan, 12.7
  to 11.1 on Rilgar, 9.7 to 8.5 on Hoven, the moby draw lists from 2.3 to 2.0 ms (Kerwan).
- **`./setup.sh --native-arch on`** compiles the game for your own CPU (AVX2, AVX-512 where it has
  them): about 8 % less again (Kerwan 11.2 ms, Rilgar 10.3, Hoven 7.9), the same game state. Off by
  default: such a build runs on that CPU only.
- The Profiler tab splits the game's code into its parts: the game logic (mobys, hero, particles,
  camera), the rendering preparation the game's code does (world passes, moby pass, joints and
  skinning, effects) and the host's re-runs for the LOD slider and the widened view.

### Lighting (the optional modern lighting, still experimental)
- **Shadows without tiers:** a point is lit or in shadow, whatever blocks the sun, near or far;
  overlapping shadows no longer add up or cancel.
- **The level's own sun:** a level's file can turn the sun where the game's direction leaves whole
  areas in the shade (Novalis, Kerwan, Eudora, Oltanis, Quartu; on Aridia it comes from the big
  planet in the sky, on Gemlik Base from the sun in its skybox); the debug menu's Sun tab edits it
  live. Kerwan's sun now comes low through the
  first tunnel's mouth, the city backlit.
- **The world lit by our sun:** the baked key light is taken off the world and the mobys and put
  back from the sun, times its shadow, so lit and shaded ground follow the same sun.
- The original's drop shadows are no longer drawn with the lighting on.
- **Interiors** come from the level files (Orxon's base's first rooms, a closed room on Blarg): the
  sun turns off there with a short fade. The old check of how much of the view sees the sun is off
  by default.
- **Shadow Strength** (Options > Graphics, 50 to 100 %, default 70 %): how much of the sun a shadow
  hides.
- **Lights per object class:** every object of a class can be a light, from the level's file:
  Novalis's neon tubes and hanging bulbs, Kerwan's street lamps, Oltanis's plaza lamps. A lamp can
  be aimed down (a pool of light on the floor under it): Novalis's neons now light the floor and the
  walls below them, which a flat plate under the yellow press had put in its shadow, and were too weak.
- **Sun Rays** (Options > Graphics: Off, Low, Medium, High): shafts of light from the sun where the
  sky shows through the scene. Medium is the earlier Low, High the earlier High at a finer
  resolution, Low a cheaper Medium (settings and saves with Low read as Medium, High as High).
  Facing the sun under an open sky they no longer wash the whole picture out: the sky's broad glow
  stays near the sun and the shafts through openings keep their light; what is bright gains less.
  The steps differ in strength too (Low the earlier Low's, High the earlier High's, Medium between).
  No Sun Rays in the ship's flights (leaving a planet, and between planets on the loading screen),
  where the sun was still the planet left behind (#66).
- **Ambient Occlusion** has six values (Off, SSAO, SSAO+, HBAO, GTAO, GTAO at half resolution), and
  each mode is now visible and different (#75).
- **AO Intensity** (Options > Graphics, 25 to 125 %, default 75 %): how dark the ambient occlusion
  is. The characters and objects get less of it than the world (Big Al's face and arms in his shop
  were too dark); the ground around them keeps its contact darkening.

With Lighting on Original (the default) the picture is unchanged.

### Audio
- The game's sound is no longer 6 dB quieter than the movies: the master volume is read as the
  original's sound driver reads it (#21).
- The sound driver closer to the PS2's: an SPU2-style reverb, the original's autopan, the voices
  summed in 32 bits, fixes to the ADPCM decoding, and volume changes ramped so they do not click.
- The reverb routed as on the PS2 (#86).
- The reverb's pipe preset no longer fills the slide down Novalis's sewer pipe with static; two of
  the studio presets corrected.
- **5.1 and 7.1 output:** Options > Sound's last row steps Mono, Stereo, 5.1 and 7.1. The world's
  sounds come from their direction, the dialogue from the centre. See
  [Settings](docs/settings.md#sound-51-and-71).

### Launcher and setup
- **The launcher**: one file to download and open, attached to each release, `rac1-launcher.exe`
  for Windows and `rac1-launcher-linux-x64` for Linux. It downloads the game, sets it up from your
  disc image, updates it (and itself), starts it, and backs up, restores and deletes saves. It
  follows the update channel (stable releases, or development: `main`), the same setting as the
  game's own. On Linux it offers to install the packages the build needs (your desktop asks for your
  password). When the game closes right after starting, it shows why. See
  [The launcher](docs/launcher.md).
- Windows: the game no longer drops `RAC1_PYTHON`, which the setup sets for the game's setup mode.
- An update from the source zip leaves the files the new version does not change as they are: the
  build then recompiles only what changed, instead of the whole game at every update (an update
  with nothing new took 6 minutes on a 20-thread PC, now a few seconds).
- An update stopped before it changes anything (no network, local changes) no longer leaves its
  backups behind (a copy of the program, about 350 MB, and of the generated code).
- Windows: the setup no longer fails downloading GLFW with "error adding trust anchors" when the game's
  folder has a space in its path (#79, #69, #63): MSYS2's certificate files, left empty by its
  CLANG64 tool there, are made again by `tools\windows\toolchain.ps1` (also on a setup made before).
- A code generation job whose Python crashes ("Fatal Python error", #72) is run once more on its own.
- A clearer message when the program disappears after the build (an antivirus removing it, #69).
- Windows: the setup checks the C compiler too (clang, beside clang++): when it is missing, `toolchain.ps1`
  installs the compiler again and the setup says so, instead of CMake failing (#88).

### Fixes
- Pre-rendered movies no longer add to the time played, as on the PS2 (#24).
- The Controls page: a mouse movement no longer rebinds the D-pad, only the sticks, as the page's
  help says (#61).
- Gamepads: every gamepad the game recognises is read and their inputs merged, not only the first one,
  so a virtual or silent device can no longer hide the real pad (#98). The Controls page names the
  pad last used, and the log lists every joystick at start.
- With the Mirrored Levels cheat, strafing (Strafing, RAC 3) no longer draws the level unmirrored,
  which reversed the controls, and the Modern aiming camera stays over the right shoulder (#95).

### Debug tools (`--debug-tools`)
- **Profiler** tab and overlay: the frame time (a graph, min / avg / max / p99 / 1 % lows), every
  stage of a frame on the CPU and on the GPU with the bottleneck, the threads' CPU, the memory and
  the GPU's, exports to CSV and to a Chrome trace; `RAC1_PROFILER_DUMP` and the others for headless
  runs. Off until opened: nothing is measured.
- **Unlocks** tab: gives and takes back the items, the goodies, the weapons and their ammo, the gold
  bolts and the gold weapons, the skill points, the cheats (unlocked, and switched on one by one), the
  Challenge Mode (which shows the pause menu's Goodies) and the planets on the ship's map, one by one
  or all at once with "Unlock everything", writing what the game's own code writes.

### Building
- The generated code is compiled without debug info (the same machine code): a faster setup, less
  memory per compile job and a program of about 140 MB instead of 335 MB. `RAC1_GEN_DEBUG_INFO=ON`
  keeps it for debugging.
- The CI also builds on Linux ARM64. It does not block yet: the ARM64 port is in progress (#78).
- The game frame's coroutine switches stacks with a hand-written switch on x86-64 and ARM64 (from the R&C2
  port), not `ucontext`, which macOS deprecates and Android lacks; `RAC1_COROUTINE=ucontext` compares.

## 0.4.0

Bug fixes from the 0.3.0 reports, and almost all of the game's code is now ported: of the code the
game runs, one function is left (see the [port inventory](docs/port-inventory.md)). The whole game
has been played through to the end on it, and the start of a New Game+ checked; tested on Linux only
so far.

### Crashes
- **Quartu:** the crash under water when the air meter runs low (very likely #48's at the Box
  Breaker path): the game asks for a sound that does not exist, which the PS2 ignores.
- **Kalebo III:** the crash during the landing scene in widescreen with a raised level of detail.

### Gameplay
- **Modern aiming** aims up and down with every weapon that fires in a direction (Devastator,
  R.Y.N.O., Visibomb, Pyrocitor, Tesla Claw, Morph-o-Ray, Suck Cannon), and the gloves' throws land
  nearer or farther with the aim (#48).
- **RAC 3 movement:** jumping during a standing wrench throw (#50).
- The camera no longer locks for a second after a strafe (#56, thanks to MJorink).
- Giant Clank's triangle attack no longer leaves streaks behind (#51); the laser beams on Drek's
  fleet move instead of hanging frozen (#53). Every particle type of the game is now ported.
- Kerwan's hanging cables are caught as in the original (Kerwan's own rail search).
- The Metal Detector's display now shows on every planet, not only Batalia and Drek's fleet.
- **Quit Game** now goes back to the title screen and its main menu, as the original, instead of
  closing the game.
- A cutscene started while strafing no longer keeps Ratchet in the strafe pose (#40).
- The pause menu's **Goodies** pages after finishing the game: Cheats, In-Level Movies, the
  Sketchbook, the Epilogue and the Skill Points text.

### Graphics
- **Widescreen (16:9, 32:9):** the water, lava and sand sea are no longer cut at the 4:3 sides (#6);
  thin far objects (Gaspar's antennas and spires, far plants) are no longer missing at a raised
  level of detail or in widescreen.
- Force fields, Quartu's Hologuise gates and Orxon's O2 barriers are see-through and tinted instead
  of black (#52).
- The Vendor's screens on Aridia, Eudora, Umbris and Oltanis (the Tesla Claw page) (#47, #48).
- Hoven: the ice cube around Ratchet is whole again (#48).
- A high Field of View no longer clips the sky (a black band at the top, Pokitaru's sky after
  surfacing), and the ship menu's planets are no longer drawn as squares.
- The starry sky in the loading screen's flight after Load Game from the title, with the lighting on.
- **Modern lighting** on Batalia to the Veldin finale: rooms and corridors no longer go dark under
  the roof's shadow; false lamps on Gaspar and Orxon removed.
- A **Monitor** row on the Graphics page, to choose the screen for fullscreen (#44, thanks to CDCast).

### Windows and the updater
- **Update now** without git: a clone that git cannot update is updated from the source zip,
  keeping your own files (#47). (Players on 0.3.0 without git need to update by hand once.)
- Windows: a click in the console no longer freezes the game (QuickEdit off), the frame timing is
  more precise, and alt-tab from fullscreen / a minimized window no longer breaks the picture (#41).
- Window sizes down to 640x480 (#46).

## 0.3.0

**Every planet of the game is ported**, up to the final fight with Drek, the credits and the end
menu. The planets after Orxon are new and **not fully tested yet**: expect bugs and glitches; some
polishing work is still to do. Tested on Linux only so far.

### New planets
- **Pokitaru** (finished), **Hoven**, **Gemlik Base** (Qwark's space fight), **Oltanis**, **Quartu**
  (Giant Clank), **Kalebo III** (Gadgetron's headquarters, the hoverboard race), **Drek's fleet** and
  **the Veldin finale**, each with its own build of the hero's code, its classes, effects, cameras
  and sounds, ported from the game's code and proved against the original.
- **The end of the game:** the credits, the last movie and the end menu (a new game keeping your
  weapons and bolts, or back to before the fight with Drek).
- The PDA now opens the Vendor on every level.

### Performance
- Faster vector math (SSE2), a faster dispatch of the game's callbacks and lighter renderer passes;
  the experimental lighting is faster too. The game's own state is unchanged.
- The levels are read straight from the disc image: the setup no longer copies them (335 MB less).

### The updater
- **Update now** from the update notice: the game closes, updates its sources (git, or the release's
  source zip), runs the setup again and restarts. Source only, as always; local changes are never
  overwritten (#13).
- A dedicated **Updates** page on the title's main menu: the check on / off, the channel (Stable /
  Development) and **Check now**.

### Also new
- **Strafing movement** (Advanced): R&C 1's movement with the strafe and the strafe flips (#34).

### Fixes
- Batalia's cutscenes out of sync: the pause menu now pauses the dialogue and music as on the PS2 (#23).
- Particles that froze in place on several planets (smoke, debris, effects), as the helicopter
  bullets did before.
- Kalebo III's race HUD showed its text in the wrong colour.
- Experimental lighting: the sun's shadow no longer flips when entering buildings (#3).
- The black bars of the 4:3 view were missing (#39).

## 0.2.1

Windows fixes, confirmed by a player on a laptop with an NVIDIA GPU (#35):
- On laptops with two GPUs, the game now starts on the dedicated one (NVIDIA or AMD) instead of the
  integrated one. A choice made in Windows' settings or in the driver's panel still wins.
- The flickering (the title's scene in a wrong view, the menus' frames disappearing) is gone: a
  frame that came sooner than the game's next one was drawn again with the wide-screen projection
  applied twice.
- `play.cmd` checks that the setup is up to date and, after a new version or an unfinished setup,
  offers to run it again. The setup no longer redoes everything when run from another Windows shell.

## 0.2.0

### New
- **Batalia, Gaspar and Orxon** are ported and playable: Batalia's rain, its turret and the Trespasser
  puzzle; Gaspar's lava and the Pilot's Helmet (it could not be picked up before, on any level);
  Orxon's toxic goo, Clank's section and Ratchet's part with the O2 mask.
- Weapons and gadgets shared by every level: the Drone Device's drones, the Morph-o-Ray's chickens
  and its HUD element.
- **The European PAL disc** (`SCES-50916`) works on its own, without the North American disc (#12). It
  runs in the PAL game's own 60 Hz mode. Ten functions that the PAL release changed are still
  temporary versions, not yet proved against the original (see the Setup page).
- **Windows support, experimental** (#11): the same sources build on Windows; `setup.cmd` downloads
  everything it needs, and `play.cmd` starts the game.
- **An update check** (#14): at start the game checks GitHub for a new release and says so at the main
  menu. It downloads nothing, and can be turned off in Options > Advanced. A work in progress.
- **The oracle is in this repository** (`tests/oracle`, [Oracle](docs/oracle.md)): the tests that prove
  each port against the original code.

### Fixed
- Controllers missing from the controller database (for example the GameSir G7 SE) were ignored: on
  Linux, Xbox-style controllers now get the Xbox layout automatically (#1).
- The language chosen in the game is kept for the next start, as a PS2 keeps its system language (#15).
- Below 60 fps (the 30 FPS cap, V-Sync at 75 Hz, a heavy scene) the game lost frames: it ran slow and
  the movies' sound fluttered (#4, #22; better on #8 and #24).
- Effects turned black or invisible after a while on Aridia on NVIDIA cards (glows, smoke, bolts, the
  sand), which could then crash the game (#19; to be confirmed on NVIDIA).
- The air meter left a line at the screen's edge after diving (#5).
- The Vendor showed a chicken icon and 0/0 ammo for the centre weapon (#27).
- Kerwan's helicopters' bullets froze in mid-air (#26).
- Advanced options changed at the main menu were lost if you quit without playing.
- On Windows, the setup failed with a disc image whose path contains `&` (#35).

## 0.1.0

Milestone 1: the game playable from Veldin to Umbris, on Linux, from the North American disc.
