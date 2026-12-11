// The edit mode (`--edit [port]`): the game as the engine's editor's view (the engine's docs/editor.md, "The in-game edit
// mode", step E1). The game opens a socket on 127.0.0.1 (rac::edit::Link; the port printed: "[edit] listening on
// 127.0.0.1:<port>"), starts held before its first game frame, and runs game frames only when the editor asks:
//   {"cmd":"hello"}                          the game, its level, its frame, the kinds of entity it lists
//   {"cmd":"pause"} / {"cmd":"play"}         held / running ({"until": <frame>} or {"until": "level"[, "id": <level_id or
//                                            number>]}: held again at that frame, or at the first frame after (that)
//                                            level's start)
//   {"cmd":"step","n":<n>}                   n game frames, one a host frame, then held
//   {"cmd":"entities"}                       (held only) what the level has placed, each with its kind, its id, its place
//   {"cmd":"quit"}                           the game ends
// Each answer is one line of JSON ({"ok":true,...} or {"ok":false,"error":...}); the game also sends events:
// {"event":"paused","frame":F} when a step or a play's until ends, {"event":"level_loaded",...} with the level's start.
// Without --edit nothing here runs: the game is what it was (the engine's parity and tours check it).
#ifndef RAC1_HOST_EDIT_MODE_H
#define RAC1_HOST_EDIT_MODE_H

#include <cstdint>

namespace rac1::edit_mode {

// orig: (host) `--edit [port]` among the arguments (a player's switch, as --setup: not a testing one): true, the port
// (0: a free one)
bool wanted(int argc, char** argv, int& port);
// orig: (host) the link opened; false (said) when it cannot be
bool start(int port);
// orig: (host) the edit mode is on
bool on();
// orig: (host) once a host frame, before its game frames: the frames run since the last call counted (events sent),
// the editor's requests answered; the game frames to run now when the game would run `wanted`, its frame `frame`
int host_frame(int wanted, uint64_t frame);
// orig: (host) a level started (its setup done: the game's "[orig] level N started"); the edit mode's level_loaded is
// sent once its mobys are placed (a level mod's: once its objects are, the plugins' level_start)
void level_started(int level);
// orig: (host) the editor asked the game to end
bool quit_asked();

}  // namespace rac1::edit_mode

#endif
