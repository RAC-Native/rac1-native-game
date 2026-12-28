# Player activities in RAC1

For the common contracts see [Player activities in a running world](../engine/docs/player-activities.md).
RAC1 opts in on the multiplayer branch. The engine has no knowledge of
planets, save formats, controller combinations, script addresses or object
classes. Keep those in the game when adapting another chapter.

## Who owns a change?

| Data | Authority | How it reaches other machines |
| --- | --- | --- |
| Output mode and mix, volumes, subtitles, language, vibration, adaptive triggers, menu layout and physical bindings | Local device | Apply presentation locally. Use reference values for shared computation. Preserve personal values when writing a save. |
| Movement, aiming, camera settings and Quick Select configuration | Player | Apply edits to that hero through numbered events. Every machine can then run that hero with the same inputs. |
| Buy all ammo, fast fades, skip policy and Quick Select pause | Session host | Apply the rule bits at a common tick. The Quick Select pause is never sent: online the world does not stop, and it stays the host's own preference. |
| Equipment requests | Player | Submit the changes from the private menu as ordered actions for that hero. |
| Personal slot and recovery copy | Local device | Private Save Game screen at entry, including Shared before a meeting. An occupied slot requires confirmation. Circle opts out. |

The same machine can have a local language and simulate the host's language
word. The listening mixer likewise applies mono or stereo separately from
sound commands that drive the simulation. A guest changing a preference
must neither transmit an audio command to the world nor persist host settings.

## Private screens and shared time

`room_menu.cpp` uses the real game widgets against private EE memory and a
GS snapshot, including the state of an unfinished upload. Finish the world
picture before entering the private copy and restore world memory after the
menu draws. Reuse the completed picture if lockstep is holding the same tick.
Split screen retains its still background. The slot picker reads local
summaries before card isolation. Selecting a slot only chooses the destination.
In Load Game, Square loads the separate online recovery copy when present.

