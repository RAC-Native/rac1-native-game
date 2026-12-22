# Player protection after the dev merges

The RAC1 baseline is an archive of `a20e4de4` with its exact engine gitlink
`3e4cfa9`. The candidate at `49bd1680` includes the dev merge and pins
engine `14f02f5` (merged `f5ce95f`). Both Release builds used GCC, Ninja,
the same generated sources and dependencies, dev tools and the lobby enabled.
No game data or local profiles are committed.

## Reproduction

The commands below omit the machine's heavy-flock, systemd limits and private
XDG directories. Each process case uses a separate temporary home per machine.
Use the same generated tree and dependency paths for both builds.

```bash
mkdir -p "$T/base/engine"
git archive a20e4de4 | tar x -C "$T/base"
git -C engine archive 3e4cfa9 | tar x -C "$T/base/engine"
for source in "$T/base" "$PWD"; do
    build="$T/game"
    if [ "$source" = "$T/base" ]; then build="$T/dev"; fi
    cmake -G Ninja -S "$source" -B "$build" -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_CXX_FLAGS_RELEASE="-O2 -DNDEBUG" -DRAC1_GENERATED_SRC="$generated" \
        -DRAC_ENGINE_DIR="$source/engine" -DRAC1_NET_LOBBY=ON -DRAC1_UNIT_TESTS=ON -DRAC1_DEVTOOLS=ON
    ninja -C "$build" -j2 rac1-native save_r1s_test save_system_test
    ctest --test-dir "$build" -R 'save_(system|r1s)_test' --output-on-failure
done
for suite in net control; do
    cmake -G Ninja -S "../rac-engine/tests/$suite" -B "$T/$suite" -DCMAKE_BUILD_TYPE=Debug
    ninja -C "$T/$suite" -j2
done
ctest --test-dir "$T/net" --output-on-failure
"$T/control/control_test"
for c in coop shared three planet coop-save shared-save shared-r1s saves kill stall gaspar offline; do
    python3 tests/net/online_profiles.py "$T/game/rac1-native" assets --case "$c" --baseline "$T/dev/rac1-native"
done
```

Both save suites passed 2/2. Network tests passed 31/31 in 48.01 s and
the control test passed. The two offline runs matched on the entire
2,830-frame hash trace and 33,570,816-byte dump at frame 2,780.

The destination test presses Circle before a virtual save, verifies no normal
or recovery write, then relaunches and uses Down twice and Cross twice.
The paired tests use different local slots and English and Italian text.
They issue the same virtual command at tick 720 and press Save Game in both
private menus with simulated pad edges. The guest reloads recovery in a fresh
process and also reloads the normal slot for R1S. The preference edit checks
the local voice selection across a role swap. Headless runs disable automatic
console preference writes, so the console file check alone is insufficient.

Initial overlapping runs of coop-save and shared-save reported card error 22
while the private menus were open. The independent pause exports succeeded.
An isolated card write and the combined runs with the menu opened after
the virtual command succeeded. Simultaneous operation on the card path remains
unverified. Shared R1S passed in both orders.

All twelve cases above passed in the final step A runs. The following notes describe the earlier build.

# Player settings and save validation, 22 December 2026

Both checkouts use `feat/net-player-protection`. The game pins engine `e23d0ee`.
The offline reference executable was built from game dev `83cc47a5` with its gitlink
`cd11498`. All game runs used local data on Linux. No data or save files are in the commits.

## Commands

From the game checkout, `T` was the temporary build root and `B` the configured Release
build with dev tools, network lobby, unit tests and the local generated sources.
`$T/baseline` is the reference executable. The two engine test builds use Debug.
The game harness creates separate temporary homes, settings and cards per peer.

```bash
T=/tmp/rac-protect.J5DMaGwB
B=$T/build
nice -n 10 ninja -C "$B" -j10 rac1-native
ninja -C "$B" -j6 save_r1s_test save_system_test
ctest --test-dir "$B" -R 'save_(system|r1s)_test' --output-on-failure
"$T/control/control_test"
ninja -C "$T/net" -j6
ctest --test-dir "$T/net" --output-on-failure
git diff --check
git diff --cached --check
git -C ../rac-engine diff --check HEAD~1 HEAD
```

The game built successfully. Both save tests passed, the control test returned
`control: ok`, and the engine suite passed 31/31 in 59.48 seconds. The diff checks passed.
A separate syntax check of the players translation unit with the lobby macro removed
also passed. It used the existing Ninja command to keep the generated include paths.

```bash
(cd "$B" && python3 - <<'PY'
import subprocess, shlex
line = next(s for s in subprocess.check_output(["ninja", "-t", "commands"], text=True).splitlines()
            if s.endswith("/net/players.cpp"))
cmd = shlex.split(line)
cmd = cmd[cmd.index("/usr/bin/c++"):cmd.index("-MD")] + ["-fsyntax-only", cmd[-1]]
cmd.remove("-DRAC1_NET_LOBBY=1")
subprocess.run(cmd, check=True)
PY
)
```

## Four slots at three simulated RTTs

Run from the game checkout. The baseline archive received only the test and its registration.
The existing candidate build directory came from `cmake -G Ninja -S ../rac-engine/tests/net -B "$T/net" -DCMAKE_BUILD_TYPE=Debug`.

```bash
mkdir -p "$T/base-engine"
git -C ../rac-engine archive cd11498 | tar -x -C "$T/base-engine"
cp ../rac-engine/tests/net/test_pad_latency.cpp "$T/base-engine/tests/net/"
sed -i 's/rooms presence pad_record /rooms presence pad_record pad_latency /' "$T/base-engine/tests/net/CMakeLists.txt"
cmake -G Ninja -S "$T/base-engine/tests/net" -B "$T/devnet" -DCMAKE_BUILD_TYPE=Debug
for d in net devnet; do
    ninja -C "$T/$d" -j8 net_pad_latency && "$T/$d/net_pad_latency"
done
```

