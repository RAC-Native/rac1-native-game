# Playing online across versions and discs

## Versions (cmake/sim_compat.txt)

Two machines play together only when they compute every frame the same way: the handshake requires the same `sim:<id>`,
a hash of the sources the simulation is made of (cmake/sim_id.cmake). A new release whose changes leave the simulation as
it was (menus, the lobby, drawing, sound) would otherwise get a new id and split its players from the last release's.

A line `<this build's sim id> <the release's sim id>` in cmake/sim_compat.txt makes the build ask the release's id
(`RAC1_SIM_BASE`). It is written only after the proof:

1. single player, byte for byte: a scripted run (`RAC1_RAMHASH`, `RAC1_SIM_INPUT=shipskip`) of the build and of the
   release, the per-frame RAM hashes identical;
2. online on the same disc, both ways: Co-op and Shared with the release as host and as guest, a transfer committed and no
   desync (the laptop's net tests, ProgettiNas rac1-scratch/net-tests, tests 5-7).

Any later change to the sources gives a new id that no line names: the build is a version of its own again until it is
proved and its line written.

## Behaviour fixes (src/game/enhance/session_fix.h)

A fix that changes what the simulation computes would split players. Such a fix goes behind `session_fix(SessionFix::kX)`,
with the released behaviour in the `else`: off in a session that shares frames (Co-op, Shared) while `RAC1_SIM_BASE` is
the release named in its `since`, on everywhere else (single player, Separate). It comes on in sessions at the release that
stops playing with that base.

## Discs

The handshake's `x.disc:ntsc-u` / `x.disc:other` (as in 0.9.0): Co-op and Shared need the same class; Separate takes any
disc (the host offers both, required by neither). The build string `rac1/1/<version>/<disc>/<mods>` names the exact disc
for the online list and the messages.