In Co-op, boarding opens the galaxy map for that player. Confirming another
unlocked planet proposes a trip. Select + Cross accepts, Select + Circle
vetoes. The author already agrees. Use a fresh press so that firing or
jumping cannot accidentally consent. The leader authenticates the sender,
builds the electorate from admitted slots including local pads, and numbers
the proposal. A refusal, 1,800 ticks without unanimity, changed membership
or a committed transfer cancels the question. Recheck availability before
the shared departure. In a Shared room the same private map opens
without a vote. Only a confirmed flight ends the traveller's participation
in that room. See [boarding and travelling](multiplayer-modes.md#145-boarding-and-travelling-in-a-room).

## Script and object integration

* Convert one-based hero numbers with `rac::net::coop_player_id`. An actor
  receives script effects. A viewer only receives the camera, relevant HUD
  and input capture. An object already claimed by a hero keeps that hero
  instead of following the nearest player on the next tick.
* In `players.cpp`, the fighter classes are 1242, 69 and 1379. Run the
  cockpit callback on every peer in the pilot's context because it also
  updates targets. Discard its draw packet for another view. For transports
  318 and 1135, transfer the claim to the receiving object. Set visibility
  during the traveller's update so a draw callback cannot hide another hero.
  For Visibomb, read each hero's missile and count its own out-of-range time.
  Preserve the number of random draws across views.
* `scene_audience()` covers in-engine shots and FMVs. Direct scripts,
  automatic conversations, the prologue and finale are shared. Manual
  conversations elsewhere are treated as personal. This is a script flag
  heuristic. Check story conversations and individual boss triggers in a
  campaign before relying on it for new levels.
* During a shared shot all players watch. The other heroes receive neutral
  input and keep updating. A personal conversation leaves the other players
  in control. Run one world pass per scene tick. Only the triggering actor
  gets script movement. Disable regrouping in online rooms. When an extra
  hero occupies the canonical slot, its saved record temporarily holds
  player one.
* Movie duration and the actor's skip request advance with the simulation.
  Keep the waiting script until completion. Decoder throughput is local.
  The native join image includes the movie clock, audience and continuation,
  activity handles and per-player range timers. Rebuild all peers together.
  The lobby checks the source-derived simulation ID.

## Contacts in Clank sections

For an object that can affect several heroes, keep its update in the
world pass. Use the engine's `rac::for_each_contact` to sample candidates
in player order before applying any response. RAC1's `g_player_contacts`
switches to each candidate and restores the original context and game
mode afterwards. During a scene the script owns its actor. The other
heroes remain eligible. The single-player path stays in the level code.

* G34's electric barrier (1035) reads the wall each hero hit during
  collision resolution. Give each contact its own hit record even when
  the scene camera is far away. The bolts, sound, help counter and grace
  timer stay on the barrier.
* Orxon's source pads (1301) carry Clank to their assigned receiver (351).
  Keep the original radius and form check. Each traveller has a camera
  transition timer, advanced at the original cadence, including on receiver
  updates. Keep the glow and idle particles shared. A new player starts
  with no pending transition. The extra context word changes the native
  join and repair snapshot to version 11. Rebuild all peers together.

## Personal respawn

Online, retain one checkpoint pose per hero at the stock checkpoint save
site. Keep shared object and story progress intact. Sample at most twelve
on-foot poses per player, separated by 1.5 units after ten consecutive
grounded ticks. Ignore moving supports, vehicles, special gravity and
swings. Recheck the centre, four footprint points and overhead clearance
against the live map at respawn. A valid personal checkpoint takes
priority. Otherwise try the nearest recorded safe spot to the living
partner, then personal ground and the partner's checkpoint. If none pass,
wait for safe footing. The last death still triggers the game restart.

During the countdown skip the downed hero's update. Restoring an old pose
and animation list while the item's links keep advancing can create a
cycle during matrix evaluation. Reset the actor via the game's placement
function and restore their own health and inventory. Drop all remembered
poses at map change or slot reuse. Include them in admission and repair.

Run `respawn-host` and `respawn-guest` for two distinct saves, a respawn
command, a second one with a partner lifted off the ground and a third
death through the game's own death animation. The airborne test uses a
surface flag and a height offset. On real levels repeat at a Magneboots
wall, during a grind and on a Swingshot before the landing. Also check
the all-down restart.

## Regression

Build with `RAC1_DEVTOOLS=ON`, `RAC1_NET_LOBBY=ON` and `RAC1_UNIT_TESTS=ON`.
Run with isolated XDG directories and the project's resource limits.

```sh
ninja -C "$BUILD" -j2 rac1-native membership_test libmc_test save_system_test save_r1s_test
ctest --test-dir "$BUILD" -R 'libmc_test|membership_test|save_(system|r1s)_test' --output-on-failure
python3 tests/net/online_profiles.py "$BUILD/rac1-native" "$ASSETS" --baseline "$DEV_BINARY"
```

Use `--case NAME` for one scenario. The two-process activities use controlled
entry points. `flight-host` and `flight-guest` place the pilot and traveller
at Pokitaru's real objects. `scene` and `kerwan` start script 0 as player
two and compare scene length, world ticks and other hero frames. `movie`
decodes the video to its simulation deadline. `ship-map` checks private
boarding and continued ticks. `consent` sends a veto followed by a new
proposal and unanimity. `shared-slot` chooses a destination before meeting
a peer. The profile tests deliberately inject one mismatch at tick 780 to
exercise repair. Outside that injection a divergence is a failure.

Also test an ordinary playthrough with separate paths, a player leaving
during an interaction, real pads, audible mixer changes and each supported
renderer. Scripted entry tests cannot validate every route into a cutscene
or how a controller feels.

## Follow-up from multiplayer issue #202

Use a Shared room with Ratchet hosting and Clank as guest. Repeat with
roles reversed. Record the actor, views, game mode, planet, tick and
platform ID on both processes. Check both players at the same tick.

* **Lifts.** In mode 2 check that a passenger receives exactly one ride
  update per world tick. Also test a held hero in a mode 6 transition
  and at a vendor. A gap over two units can break the platform latch.
  Coordinate with the separate lift change on `fix/anya-202` before
  enabling displacement compensation. Applying displacement twice to a
  running hero would introduce another error. The initial scene tests
  did not place a hero on a moving lift.
* **Clank boundaries.** Run `g34-guest` and `orxon-guest` in Shared,
  then `g34-host` and `orxon-host` in Co-op with the players reversed.
  `RAC1_MULTIHERO_CONTACT=1|2` places both heroes at the real objects
  before and during script 0. Check the collision record on G34 and
  the destination and camera timer on Orxon. This controlled scene
  covers contact dispatch. Walking the full section while the other
  player enters a personal conversation remains a separate manual test.
* **Progress.** Run `guest-consent` for a Co-op flight proposed from
  the guest's galaxy map and approved by the host. `shared-map-back`
  backs out and opens pause without leaving. `shared-flight-host` and
  `shared-flight-guest` check independent departures and the Novalis
  completion event on both machines. `planet-order` starts apart with
  different unlocks, then injects new unlocks and row 3004 collection
  events in both directions. Compare the ship list against the unlock
  flags on both machines. These cases do not exercise manual traversal
  of every objective.
* **Rilgar and Kalebo III.** Run `rilgar-pair`, `kalebo-pair`,
  `rilgar-solo` and `kalebo-solo`. Repeat manually from the conversation
  through the award and the next playable tick. Also test ignoring the
  invite, retrying after a loss, another player leaving during the race
  and a bystander attacking the field. The reported post-race crash had
  no original stack trace. Keep logs from both processes.

## Hoverboard races

In Co-op or Shared, speak to the organiser as usual. The other active
heroes see Select + Cross to enter and Select + Circle to sit out.
They can keep playing. The invitation expires after 480 simulation
ticks. If the last person answers sooner, the start proceeds immediately.
Late arrivals and reused slots cannot take someone else's invitation.

The adapter in `src/game/net/race.cpp` uses the common invitation state.
The organiser and prize talk stay with the speaker. One course and one
field of rivals run in the world. Players take separate board mobys and
use their own hero blocks for lap, waypoint, time, boost and camera.
Rivals use a remaining active rider's context and only the Kalebo
Zoomerator can shoot a rival off its board. The Kalebo sea and death
height use the current actor for gameplay, with the displayed water
height chosen separately by view. Course scenery and music are shared.

The first human finish starts a 1,800 tick grace period. Finishers wait
while the other players continue. The game processes one result at the
organiser, in the winner's context for the prize. A loss returns the
riders to the organiser for another attempt without opening a global
retry screen. The race invitation and travel consent have separate
state. Only the latter requires everyone to agree.

The four process tests inject the conversation result at the stock
organiser, the responding peer’s Select chord before map dispatch and the last lap on
different ticks. The board and character logic, opponents and prize
script run in the game. This tests deterministic transitions. Steering
through three laps with gamepads, course visibility from outside and
the real dialogue choices still need playtesting.

Use `rilgar-late` to admit a third process during an active race. The
first guest stays on foot. The new guest starts at the organiser when
the placement template is a rider. The diagnostic expects an empty board
reference and a walking state on all three peers.