Both executables passed. The test drives three real Session and Lockstep instances with
four slots for 1,800 frames at 60 Hz. The loopback transport advances at 1 ms intervals
with fixed symmetric delay and no loss or jitter. The edit arm sends six reliable 30-byte
requests, 45-byte broadcasts and a sequence in the lead input. All peers must apply
each edit on the same tick. The candidate must meet the measured baseline and the
unedited stream in the same build. Aggregate stalls count missed simulation frames
across the three peers. The longest wait and maximum input lead are in frames.

| RTT | Dev stalls | Edited stalls | Longest wait, both | Max lead, both | Four-slot ticks per message |
| --- | ---: | ---: | ---: | ---: | ---: |
| 60 ms | 76 | 76 | 1 | 4 | 16 |
| 90 ms | 201 | 201 | 3 | 6 | 16 |
| 110 ms | 828 | 828 | 4 | 6 | 16 |

The cap comes from `floor((1024 - 10) / (4 * 15))`. The previous 45-byte record
fit five ticks. The high stall count at 110 ms remains a limitation. This measures
engine pacing under simulated delay. It does not measure internet routing, rendering
time, music, or a full state transfer over a WAN.

## Game processes

The following expands the local test wrappers. Each case was run individually.
The baseline argument is used only by `offline`. GPU selection is specific to this machine.

```bash
export RAC1_GPU=890M RAC1_GPU_WATCH=0 RAC1_RENDERER=opengl VK_LOADER_DRIVERS_DISABLE='*nvidia*'
ulimit -c 0
for c in coop shared three planet coop-save shared-save shared-r1s saves kill stall gaspar offline; do
    python3 tests/net/online_profiles.py "$B/rac1-native" assets --case "$c" --baseline "$T/baseline"
done
```

| Case | Result | What was checked |
| --- | --- | --- |
| coop | PASS | Different controls, aim, movement, camera, rings, HD Menus and audio. Guest edit and host rule edit apply at matching ticks. The only injected mismatch is at tick 780. Repair skips unchanged profiles. The processes exchange roles. |
| shared | PASS | Same checks for a Shared room, including leaving and forming a room with reversed roles. |
| three | PASS | Three processes with distinct profiles. The last peer takes the earlier heroes from a snapshot. All three apply the third hero's edit once on one tick. |
| planet | PASS | Two different profiles, level 1 to 2, second hero placed again, owners retained, no checksum divergence. |
| coop-save | PASS | Both peers perform a numbered save. Normal host card updated, recovery on both, guest card byte-identical, only the guest gets the keep prompt. |
| shared-save | PASS | Same card and recovery checks in a Shared room. |
| shared-r1s | PASS | The host wrote a normal R1S slot and both peers wrote recovery. The guest’s existing offline R1S was byte-identical. |
| saves | PASS | Host BIN and PC pair written. Recovery loads level 1 after relaunch with the normal saves directory. Unrelated slots and original files unchanged by loading. |
| kill | PASS | Host R1S and recovery committed before a forced process kill. The recovery reloads on restart. |
| stall | PASS | The 15-second watchdog disconnects and restores the local profile. |
| gaspar | PASS | The second hero's Pilot's Helmet action executes on both peers without divergence. |
| offline | PASS | Exact match against `83cc47a5` for 2,830 frames of 8,196 page hashes and all 33,570,816 bytes of EE RAM plus scratchpad dumped at frame 2,780. |

The settings tests use real private menu state with scripted edits. The rule fixture
steps the four gameplay rows and flips the mono/stereo word through the ownership guard.
The recovery fixture invokes the same recovery reader as Square in Load Game.
The tests have no physical controller or audio output and do not visually inspect the
menu or measure wheel timing. The offline result covers this replay.

## Intermediate runs

The same commands above were used throughout. The wrappers `bash "$T/run2" --case CASE`,
`run4`, `run5` and `run6` select disposable copies of the game so a rebuild cannot replace
a running executable. `bash "$T/test" --case CASE` runs the build directly.
Each offline invocation included `--baseline "$T/baseline"`.

| Run | Cases and results |
| --- | --- |
| Initial transport | `run2` Co-op passed. |
| Initial persistence | `run2` saves and kill passed. |
| First RTT comparison | Both engines produced identical values. An initial extra 90% throughput floor failed at 110 ms for both. The rerun checks the fixed dev limits at each RTT and the unedited control. Both passed. |
| First combined run | `run2` planet and three failed because the new fixture wrote literal backslash-n separators. Co-op missed the second placement during the role swap. Shared reported an enqueue failure when broadcasting to an empty roster. Corrected the preferences writer, spaced the scripted transitions and addressed rules to roster members. |
| Second combined run | `run4` planet, coop-save and shared-save passed. Three failed an assertion that the last guest should log the earlier guest's placement. It received that hero in the join snapshot. The test now checks the placement on the first two peers and applied profiles on all three. |
| Full rerun | `run5` passed all eleven cases then present, including offline. |
| Repair optimization | `run6` passed coop, three, planet, offline, saves, kill, stall and gaspar. Shared's second host was already paused when its partner rejoined. The script now gives the emergency disconnect more time before the original host closes. The runner was terminated with status 143 during coop-save, before shared-save. Those cases were run again separately. |
| Final build | After moving pending event replay after the join snapshot, all 12 cases passed individually with the build executable, including the new Shared R1S case. |
