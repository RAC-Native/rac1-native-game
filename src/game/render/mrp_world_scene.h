// The MRP world's scene (ADR 0010 step 2): what the frame's world passes (tfrag 0x294240, tie 0x295c80, shrub
// 0x286e60) asked VU1 to draw, decoded from the VU1 chain they built - so the visibility, the LODs, the instances' rows, lit
// colours, fades and fog are exactly the passes' decisions - without running the world's draw programs. Host code.
//
// The walker runs the frame's chain (its tags as the DMA would, runtime/gs's vif1_chain) on a private VU1 (runtime/vu: the
// same VIF unpacking): inside the world passes' chain ranges every VIF code is processed and the programs' set-up / constant
// starts run on the ported programs; at a draw start (shrub 0x063, tie 0x000, the tfrag LOD starts) the packet in
// VU1 memory is found in the assets (mrp_world_check.h), the CPU reference (src/formats/world_mrp.h, proved against the
// original) evaluates it with the instance data / constants the memory holds, and the draw's own state left for the next
// starts
// (shrub: the instance block toggle at qword 1; tie: the block queue vf22, the alpha-test state at 0x3cb) is applied as the
// program does. The GS registers the chain's DIRECT A+D packets set are kept in chain order.
#ifndef RAC1_GAME_RENDER_MRP_WORLD_SCENE_H
#define RAC1_GAME_RENDER_MRP_WORLD_SCENE_H

