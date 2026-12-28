// The MRP's per-frame scene state for the mobys (ADR 0010 step 1).
//
// After the game's frame update (the ported moby pass has run: draw loop 0x2559c0, joints 0x24fd80)
// this module has, for every moby the ORIGINAL drew this frame and without running the GS / VU path:
// its class and detail, its world transform, the model-to-view matrix and projection block the VU1
// program is sent, the pose's joint matrices the skinning consumed, the lights and tint the
// skinning lit with, the fade, the special flags, and the list of the parts (VU1 program starts) of
// the moby's chain with every UNPACK they send. Nothing is decided here: every field is read from
// EE memory, from the places the ported code wrote it (each field's source is cited in the struct).
//
// With RAC1_MRP_SCENE_CHECK=1 the faithful path runs alongside and every VU1 moby program start is
// compared with the scene state (mrp_scene_check_*; report with mrp_scene_report()).
#ifndef RAC1_GAME_RENDER_MRP_SCENE_H
#define RAC1_GAME_RENDER_MRP_SCENE_H

#include <game/ovl/moby_draw.h>

#include <cstdint>
#if defined(__WIIU__)
#include <cstring>
#endif
#include <vector>

namespace rac1 {

struct VUState;

struct MrpVec4 {
    float x = 0, y = 0, z = 0, w = 0;
};
// Four rows as the VU consumes them (the joint matrices: row 3 the translation).
struct MrpMat4 {
    MrpVec4 r[4];
};

// One VIF UNPACK of a part's packets (what VU1 gets): `num` vectors of format `cmd` from the EE
// address `data` into VU1 memory at quadword `dest` (+ TOPS when `tops`).
struct MrpUnpack {
    uint8_t cmd = 0;  // 0x60 | vn << 2 | vl: 0x6c V4-32, 0x69 V3-16, 0x6e V4-8 ...
    bool tops = false, usn = false;
    uint16_t dest = 0, num = 0;
    uint32_t data = 0;  // EE address of the data
    uint8_t cl = 1, wl = 1;  // the VIF cycle setting in force
    bool is_matrix = false;  // the model-to-view matrix upload (VU1 0x129 / 0x28d, 4 vectors)
};

// One VU1 program start of the moby's chain (the chain's MSCAL) and what it is sent since the
// previous start.
struct MrpPart {
    uint16_t mscal = 0;        // the MSCAL address (0xa / 0xe: 0xe = may need clipping, bit 2 of the draw loop's s3)
    bool has_gs_state = false; // a DIRECT (GS state: the colour fade's ALPHA / FBA / TEST) in the part's packets
    uint32_t direct_data = 0, direct_qwc = 0;  // that DIRECT's GIF packet (EE address, quadwords)
    uint32_t moby_index = 0;   // into MrpFrame::mobys
    // the model-to-view matrix this part's program reads: the latest upload to the part's buffer (VU1 0x129 / 0x28d alternate
    // per part: parts 0 / 1 upload both, later parts reuse the one two parts back); `matrix_dest` its VU1 vector
    MrpMat4 model_to_view;
    uint16_t matrix_dest = 0;
    uint32_t unpack_first = 0, unpack_count = 0;  // into MrpFrame::unpacks
    // a shadow frame's DIRECT read at its capture (its chain is gone afterwards): TEST_1 / ALPHA_1 when set
    bool gs_resolved = false, has_test = false, has_alpha = false;
    uint64_t test = 0, alpha = 0;
};

struct MrpMoby {
    // identity (the moby 0x100 bytes at `moby`; the draw loop's s8)
    uint32_t moby = 0;
    uint32_t class_ptr = 0;  // moby +0x24
    int16_t class_id = 0;    // moby +0xa6
    uint16_t flags = 0;      // moby +0x34 (draw loop t6): 0x1 / 0x80 not drawn; 0x10 extra packets; 0x40 ...; 0x200 alpha-tested; 0xc00 drop shadow
    uint8_t state = 0;       // moby +0x20 (< 0: not drawn)
    // detail selection of the draw loop (0x255fd0): 0 near mesh, 1 far mesh (depth past moby +0x72 << 10)
    bool far_lod = false;
    uint32_t first_packet = 0, packet_count = 0;  // the class's packets (class +0: 0x10 bytes each) drawn: record +0 (count)
    bool deferred = false;    // drawn in the deferred pass (drop shadow seen, 0x256810)
    uint16_t mscal = 0;       // the VU1 program's start the loop chose where the draw began (g_moby_draw_mscal: 0xa the clipping program, 0xe the other)
    uint16_t lod_key = 0;     // what the loop decided there from the moby's distances (g_moby_draw_lod: the fade, the low detail model)
    bool shadow_mesh = false; // the record's +0x14 != 0 (moby +0x73): the flattened shadow mesh (0x256b50)
    bool animated = false;    // record +0x10 low byte != 0 (class +8 / +9)
    // drawn from another view than the frame's (MrpFrame::cam_pos / view_rows: the first moby's): the boot's title main menu
    // draws the scene's mobys from the title's camera, then its boxes from the menu's (0x276128, title_menu_draw 0x2196b8)
    bool other_view = false;
    uint8_t menu_hero = 0;  // (enhancement: a menu panel's Ratchet, class 0 in a view of its own: whose hero he is, 1..4; skins.h)
    // world transform (moby +0x10 position, +0xc0 / +0xd0 / +0xe0 the rotation rows, +0x2c scale)
    float pos[3] = {};
    float scale = 0;
#if defined(__WIIU__)
    // ((2026-12-27) RAC1_WIIU_MOBY_LEAN, mrp_scene.cpp) the fields below - only the checks, a singular view and a second run of the moby pass read
    // them - and those from `check_first` on are left as they are in memory for a moby the draw loop gives with its parts: 576 bytes a moby were 18
    // lines of the cache written by the game's thread, each putting out one of the game's; the drawing asks for 6
    union { MrpVec4 rot[3]; };
    union { MrpMat4 model_to_view; };
    union { MrpVec4 light_dir[3]; };
    union { MrpVec4 light_col[3]; };
    float light_w[2];
#else
    MrpVec4 rot[3];
    // what VU1 is sent: the model-to-view matrix (the chain's UNPACK at VU1 0x129 / 0x28d)
    MrpMat4 model_to_view;
    // lighting, as the skinning's record carries it (draw loop 0x2562f8 / 0x255f?? ; record offsets):
    // directions in model space (record +0x40 / +0x50 / +0x60 column 0, column 1 +0x44.., column 2 the
    // summed point light +0x48..), colours (+0x70 / +0x80 / +0x90), the colour rows' w lanes (+0xa0 / +0xa4)
    MrpVec4 light_dir[3];
    MrpVec4 light_col[3];
    float light_w[2] = {};
#endif
    // the colour tint: record +0xb0 (four floats 65536 + byte: moby +0x3c's bytes, the alpha scaled by the fade) as bytes
    uint8_t tint[4] = {};  // r, g, b, alpha (0x80 = opaque)
    uint8_t alpha_base = 0;  // moby +0x23: the alpha before the depth fade (record tint alpha = fade * this >> 7, draw loop 0x255e48)
    // sources in the moby: the light sets (moby +0x38 / +0x39 indices into the level's 0x17fec0 block, +0x3a blend / 4096 << 4)
    uint8_t light_set_a = 0, light_set_b = 0, light_blend = 0;
    // joints: the pose the skinning consumed (0x40 bytes each at the scratchpad's 0), n >= 1
    uint32_t joint_first = 0, joint_count = 0;  // into MrpFrame::joints
#if defined(__WIIU__)
    // ((2026-12-27) RAC1_WIIU_POSE_HERE, mrp_moby_backend.inc pose_make) its mesh's matrices as the GPU reads them, made where its pose was. Its
    // joints are not in MrpFrame::joints then (`joint_first` kNoJoints): mrp_moby_joints_back puts them there for who asks for them
    static constexpr uint32_t kNoJoints = 0xffffff00u;
    const float* mats = nullptr;
    const void* mats_of = nullptr;  // the class's asset the mesh is of, its LOD
    uint64_t mats_gen = 0;          // ... and its place in the level's list, as that was then
    int32_t mats_mesh = -1;
    int32_t mats_lod = -1;
    uint8_t sub_now[3] = {};        // moby +0x90 .. +0x92 where the draw loop drew it (the sub-mesh colour, which 0x255870 reads in the same pass)
#endif
    // the chain
    uint32_t chain_begin = 0, chain_end = 0;  // the moby's parts in the packet buffer
    uint32_t ring = 0;                        // the record's place in the ring (0x15f5f8 on): the skinning's input
    uint32_t record_first = 0;                // into MrpFrame::records (bytes, 0x10 * record_qwords)
    uint32_t record_qwords = 0;
    uint32_t part_first = 0, part_count = 0;  // into MrpFrame::parts
#if defined(__WIIU__)
    // ((2026-12-26) RAC1_WIIU_PARTS_ONE) the list holds the first of its parts alone: the others of the mesh differ in nothing the draw reads
    // (one matrix, one program; the GS state is the moby's), and 120 bytes each - ~3,500 a frame where Kerwan's crowd is - were written by the
    // game's thread and read back by the main one, out of every cache. `part_count` still says how many they are
    bool one_part = false;
    uint32_t part_at(uint32_t k) const { return part_first + (one_part ? 0u : k); }
    uint32_t parts_kept() const { return one_part && part_count != 0 ? 1u : part_count; }
#endif
#if defined(__WIIU__)
    // the parts given by the draw loop (the MRP-only moby pass, moby_pass.h g_moby_pass_mrp), not decoded from the chain (which
    // has none): no unpacks, their GS state read at once (MrpPart::gs_resolved)
    bool direct = false;
    bool rt = false;  // drawn into a render target (its projection block in `rt_proj`, below: the menus' item models)
    MrpMoby() {}      // (what follows, and the unions above: as they are)
    // the fields left as they are, zero: for a moby that is given them
    void whole() {
        std::memset(static_cast<void*>(&rot[0]), 0, reinterpret_cast<uint8_t*>(&tint[0]) - reinterpret_cast<uint8_t*>(&rot[0]));
        std::memset(static_cast<void*>(&check_first), 0, reinterpret_cast<uint8_t*>(this + 1) - reinterpret_cast<uint8_t*>(&check_first));
    }
    // (testing, RAC1_MOBY_PASS_MRP=verify: the parts the draw loop gave, in MrpFrame::check_parts, against the decoded ones)
    uint32_t check_first, check_count;
    union { MrpMat4 check_model_to_view; };
    MobyDrawParts noted;                      // what the draw loop wrote of the moby's parts (moby_draw.h), for one without them given
    union { MrpVec4 rt_proj[6]; };
    int32_t rt_w, rt_h;
#else
    MobyDrawParts noted{};                    // what the draw loop wrote of the moby's parts (moby_draw.h): the parts are made from it
    // drawn into a render target: the game's view was a texture's when the draw loop ran (render_target_view 0x1f7fa0 set
    // the screen globals 0x13e500 / 0x13e504 to the texture's size, not the display's 0x1518d0 / 0x1518d2): the menus' item models
    // (0x24ff08 called by the widgets' draws between 0x1fc928 and 0x1fca18). Then the projection block the loop sent at this call
    // (0x16ca40 x 6, copied into the chain's head by 0x2559c0) and the target's size; MrpFrame::proj stays the screen's.
    bool rt = false;
    MrpVec4 rt_proj[6];
    int32_t rt_w = 0, rt_h = 0;
#endif
};

#if defined(__WIIU__)
// ((2026-12-27) RAC1_WIIU_POSE_HERE) all the drawing asks of a moby drawn by its mesh's steps, made where the draw loop wrote it
// (mrp_moby_draw_make), in the loop's order: these 64 bytes, against the ~18 lines of the cache - its MrpMoby, its part, its record, its moby -
// the main thread read back from memory, 375 times a frame in Kerwan's crowd
struct MrpMobyShort {
    const void* cg = nullptr;                           // its class (mrp_moby_renderer.cpp's); null: not such a moby
    const void *block = nullptr, *block_sub = nullptr;  // its contexts as the GPU reads them (mrpm::CtxBlock)
    const float* mats = nullptr;                        // its matrices (MrpMoby::mats); null: from its joints
    uint64_t test = 0, alpha = 0;                       // its GS state, where `state` has it
    uint32_t moby = 0;
    uint32_t joint_first = 0;
    float a[2] = {};          // mrpm::CtxMoby::alpha
    uint16_t joint_count = 0;
    uint16_t past = 0;        // its parts past the mesh's packets (the shadow mesh's)
    int16_t class_id = 0;
    uint8_t lod = 0;
    uint8_t state = 0;        // 1 `test`, 2 `alpha`, 4 deferred, 8 / 16 `a`'s of the sub-mesh colour (mrpm::CtxMoby::added)
    uint32_t part = 0;        // its part (MrpFrame::parts), whose rows its contexts' clip matrix is made from
};
// ((2026-12-27) the MRP-only moby pass) the frame's mobys one after another in the chain as one range [first, last], noted as the draw loop
// writes them: what the main thread's moby_skips_note otherwise reads out of every MrpMoby, a cache miss each, the game standing still
struct MrpChainRun {
    uint32_t first = 0, last = 0;
    uint32_t programs = 0;  // the VU1 programs started in it
    uint32_t rt = 0;        // a moby drawn into a render target: a range of its own
};
#endif
struct MrpFrame {
    // camera / projection: the VU1 constant block 0x16ca40..0x16ca9f (6 vectors), as the draw loop sends it
    MrpVec4 proj[6];
    // the draw loop's view: camera position 0x166dc0 (x 1024 in the loop), the world-to-view rows 0x166cc0 / d0 / e0 and 0x166cf0
    MrpVec4 cam_pos;
    MrpVec4 view_rows[3];
    MrpVec4 view_trans;
    std::vector<MrpMoby> mobys;  // in the order of the chain (= of the VU1 starts)
#if defined(__WIIU__)
    std::vector<MrpMobyShort> shorts;  // one a moby, or none at all
    bool short_cam = false;            // `short_clip` made (at the first of them): the draw loop's view space -> clip
    float short_clip[16] = {};
    bool short_used = false;           // ... drawn from them already: the GPU may be reading their contexts
    bool view_ok = false;              // the view's rows have an inverse
    uint32_t short_drops = 0;          // the classes dropped so far then
    std::vector<MrpChainRun> chain_runs;
    uint32_t chain_run_mobys = 0;      // the mobys `chain_runs` counts: it stands for the list when these are all of it
#endif
    std::vector<MrpPart> parts;
    std::vector<MrpUnpack> unpacks;
    std::vector<MrpMat4> joints;
    std::vector<uint8_t> records;
#if defined(__WIIU__)
    std::vector<MrpPart> check_parts;  // (testing: RAC1_MOBY_PASS_MRP=verify, MrpMoby::check_first)
#endif
};

// orig: (host) hooks the observers of the moby pass (moby_draw.h / moby_skin.h)
void mrp_scene_install();
// orig: (host) before the game's frame update: clears the scene
void mrp_scene_begin_frame();
// orig: (host) after the game's frame update: decodes the chains of the mobys drawn
void mrp_scene_end_frame();
// orig: (host) the frame's scene (valid until the next begin_frame)
const MrpFrame& mrp_scene();
// orig: (host) the scene the MRP draws: the moby pass's shadow run's (mrp_lod.h: the LOD slider / the widened view)
// when this update made one, else mrp_scene(). (mrp_scene() stays the real pass's: the chain's skips follow its chain.)
const MrpFrame& mrp_scene_draw();
// orig: (host) around the moby pass's shadow run (inside its memory journal): begin keeps the frame observed so
// far aside and starts an empty one; end decodes the shadow's chains while their memory is there (the parts' DIRECT state
// read at once), keeps it as the draw scene and puts the kept frame back
// `left_out` (RAC1_PERF_MOBY_EXTRAS, mrp_lod.h): the shadow run did not draw those mobys - the real pass drew them the same -, in
// the address order; at the frame's end the draw scene is the shadow's with the real pass's own of them in their places
// (mrp_scene_end_frame)
void mrp_scene_shadow_begin();
void mrp_scene_shadow_end(const std::vector<uint32_t>* left_out = nullptr);
// orig: (host) the mobys the frame's scene has so far (the real pass's are those it adds)
size_t mrp_scene_moby_count();
// orig: (host) of the frame's mobys [first, first + count) - the real pass's -, those a shadow run (a widened view's, other
// draw distances') draws just the same when its loop chooses the same program for them (`mscal`; nothing else of a moby's
// draw depends on the frustum) and decides the same from their distances (`lod`: the fade, the low detail model; nothing
// else depends on them): drawn once, in the frame's view, on the screen, posed. Sorted by the moby; `chain` / `ring`: the
// bytes of the packet buffer and of the skinning ring the pass used for it; `records`: of the loop's sub-mesh records, at
// most (one for a moby with +0x34 & 0x10)
struct MrpSame {
    uint32_t moby = 0;
    uint16_t mscal = 0;
    uint16_t lod = 0;
    bool deferred = false;
    uint32_t chain = 0, ring = 0, records = 0;
};
void mrp_scene_real_same(size_t first, size_t count, std::vector<MrpSame>& out);
// orig: (host) (=2) the shadow scene just ended is the whole run's: kept aside, the merged scene of the run that follows compared
// with it at the frame's end
void mrp_scene_shadow_keep_whole();
// orig: (host) the account of the extras' shadow runs (the report)
void mrp_scene_extras_report();
// orig: (host) the moby whose pose the skinning record `rec` is about to get (the draw loop reported it, its pose not seen yet:
// the one the pose observer will take, whose skinning the MRP skip then skips): its moby and model (far). false: none
bool mrp_scene_pose_slot(uint32_t rec, uint32_t& moby, bool& far);
// orig: (host) the totals of the check that every moby the real pass drew is in the scene the MRP draws (RAC1_MRP_LOD_DROPS=1 logs each)
void mrp_scene_lod_drop_report();

// Differential check against the faithful VU1 path (RAC1_MRP_SCENE_CHECK=1).
bool mrp_scene_check_enabled();
// orig: (host) the faithful chain is about to run (`runs`; `previous_frames_chain`: it is the chain of the frame before, kicked by the
// level exit's loops, not the scene's): the start counter to 0
void mrp_scene_check_begin_chain(bool runs, bool previous_frames_chain);
// orig: (host) a VU1 moby program starts (the moby program's hash matched) at `start`: compares the VU1 memory with the scene
void mrp_scene_check_start(const VUState& st, uint32_t start);
// orig: (host) the faithful chain ran: the starts counted against the scene's parts
void mrp_scene_check_end_chain();
// orig: (host) prints the totals and every mismatch class
void mrp_scene_report();

}  // namespace rac1

#endif
