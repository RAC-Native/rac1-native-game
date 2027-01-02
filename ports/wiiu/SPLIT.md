# Two local players on the TV

Choose Local, two players, then Side by side or Top and bottom. Connect
the desired controllers before play. Pro and Classic controllers take seats
in channel order at the start. The GamePad takes the next free seat, so it
drives player 1 when alone. Each controller keeps its seat until Local ends,
even when disconnected. A returning Pro or Classic is recognised by Bluetooth
address. Single player merges all pads. The GamePad keeps the TV mirror and
its own debug menu.

For a direct start use `RAC1_MULTIHERO_SPLIT=2` and
`RAC1_MULTIHERO_SPLIT_LAYOUT=0` (960 × 1080 each) or `1` (1920 × 540
each, the default). With widescreen off, each stacked view centres a 720 × 540
picture in its half. Use `RAC1_MULTIHERO_P2=walk` for a scripted second pad.
The Local page starts a synced game. The test setting uses the existing
multihero test rules.

During realtime gameplay with both heroes placed, a composite normally
takes two 60 Hz ticks. Only the last tick builds the picture. The loop can
catch up another pair if late. Menus, the shop and cutscenes use their own
pacing. Headless comparisons keep their specified step count. Set
`RAC1_STEPS=2` on both sides to check pairs without the wall clock.

## What it gives on the console

2 January 2027, top and bottom, the second Ratchet walking by a script, steps 1,800 to 3,200 of each level. The game keeps its speed everywhere: 60
steps a second. What gives way where the two views are too much for a pair of steps are the pictures, never the game.

| Pictures a second | Levels |
| ---: | --- |
| 30 | Veldin, Novalis, Eudora, Orxon, Hoven, Gemlik, Oltanis, Quartu, the fleet, Veldin the second time |
| 28 to 29 | Pokitaru (the second Ratchet doing as the first), Aridia, Umbris |
| 27 | Blarg, Kalebo III |
| 25 to 26 | Gaspar, Batalia, Rilgar |
| 24 | Kerwan |

296 to 428 MB stay free. On Kerwan the game's thread (core 2) is what is full: the two cores that draw and prepare wait for it some 40% of the time.

## What to measure

* The two views share the TV colour buffer. Each uses its own viewport,
  scissor, GX2 ring slot and register history. The first pass flushes and
  the last presents. The chain reader and world take their inputs before
  the next camera can reuse the working lists. Level geometry and texture
  caches stay resident. The primary view also culls at the unsplit aspect
  for the lighting that writes back to the game.
* The extra render runs beside the first view's draw on the game thread.
  The next update can run beside the second view's draw. With
  `RAC1_WIIU_TIMING=1`, look for `[split]` every 120 pairs. It times the
  extra draw-list build including the save, excluding input waits, restore,
  chain processing and GX2. The step numbers are inclusive. Check
  `[pace]` for total steps and host frames and the display flip log for
  delivery. The host timing window counts composites. The GPU markers
  and native world counters count individual views.
* For an A/B check run the same binary twice with two heroes, view 1
  and isolation enabled in both. Add only `RAC1_MULTIHERO_SPLIT=2` to B.
  Compare the whole EE RAM and scratchpad after every step and the
  multihero parts. The extra view uses the host packet area also used by
  online room menus. These modes must stay mutually exclusive.
* Direct EE writes bypass the page journal. WiiuSplitMemory preserves
  renderer work areas, while the players' hook isolates game objects.
  When adding a level draw callback, check for persistent writes, including
  animation ticks inside the callback. Batalia's banner is an example.