#include <formats/world_mrp.h>
#include <game/ovl/world_chained.h>
#include <profiler/perf_switch.h>
#include <game/render/mrp_world_check.h>
#include <game/render/mrp_world_static.h>
#include <game/render/mrp_tfrag_gpu.h>

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace rac1::mrpw {

#if defined(__WIIU__)
// What the CPU reference keeps of a packet (the GPU path's packets have none): the kicked packet and the program's screen formula
// as linear in hp (for a vertex behind the camera): X w = hp.x k scale.x + offset.x hp.w, k = 1 or (scr_k) the vertex's STQ q x hp.w
// (tfrag: C0.x; shrub B: h; tie B: q)
struct PacketCpu {
    Kicked k;
    float scr_scale[3] = {1, 1, 1}, scr_off[3] = {0, 0, 0};
    uint8_t scr_k = 0;
};
// ((2026-11-02) a ScenePacket's PacketCpu held apart, made at its first write - a value as a member was: copied whole -: the GPU path's
// packets, thousands a frame, 148 -> ~70 bytes on the Wii U, ~1.2 MB less made and read a frame in a wide view)
class PacketCpuBox {
public:
    PacketCpuBox() = default;
    PacketCpuBox(const PacketCpuBox& o) : p_(o.p_ ? std::make_unique<PacketCpu>(*o.p_) : nullptr) {}
    PacketCpuBox(PacketCpuBox&&) noexcept = default;
    PacketCpuBox& operator=(const PacketCpuBox& o) {
        if (this != &o) p_ = o.p_ ? std::make_unique<PacketCpu>(*o.p_) : nullptr;
        return *this;
    }
    PacketCpuBox& operator=(PacketCpuBox&&) noexcept = default;
    PacketCpu& get() {
        if (!p_) p_ = std::make_unique<PacketCpu>();
        return *p_;
    }
    const PacketCpu& view() const { return p_ ? *p_ : empty(); }
    bool has() const { return p_ != nullptr; }
private:
    static const PacketCpu& empty() {
        static const PacketCpu e;
        return e;
    }
    std::unique_ptr<PacketCpu> p_;
};

// A GIF packet a world program kicks, as the CPU reference makes it (Kicked::hp: the positions before the projection; cpu.view()).
struct ScenePacket {
    PacketCpuBox cpu;
#else
// A GIF packet a world program kicks, as the CPU reference makes it (Kicked::hp: the positions before the projection).
struct ScenePacket {
    Kicked k;
#endif
    Program prog = Program::None;
    uint16_t start = 0;
    uint32_t seq = 0;    // the draw start it belongs to (in the frame's order)
    int32_t view = -1;   // SceneFrame::views: the matrix from hp to the world (homogeneous)
    int32_t table = 0;   // the texture table its CLAMP's texture index names: 0 tfrag, 1 tie, 2 shrub
    bool state = false;  // a tie A alpha-test state packet (A+D only)
#if defined(__WIIU__)
#else
    // the program's screen formula as linear in hp (for a vertex behind the camera): X w = hp.x k scale.x + offset.x hp.w, k = 1
    // or (scr_k) the vertex's STQ q x hp.w (tfrag: C0.x; shrub B: h; tie B: q)
    float scr_scale[3] = {1, 1, 1}, scr_off[3] = {0, 0, 0};
    uint8_t scr_k = 0;
#endif
    // the GPU path (tie A; shrub A but the packets whose colours read the output buffers): `k` left empty (unless the check asked
    // for the kicks), the asset packet, the instance (SceneFrame::insts), its texture prims' A+D qwords as VU1 memory holds them
    // (SceneFrame::tex: 5 per tie slot, 4 per shrub prim)
    const TiePacket* tie = nullptr;
    const ShrubPacket* shrub = nullptr;
    uint32_t inst = 0, tex = 0, ntex = 0;
    // the sky: a GIF stream of the sky pass's chain (a DIRECT, or a kick of the particle program its sprites start), as
    // the GS register writes it makes (SceneFrame::sky [sky_first, + sky_count)); `table` 3
    bool sky = false;
    uint32_t sky_first = 0, sky_count = 0;
    // a GIF stream's vertices in a world pass's range (the shrub far variants' EE-built quads):
    // its register writes SceneFrame::sky [sky_first, + sky_count) as the sky's, its GS screen points taken back to the world
    // through `view`; `table` the pass's texture table
    bool gif = false;
    // the GPU path's tfrag draw (SceneFrame::tfrag.draws; -1: none): `k` left empty (unless the verification asked for
    // the reference's kicks: then all of the draw's kicks, one after the other)
    int32_t tfrag = -1;
    bool shadow = false;  // a caster outside the view: drawn into the modern lighting's shadow maps only
    uint16_t shadow_views = 0;  // its shadow views (bits 0..2 the cascades, 3 + i point light slot i)
};
// One GS register write of the sky's GIF streams, in stream order: `reg` the GS register, `v` its 64-bit value (the
// PACKED formats converted to the register's: RGBAQ, ST, XYZ(F)2 / 3), `mode` 0 a plain write (A+D, REGLIST; RGBAQ's Q in v's high
// word), 1 PACKED RGBA (Q unchanged), 2 PACKED STQ (Q in `q`), 3 a PACKED XYZ(F) with its ADC bit set
struct SkyWrite {
    uint64_t v = 0;
    uint32_t q = 0;
    uint8_t reg = 0, mode = 0;
};
// A GPU path instance: its rows (R0, R1, R2, T), the tie's morph block (+4), its lit colours (SceneFrame::colours: tie 64 as VU1
// memory holds them, 2^23 + byte floats; shrub 24 integers), the GS's F byte its packets carry, the shrub's alpha.
struct SceneInst {
    float rows[4][4] = {};
    float morph[4] = {};
    uint32_t colour_first = 0, fog = 0, alpha = 0x80;
    bool host_opaque = false;  // emit_host_meshes checked every colour of this placement
    bool resident = false;  // colour_first is the instance's slot in the resident colours (mrp_world_static.h), not in SceneFrame::colours
};
// A GS register the chain's DIRECT A+D packets set, before packet `before`.
struct SceneReg {
    uint32_t before = 0;
    uint8_t reg = 0;
    uint64_t value = 0;
};
struct SceneFrame {
    std::vector<ScenePacket> packets;
    std::vector<SceneReg> regs;
    std::vector<std::array<double, 16>> views;  // column-major
    std::vector<SceneInst> insts;
    std::vector<std::array<uint32_t, 4>> colours, tex;
    // the sky: its streams' register writes; the sky asset's texture entries holding a TEX0 this frame (the per-frame
    // cache 0x28b680 clears and 0x28c3c0 / 0x28c07c fill: TEX0, the entry's EE address), the asset's address
    std::vector<SkyWrite> sky;
    std::vector<std::pair<uint64_t, uint32_t>> sky_tex;
    uint32_t sky_asset = 0, sky_packets = 0, sky_kicks = 0;
    uint32_t gif_packets = 0;  // the world ranges' GIF vertex packets (their writes in `sky` too)
    // (host) the static level's texture table at `tex` [static_tex_base, + static_tex_n) (scene_build: put at 0 once and kept over the
    // frames while the level - StaticLevel::gen - is the same; -1 when not there): the host's ties, shrubs and casters index it there
    // instead of a copy each (RAC1_PERF_TEXTABLE=0: copied each time, as before)
    int32_t static_tex_base = -1;
    uint32_t static_tex_gen = 0, static_tex_n = 0;
    std::array<double, 16> sky_a{};  // the frame's projection A (0x166d00, its qwords the columns): the sky's screen points to directions
    bool has_sky = false;
    double ms_sky = 0;  // (RAC1_FRAME_PROF) the walker's time in the sky's range
    uint64_t draws[6] = {}, unknown[6] = {}, setups = 0, unknown_program = 0;
    uint64_t setup_starts[6 * 0x20] = {};      // (testing) per program and start (micro address & 0x1f), over the run
    double ms_setup[6] = {}, ms_draw[6] = {};  // (RAC1_FRAME_PROF) the frame's time in the set-up starts / the draws, per program
    uint32_t draw_starts = 0;
    // the GPU path's instances whose colours are the resident table's / copied (their source not found), and with
    // RAC1_MRPW_STATIC_VERIFY=1 the resident colours compared with VU1 memory's: instances checked, instances that differed
    uint32_t resident = 0, copied = 0, verified = 0, verify_bad = 0;
    // (stage 2) draws made by the host (ties, shrubs); with RAC1_MRPW_STATIC_CHECK the comparison: the walker's instance
    // draws (tie, shrub), those the host made too, those it missed, extra host draws, and the values that differed
    uint32_t stat_draws[2] = {}, chk_walker[2] = {}, chk_found[2] = {}, chk_missing[2] = {}, chk_extra[2] = {};
    uint32_t stat_variants = 0;                                  // (the host-made shrub far variants' quads drawn)
    uint32_t chk_gif_frames = 0, chk_gif_bad = 0, chk_gif_quads = 0;  // (the check: frames whose far variants' stream differs)
    uint32_t chk_morph_bad = 0, chk_fog_bad = 0, chk_alpha_bad = 0, chk_rows_bad = 0;
    double chk_rows_maxrel = 0;
    std::vector<std::string> chk_notes;
    // the GPU path's tfrag draws; RAC1_MRPW_TFRAG_SELFCHECK=1: each draw's vertices by the plan's CPU form against the
    // reference's on VU1 memory (vertices compared, differing); the draws made by the host (LOD > 0 / widened)
    TfragFrame tfrag;
    uint64_t tfrag_checked = 0, tfrag_bad = 0;
    uint32_t tfrag_host = 0, tfrag_cpu = 0;
    // (RAC1_MRPW_TFRAG_CHECK=1) the walker's (entry, code) sequence against the host's decisions: draws, missing / extra / code differing
    uint32_t tchk_walker = 0, tchk_found = 0, tchk_missing = 0, tchk_extra = 0, tchk_code = 0;
    bool ok = false;
};

// orig: (host) the world passes' chain ranges of the frame being updated: cleared before each game frame's update,
// noted by the passes (overlay_entry.cpp world_pass; `pass` 0 tfrag, 1 tie, 2 shrub, 3 the sky; [first, end): the
// tags it added)
void scene_begin_update();
void scene_note_pass(int pass, uint32_t first, uint32_t end);
struct PassRange {
    int pass = 0;
    uint32_t first = 0, end = 0;
};
const std::vector<PassRange>& scene_passes();
// orig: (host) (mrp_lod.h): the chain a pass's shadow run made (its EE addresses [base, base + bytes), copied out
// before the memory was put back), walked by scene_build in place of the pass's own range [first, end)
// (the sky's: `sky_tex` the texture entries' TEX0 its drawers cached, sky_texture_entries, taken before the memory was put back)
// (`sky_a`: the projection A the sky's shadow ran with, used for its directions)
void scene_note_shadow(int pass, uint32_t first, uint32_t end, uint32_t base, std::vector<uint8_t>&& bytes,
                       std::vector<std::pair<uint64_t, uint32_t>>&& sky_tex = {}, const std::array<float, 16>* sky_a = nullptr);
// orig: (host) the sky asset's texture entries holding a TEX0 now (the per-frame cache 0x28b680 clears and 0x28c3c0 / 0x28c07c
// fill): (TEX0, the entry's EE address)
void sky_texture_entries(std::vector<std::pair<uint64_t, uint32_t>>& out);
void sky_texture_entries_at(std::vector<std::pair<uint64_t, uint32_t>>& out, uint32_t asset_ptr);

// ---- the direct world (RAC1_PERF_DIRECT_WORLD) ------------------------------------------------------------------------------------
//
// When the host makes every tie, shrub and tfrag draw (mrp_world_static.h, mrp_tfrag_gpu.h; at every view, the game's 4:3 Original too),
// the walker's work on the world passes' ranges is only what the host's draws take from them: the pass constants the chain leaves in
// VU1 memory (the tfrag view 5..8 and constants 0x290..0x29d, the tie A alpha-test state 0x3cb..0x3cd, the shrub A fog vf29 / vf30
// after the constants start) and the GS registers its DIRECT packets set (the textures' TEX0 0x1c2f00, the shrubs' TEST / CLAMP, the
// far variants' stream ...). The direct world takes them where the chain's packets put them, in place in EE memory at the capture
// (a scan of the ranges' VIF codes: their data skipped, no copy; the UNPACKs only into those constants' qwords, the constants
// starts only, run on a private VU1), and the walk stops where the world's ranges begin (it walks the frame's set-up and the sky).
// The scene's packets, registers, views, instances and textures are the walker's (RAC1_PERF_DIRECT_WORLD=2 builds both and compares
// them field by field).
//
// One step of the world ranges' scan, in chain order (the walk's order: a GS register write, a GIF stream's vertices, the host's
// draws of a pass where the walk leaves its range, with the VU1 state the pass's chain left)
struct DirectEvent {
    uint8_t kind = 0;   // 0 a register, 1 GIF vertices (writes [first, + count) of DirectWorld::writes, `table`), 2 the host's tfrag
                        // draws, 3 the host's ties, 4 the host's shrubs (+ far variants); the chained world's scan: 5 a draw start
                        // made from the pass's next note (`table` the pass, `reg` the program, `first` the start, `count` the
                        // double buffer's base), 6 the pass's other programs' part, walked from its copy (`first` its first tag,
                        // `state` DirectWorld::sections), 7 a pass's range begins (`first` its run), 8 it ends (`state`)
    uint8_t reg = 0, table = 0;
    uint64_t value = 0;
    uint32_t first = 0, count = 0;
    uint32_t state = 0;        // (2 .. 4) DirectWorld::states
    uint32_t draw_starts = 0;  // (2 .. 4) the walk's draw starts so far (the packets' `seq`)
};
// The VU1 state a pass's chain left where the host's draws are made (only what emit_* read)
struct DirectState {
    std::array<std::array<uint32_t, 4>, 4> view{};    // tfrag: VU1 5..8
    std::array<std::array<uint32_t, 4>, 14> consts{}; // tfrag: VU1 0x290..0x29d
    std::array<std::array<uint32_t, 4>, 4> tie{};     // tie: VU1 0x3cb..0x3ce
    std::array<float, 4> shrub_fog{};                 // shrub: vf30 z / w, vf29 x / y
    // (the chained world's tfrag draws read the view at the double buffer's base: its other half's, VU1 `ofst` + 5..8)
    uint32_t ofst = 0;
    std::array<std::array<uint32_t, 4>, 4> view_b{};
};
struct SectionVu;  // (the scan's private VU1 where a part the build walks begins: mrp_world_scene.cpp)
struct DirectWorld {
    bool ok = false;
    uint32_t start = 0;  // the first tag of the world's ranges: the walk of the captured chain stops there
    std::vector<DirectEvent> events;
    std::vector<SkyWrite> writes;
    std::vector<DirectState> states;
    uint32_t draw_starts = 0;  // (the walk's draw starts in the world's ranges: SceneFrame::draw_starts)
    // the chained world's scan (RAC1_PERF_WORLD_SCAN): the events are the chain's own draw starts, made from the passes' notes; the
    // parts the build walks (events of kind 6): the scan's VU1 and call stack where each begins
    bool chained = false;
    std::vector<std::shared_ptr<SectionVu>> sections;
    std::vector<std::vector<uint32_t>> section_stack;
    uint64_t tags = 0, codes = 0, unpacks = 0, starts = 0;  // (the scan's work: statistics)
    double ms = 0;
};
// orig: (host) RAC1_PERF_DIRECT_WORLD: 0 the world's chain walked as before; 1 (the default) the direct world when the host makes every
// world draw (the LOD slider off Original or a widened view; else the walk, as before); 2 both, the walker's scene drawn, the
// direct one compared with it field by field; 3 the direct world at every view - the host makes the world's decisions at the
// game's own 4:3 Original too (not the same picture there: the host's draws are the widened view's kind, not the decode of the
// game's chain); 4 the comparison of 3 (at 4:3 Original the walk decodes the game's chain: it differs)
int direct_world_mode();
bool direct_world_on();       // (1, 3)
bool direct_world_compare();  // (2, 4)
bool direct_world_force();    // (3, 4: the host's decisions at every view)
// orig: (host) (mrp_lod.cpp, the tfrag pass's turn, the game's thread) the host's decisions this frame are made only for the direct
// world (the game's 4:3 Original: nothing scaled or widened): the =2 comparison's walk decodes the chain's draws then, as without it
void direct_world_note_forced(bool forced);
bool direct_world_forced();
// The chained world (RAC1_PERF_WORLD_CHAINED): where the host does not make a world pass (the game's own 4:3 Original), the
// walk still read that pass's whole chain on its private VU1 - every packet's unpacks and set-up starts, every instance's matrix
// and colours, every tfrag's data - to decode draws the pass itself had decided and written. The hand-written passes note what
// they chain (src/game/ovl/world_chained.h): the tie and shrub passes their first program's draws (tie A, shrub A), the tfrag
// pass its entries. The capture copies those notes, with each tie / shrub instance's bytes of the frame packet, and the walk
// then makes the scene packets from them at each draw start of the chain, in the chain's order, without unpacking or running
// that part (its codes are still read: the VIF state, the double buffer and the register writes stay the walk's):
//  - a tie A / shrub A draw: the class's packet template and texture qwords from the level's tables (StaticLevel), the
//    instance's rows, morph, state and fog as the pass wrote them, its colours' resident slot;
//  - a tfrag draw (tfrag A's and the clipped entries' tfrag B's): the entry is the note's - the walk found it by a hash of the
//    image its unpacks left -, the LOD and program the chain's own start, the view and constants the pass's own unpacks left
//    (which are kept).
// The tie and shrub passes' other programs (the clipping ones, the shrubs' far variants) are walked as before. A pass without
// notes that stand (not run by hand, a class, packet or entry the level's tables do not have) is walked whole; a walk whose
// draw starts are not the notes' is made again without them.
// Seven shrub packets of the game have vertices whose colour is whatever VU1 memory holds past their instance's block
// (kTwiceBase): the shrub blocks of earlier draws, the tie pass's two colour tables, what the tfrags' and the tie packets'
// unpacks left. In a level that has one, the shrub pass is walked whole, the tfrags' and the tie packets' unpacks and set-up
// starts are walked (only the decoding of their draws and the tie instances' unpacks are left out), and after the tie A part the
// walk writes the two colour tables as the part's last two draws left them.
// 0: the walk as before; 1: the chained world; 2: both, the walker's scene drawn and the chained one compared with it field by
// field (scene_compare; the packets by their content: the walk names an asset's packet by the first of its copies).
int chained_world_mode();
struct ChainedWorld {
    bool want = false;                 // asked for this capture
    bool scan = false;                 // the capture may scan the world's ranges (RAC1_PERF_WORLD_SCAN: the build takes no kicks)
    WorldChained notes;                // the frame's runs and their draws (world_chained.h)
    std::vector<uint8_t> tie_bytes;    // a tie draw's 0x60 bytes of the frame packet, in the draws' order
    std::vector<uint8_t> shrub_bytes;  // a shrub instance's 0x50 bytes, the groups' instances in a row
    std::vector<uint8_t> shrub_alpha;  // and its alpha as the program reads it (the first colour's w: the colours' byte 3, or its fade)
    std::vector<uint32_t> shrub_first; // a group's first instance in the two above
    // per run (a tie run's): the 64 colours (4 bytes each) of its last draw, then of the one before - the two tables the pass's
    // tie A part leaves in VU1 memory (0x346 / 0x386), which the walk puts there in a level whose shrubs read them (kTwiceBase)
    std::vector<std::array<uint8_t, 512>> tie_tail;
    // the capture's decisions (while the level's tables and the frame's requests are as the build will see them): per run,
    // whether its draws are made from the notes; each note's packet (ties, shrubs) or entry (tfrags) of the level's tables;
    // `twice`: the level has a shrub packet whose colours read VU1 memory past its block (kTwiceBase)
    std::vector<uint8_t> run_chained;
    std::vector<const StaticPacket*> tie_pk, shrub_pk;
    std::vector<int32_t> tfrag_cls;
    bool twice = false;
    // (the level's tie / shrub classes by their record's address, StaticLevel::gen's)
    uint32_t cls_gen = 0;
    std::unordered_map<uint32_t, uint32_t> tie_cls, shrub_cls;
    bool cls_twice = false;
};
struct ChainedStats {
    uint64_t scenes = 0;               // the scenes with a pass made from the notes
    uint64_t tfrags = 0, ties = 0, shrubs = 0;  // the draws made from them (tfrag draws, tie draws, shrub instances)
    uint64_t walked[3] = {};           // the tfrag / tie / shrub passes walked whole all the same (no notes that stand)
    uint64_t again = 0;                // the scenes made again without the notes (the chain's draw starts were not theirs)
    // (RAC1_PERF_WORLD_SCAN) the scenes made from a scan of the world's ranges, the scans that stopped (the ranges copied and
    // walked that frame), the scans' time, a scanned scene whose notes were not its events' (kept as made: never seen)
    uint64_t scanned = 0, scan_failed = 0, lost = 0;
    double scan_ms = 0;
    perf::DualCheck check;             // (=2) the frames compared
    uint64_t packets = 0, regs = 0;    // (=2) the packets / register writes compared
    // (=2, a level whose shrubs read VU1 memory past their block) the two walkers' private VU1 memory where those vertices can
    // read (quadwords 0x1e6 .. 0x3ff, 0 and 1), after each frame
    perf::DualCheck memory;
};
const ChainedStats& chained_world_stats();

// The comparison's and the direct world's statistics, over the run
struct DirectStats {
    uint64_t frames = 0, fallback = 0;      // the scenes built direct; the scans that failed (the chain copied and walked that frame)
    perf::DualCheck check;                  // (=2) the frames compared
    uint64_t packets = 0, regs = 0;         // (=2) the packets / register writes compared
    uint64_t tags = 0, codes = 0, unpacks = 0, starts = 0;
    uint64_t scans = 0;
    double ms = 0;  // (the scans' time, summed)
};
const DirectStats& direct_world_stats();
// orig: (host) (=2) the direct scene `d` against the walker's `w`: false at the first difference (noted). `chained`: the chained
// world's comparison (its own account; a tie / shrub packet compared by its content)
bool scene_compare(const SceneFrame& w, const SceneFrame& d, bool chained = false);

// A pass's shadow chain (mrp_lod.h), by the real range it replaces
struct SceneShadow {
    int pass = 0;
    uint32_t first = 0, end = 0, base = 0;
    std::vector<uint8_t> bytes;
    std::vector<std::pair<uint64_t, uint32_t>> sky_tex;
    bool has_a = false;
    std::array<float, 16> sky_a{};
};
// A byte buffer whose growth does not zero the new bytes (they are copied over at once)
template <class T>
struct NoInitAlloc : std::allocator<T> {
    template <class U>
    struct rebind {
        using other = NoInitAlloc<U>;
    };
    NoInitAlloc() = default;
    template <class U>
    NoInitAlloc(const NoInitAlloc<U>&) noexcept {}
    template <class U>
    void construct(U* p) noexcept {
        ::new (static_cast<void*>(p)) U;
    }
    template <class U, class... A>
    void construct(U* p, A&&... a) {
        ::new (static_cast<void*>(p)) U(std::forward<A>(a)...);
    }
};
using CaptureBytes = std::vector<uint8_t, NoInitAlloc<uint8_t>>;

// What a scene build reads of the game's state, captured on the game's thread once its update has ended (the chain's
// tags and data in the walk's order, the shadow chains, the passes' ranges, the projections and the camera, the sky's entries): the
// build itself then reads no EE memory (it can run on another thread while the game goes on)
struct SceneInput {
    bool ok = false;
    uint32_t chain_start = 0, chain_end = 0;
    std::vector<PassRange> passes;
    std::vector<SceneShadow> shadows;
    CaptureBytes bytes;
    std::vector<std::array<uint32_t, 3>> spans;  // (EE address, offset in bytes, length; 0xffffffff: a null pointer)
    // (the same range read again - a class's packet for each of its instances - is copied once: the spans share the bytes)
    std::vector<std::array<uint32_t, 3>> seen;  // (a small hash table: address, length, offset + 1)
    std::array<float, 16> a{}, a_clip{};          // the projections A 0x166d00, 0x166d40
    std::array<float, 3> camera{};                // 0x166dc0
    bool has_sky = false;
    uint32_t sky_asset = 0;
    std::vector<std::pair<uint64_t, uint32_t>> sky_tex;
    std::array<double, 16> sky_a{};
    // the resident colours (mrp_world_static.h; updated before the build, not changed while it runs): the GPU path's
    // instances name their slot there when their colours' UNPACK came from the table
    const ResidentColours* colours = nullptr;
    // the table kept from before the game's point lights (the modern lighting draws them per pixel): the clipping programs' draws,
    // which read VU1 memory's colours - the game's lights in them - take the table's too (else lit twice at the screen's edge)
    bool colours_frozen = false;
    // (stage 2) the frame's ties / shrubs made by the host (mrp_world_static.h): for a pass it covers (`stat->on`), the
    // chain's own draws in that pass's range are decoded (their effects on the VU state kept) but not drawn, and these are drawn at
    // the range's end. `stat_check` (RAC1_MRPW_STATIC_CHECK=1): nothing replaced; the walker's tie / shrub draws compared with them
    const StaticFrame* stat = nullptr;
    const StaticLevel* stat_level = nullptr;
    bool stat_check = false;
    // the GPU path's tfrag: its level data and resident colours (null: the CPU reference as before); `tfrag_kicks`: the
    // reference's kicks kept too (the GPU's vertices compared with them); `tfrag_host`: the frame's (entry, code) made by the host
    // (LOD > 0 / widened: the chain's tfrag draws decoded but not drawn, these drawn at the range's end); `tfrag_check`: compared only
    const TfragLevel* tfrag_level = nullptr;
    const TfragColours* tfrag_colours = nullptr;
    bool tfrag_kicks = false;
    const std::vector<std::pair<uint32_t, uint8_t>>* tfrag_host = nullptr;
    bool tfrag_check = false;
    // the modern lighting's tfrag casters outside the view (mrp_tfrag_gpu.h tfrag_shadow_decide): drawn at the tfrag range's end
    // as the host's, their packets ScenePacket::shadow
    const std::vector<std::pair<uint32_t, uint8_t>>* tfrag_shadow = nullptr;
    const std::vector<uint16_t>* tfrag_shadow_views = nullptr;  // (each one's shadow views)
    // the direct world (RAC1_PERF_DIRECT_WORLD): asked for this capture (`direct`); the capture's scan of the world's ranges (`dw.ok`:
    // the build makes the world from it; else the walk as before). `tfrag_cpu`: the CPU tfrag fallback's level (no GPU path:
    // tfrag_level null) - the host's tfrag draws by the CPU reference on images made from the level's data
    bool direct = false, dw_reset = false;  // (`dw_reset`: the scan's private VU1 started again, a new level)
    // the chained world (RAC1_PERF_WORLD_CHAINED): the passes' notes of their tie A / shrub A draws, captured with the chain
    ChainedWorld chained;
    int walker = 0;                         // (the walker the build uses: 1 the =2 comparison's direct build's own)
    DirectWorld dw;
    const TfragLevel* tfrag_cpu = nullptr;
    const TfragColours* tfrag_cpu_colours = nullptr;
    // a level mod's objects' models this frame (src/formats/host_meshes.h host_meshes_dynamic): drawn after its host meshes
    std::vector<HostMeshInstance> host_dyn;
    uint32_t host_sections = 0xffffffffu;  // (a session's current sections: their static host meshes drawn, host_meshes_sections)
};

#if defined(__WIIU__)
// The Wii U (MRP-lite, its scene from the static frame): a level mod's host meshes (src/formats/host_meshes.h) as the walker's scene
// has them (emit_host_meshes). Their inputs read from EE memory and the host on the game's thread (scene_host_meshes_capture: the tie
// pass's fog, the level's objects' models, the current sections), the packets made from them anywhere (scene_host_meshes: those bound
// to the world index `index`, appended to `f` in the view of `a` and `camera`)
struct HostMeshIn {
    float fog[4] = {};
    std::vector<HostMeshInstance> dyn;
    uint32_t sections = 0xffffffffu;
    bool any = false;  // (host meshes bound when captured)
    uint32_t colour_base = 0;  // (their colours in the resident table from here: 64 words an instance, static ones then the objects')
};
void scene_host_meshes_capture(HostMeshIn& in);
// the 64 colour words of host mesh instance `i` (the static ones, then the objects') as the resident table holds them (R in the low byte)
void scene_host_mesh_colours(const HostMeshIn& in, const void* index, std::vector<uint32_t>& words);
void scene_host_meshes(const void* index, const std::array<float, 16>& a, const std::array<float, 3>& camera, const HostMeshIn& in, SceneFrame& f);
#endif
// orig: (host) the frame's world scene, in two steps: the capture of the chain [chain_start, chain_end) (after the update, while the
// game's state does not change; the frame's shadow chains copied into the input), then the build from it (any thread): the chain
// walked to the end of its last world range, the world's packets in `out` (the sky's range: its DIRECT GIF streams and the
// particle program's kicks for its sprites, run on the private VU1) (the assets in `idx`; `reset`: the private VU1 started again,
// e.g. a new level; `kicks`: the GPU path's packets get their CPU reference kicks as well, for the check)
void scene_capture(uint32_t chain_start, uint32_t chain_end, SceneInput& in);
// orig: (host) the overlay addresses the capture reads (translated on the game's thread: OV sites are not for other threads) and the
// camera's position (read there through the cameras' view), and the
// capture from them (any thread, while the game's state does not change; the passes' notes and shadow chains are not touched meanwhile)
struct SceneAddrs {
    uint32_t a = 0, a_clip = 0, sky_asset = 0;
    std::array<float, 3> camera{};  // the camera's position 0x166dc0, read on the game's thread (the cameras' view: cameras.h)
};
SceneAddrs scene_addrs();
void scene_capture(uint32_t chain_start, uint32_t chain_end, SceneInput& in, const SceneAddrs& ad);
bool scene_build(const WorldIndex& idx, const SceneInput& in, SceneFrame& out, bool reset, bool kicks);
#if defined(__WIIU__)
// orig: (host) the frame's scene without the walker (the Wii U's MRP-lite: the world VU1 programs are not in its build): the host's
// ties / shrubs of `sf` as the GPU path's packets (as the walk emits them at its passes' ends, emit_static), in the view of the
// projection A `a` (0x166d00) and the camera; the walker's VU state those packets take - the tie A alpha-test state packet, the shrub
// A fog constants - read from the overlay's copies the passes' constants UNPACK (game thread: EE memory). Before them the host's tfrag
// draws `tdraws` (tfrag_decide's (entry, code) of level `tl`; null: none), as the walk emits them at the tfrag range's end
// (emit_tfrag_host), in the view and constants tfrag_pass_vu reads. The frame's GS registers before the world passes
// (SceneFrame::regs) are not made (none). No sky, far variants, casters. false: no level
bool scene_from_static(const StaticFrame& sf, const StaticLevel& sl, const std::array<float, 16>& a, const std::array<float, 3>& camera, const TfragLevel* tl,
                       const std::vector<std::pair<uint32_t, uint8_t>>* tdraws, SceneFrame& out);
// orig: (host) the view and the constants the frame's tfrag pass gives VU1 through its chain - what the walker's VU1 memory holds at
// the end of the tfrag range: 5..8 (R0, R1, R2, T) and 0x290..0x29d -, read from where the chain takes them (game thread, after the
// update: EE memory). false: not found (no tfrag pass this frame)
bool tfrag_pass_vu(std::array<float, 16>& view, std::array<uint32_t, 4 * 14>& consts);
#endif
// orig: (host) the build's EE reads the capture did not have (0: the walk and the capture agree)
uint64_t scene_capture_misses();

// orig: (host) the in-game check (RAC1_WORLD_MRP_CHECK=1, with the faithful world): each world draw start of the real VU1's
// chain run, its kicked packets, compared with the scene's at the frame's end (mrp_world_check.h's comparisons)
void scene_check_start(Program prog, uint32_t start);
void scene_check_kick(const uint8_t* data, uint32_t qwc);
void scene_check_frame(const SceneFrame& f, CheckStats& stats);

// The draw starts (the starts that kick): shrub 0x063, tie 0x000, tfrag A's LOD starts and B's 0x002.
bool is_draw_start(Program prog, uint32_t start);

}  // namespace rac1::mrpw

#endif
