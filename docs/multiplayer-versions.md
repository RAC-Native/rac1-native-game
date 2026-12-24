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

**The session's rules (Co-op).** Before that release a fix is also on in a Co-op play whose machines all have it. Each
guest offers its build's fixes to the host as its play starts (`kMsgFixOffer`, net_play.cpp); the host gives every guest
that offered the set every machine has (`kMsgFixes`: the tick and the set), at the play's start and at each join, before
the state goes; every machine takes it at that tick (`[net] tick N: session rules: <fix> agreed / not agreed`). A guest
that offers nothing (0.9.0) counts as having none: from its join on the play runs the released behaviour, and a fix off
stays off to the play's end (a later leave does not turn it on again). A host alone runs its own. 0.9.0 never sends or
reads these messages, and a 0.9.0 host gives none, so its guests stay on the released behaviour. Shared: a room's host (a guest
perhaps) gives its room's set at each join, from the offers the session's host passes on to every guest (`kMsgFixTable`);
a machine alone runs its own, and a newcomer to a room runs none until the room's host gives it some (a 0.9.0 room host
gives none). Testing: `RAC1_SESSION_FIXES=on` turns every fix on in any
session.

Fixes: `crate-settle` (Codex), `hud-sound` (the low air's beep, multi-hero-n.md 14.27).

## Discs

The handshake's `x.disc:ntsc-u` / `x.disc:other` (as in 0.9.0): Co-op and Shared need the same class; Separate takes any
disc (the host offers both, required by neither). The build string `rac1/1/<version>/<disc>/<mods>` names the exact disc
for the online list and the messages.

## Co-op and Shared across discs (A′, in progress: branch feat/cross-disc-canon)

The generated code is the same for NTSC-U and PAL 1.00 (the setup's generated sources differ in a comment line), so one
binary plays either disc; only the disc's data differs. A level loaded from a PAL disc lands at other addresses (its
files are other sizes): on Veldin the loader's chunks and the class data 0x3c00 lower, on Novalis 0x3c00 or 0x3c40, the
moby table with them. Two machines with different discs can run the same simulation only if nothing the game decides
depends on those addresses, and the state they exchange names places, not addresses.

**The portable hash** (`RAC1_SIM_CANON=1`, testing): every part of the session's hash with each pointer as a place: a moby
record's typed fields (+0x24, 0x28, 0x64, 0x68, 0x6c, 0x74, 0x78, 0x94, 0xb8) by their region; other words, 16-byte
aligned, the moby table and pvars by offset, the overlay band left out, the heap by the loader's chunk (or, below the
first chunk, by the class data the mobys name) and offset; the particles' words the drawing writes left out; the IOP's
streams without their disc sectors. `RAC1_SIM_CANON_LOG=<n>` prints each part's hash every n frames,
`RAC1_SIM_CANON_DUMP=<frame>:<path>` writes the words; `tools/net/canon_diff.py` compares two runs.

**What depended on the disc** (twin runs: the same build, the same inputs, each disc, single player):
- the crates' death counter read the region flag (0x15ee90 + 4 x slot): Codex's crate fix (session rule `crate-settle`);
- about nine updates staggered by the moby's address (`(m >> 8) & 7` against the frame counter: Kerwan's traffic, the
  moby sound update, Gaspar, Kalebo, Blarg, Rilgar, Novalis): with the cross-disc view on (`moby_phase_addr`), the moby's
  index in its table instead. Off, the address: single player's RAMHASH as 0.9.0.
With both, the twin runs keep the same random seed, hero and IOP on all 19 levels (3000 frames each, 6000 on 1 to 3).
What still differs is representation (words the rules can't tell from pointers): per-type layouts for the particles,
the sound slots and the pvars of the classes that differ.

**The transfer** (next): the start and a join copy raw pages today, which a machine with the other disc can't take. The
plan: the guest loads the host's level from its own disc (the pages nothing changes after the load: on Veldin 7350 of
8196 in 3000 frames, Kerwan 7525), then takes the live state by object, in NTSC-U form: each moby record by its index,
its pvars by its index, pointers as (kind, index, offset); the globals' ranges as they are (the overlay's addresses are
the same on both discs); the heap's live objects by (chunk, offset). The drawing's rings (0x320000-0x4f0000) are not sent.
Guests accept only known kinds and exact sizes; both ends check the portable hash after the transfer.
