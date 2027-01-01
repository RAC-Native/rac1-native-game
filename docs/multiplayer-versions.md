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

Fixes: `drawn-marks` (the mark this machine's view leaves on a particle made in the drawing, multi-hero-n.md 28), `held-thing` (a glove lets go of a bomb that is not its own any more, multiplayer-modes.md 19), `region-ranges` (each player's own item class and Suck Cannon's cone on a PAL disc, multiplayer-modes.md 20), `crate-settle` (Codex), `hud-sound` (the low air's beep, multi-hero-n.md 14.27), `zones-local` (the visible zones left out of the extra players' parts: the drawing writes them, from this machine's camera), `mod-state` (a level mod's running state outside the game's memory goes to a machine that joins or is repaired, and is a part of the session's hash: `src/game/enhance/mod_state.h`; sent and hashed only once every member agreed, so a play with 0.9.0 to 0.9.2 never has it. On a level whose mod runs code
a member that did not offer it is removed (Co-op) or kept out of the room (Shared), and the rule, off since that member's join, comes on
again at a repair, which gives every machine the state. A member that joins while the state cannot
go over, a wave with enemies of its own or a ride with another level's hero code, plays on alone and asks again: in Co-op after the host's kMsgRetry, in Shared once the directory's
entries say that both can. In Shared the offers pass through the session's host: with a host before the rule nobody shares a room there. While playing together `session_frame`
runs at the end of each game step, not once a host frame: a machine that waits for the others has more host frames than they do).

`duel` is not a fix but goes the same way: `/duel` is refused while a machine in the play does not know duels, and a duel going on
ends at the tick such a machine joins. The players' state is version 15 only while there is a duel, else 14, 0.9.2's.

## Discs

The handshake's `x.disc:ntsc-u` / `x.disc:other` (as in 0.9.0): Co-op and Shared need the same class; Separate takes any
disc (the host offers both, required by neither). The build string `rac1/1/<version>/<disc>/<mods>` names the exact disc
for the online list and the messages.
