// The edit mode (`--edit [port]`): the game as the engine's editor's view (the engine's docs/editor.md, "The in-game edit
// mode", step E1). The game opens a socket on 127.0.0.1 (rac::edit::Link; the port printed: "[edit] listening on
// 127.0.0.1:<port>"), starts held before its first game frame, and runs game frames only when the editor asks:
//   {"cmd":"hello"}                          the game, its level, its frame, the kinds of entity it lists
//   {"cmd":"pause"} / {"cmd":"play"}         held / running ({"until": <frame>} or {"until": "level"[, "id": <level_id or
//                                            number>]}: held again at that frame, or at the first frame after (that)
//                                            level's start)
//   {"cmd":"step","n":<n>}                   n game frames, one a host frame, then held
//   {"cmd":"entities"}                       (held only) what the level has placed, each with its kind, its id, its place
//   {"cmd":"camera","pos":[x,y,z],"yaw":d,"pitch":d}  the edit view (E2); held, the picture is drawn from it (E3)
//   {"cmd":"pick","x":x,"y":y}               (held only) the entity under that point of the edit view
//   {"cmd":"select","ids":[...]}             (held only) the entities drawn selected: an outline and the move gizmo
//   {"cmd":"overlay"[,"on":b]}               the overlay drawn (or not) over the held picture; its segments last drawn
//   {"cmd":"preview","id":..,"pos":[..][,"yaw":r]}  (held only) a live edit: moved in the game's memory only (E4)
//   {"cmd":"revert"}                         (held only) every live edit undone
//   {"cmd":"reload"}                         the level loaded again (its build as it is now), held after its start
//   {"cmd":"shot","file":path}               the next picture drawn saved (a PPM): {"event":"shot",...} once written
//   {"cmd":"quit"}                           the game ends
// Each answer is one line of JSON ({"ok":true,...} or {"ok":false,"error":...}); the game also sends events:
// {"event":"paused","frame":F} when a step or a play's until ends, {"event":"level_loaded",...} with the level's start.
// Without --edit nothing here runs: the game is what it was (the engine's parity and tours check it).
#ifndef RAC1_HOST_EDIT_MODE_H
#define RAC1_HOST_EDIT_MODE_H

#include <cstdint>
#include <string>
#include <vector>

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

// One line of the overlay (E3) on the picture: its ends in the framebuffer's pixels (y down), its colour (IM_COL32's
// 0xAABBGGRR), its width in pixels
struct OverlayLine {
    float x0, y0, x1, y1;
    uint32_t rgba;
    float width;
};
// orig: (host) the overlay is to be drawn over this picture (the edit mode on, held, the overlay on): the debug menu's
// drawing then runs (its ImGui frame), and the frame's capture is not deferred past it
bool overlay_wanted();
// orig: (host) the overlay's lines for the picture drawn with `view_proj` (GL's, column-major), the 3D view filling
// `rect` (x, y from the top left, width, height) of a `w` x `h` framebuffer; kept for the editor's `overlay`
void overlay_build(const float view_proj[16], const float rect[4], float w, float h, std::vector<OverlayLine>& out);
// orig: (host) a reload the editor asked for (once): the level to change to, as RAC1_GOTO's (a level mod's level_id, else
// empty and the game's level number); the host makes the game's level change at its next game frame
bool reload_wanted(std::string& level_id, int& level);
// orig: (host) a screenshot the editor asked for (`shot`): its file, or nullptr; shot_done once written (its size)
const char* shot_wanted();
void shot_done(int w, int h);

}  // namespace rac1::edit_mode

#endif
