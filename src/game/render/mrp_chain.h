// The MRP's reader of the frame's DMA chain (host code, none of it the game's). The game still builds a frame's chain - its VIF
// codes, its GIF packets, its texture uploads - and the MRP takes from it what it draws itself:
//  - the 2D (the HUD, text, menus, fades, tints, the menus' pictures drawn into the GS's memory): the GIF packets read directly,
//    each primitive with the GS state it was kicked with and its texture (decoded once from the GS's local memory, gs_memory.h),
//    drawn by mrp_2d.h;
//  - the 3D effects (mrp_fx.h): the ranges the producers noted, their VU1 programs (the particles', program 7's) run on the
//    reader's own VU1, the kicked primitives kept for mrp_fx, program 7's batches taken as the program finds them;
//  - the texture uploads written into the GS's local memory, which the game reads back (libgraph's store, gs_memory.h).
// Nothing else: the world's and the mobys' ranges (the MRP draws them from their own decoding) are walked over, their VU1 program
// starts only flip the VU1's double buffer; the VU1 programs outside the effects' ranges (the moby program's set-up) run for the
// VU1's state the next ones read, their kicks dropped; no primitive is drawn by GS emulation. The GS replica
// (runtime/gs/gs_emu.h, gs_draw.h) stays the faithful reference (RAC1_MRP=0, the debug menu's "VU emulation").
//
// The chain is captured on the game's thread (its tags and data copied) and read on a worker thread of its own ("MRP chain
// worker"), joined before the drawing, the next chain and the game's own GS transfers (libgraph: gs::memory_join).
#ifndef RAC1_GAME_RENDER_MRP_CHAIN_H
#define RAC1_GAME_RENDER_MRP_CHAIN_H
#if defined(__WIIU__) || defined(RAC1_WIIU_VIEW_PC)
#include <game/render/wiiu_view.h>
#endif

#include <runtime/gs/gs_types.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <utility>
#include <vector>

namespace rac1 {

// What a frame's chain is read with (set on the game's thread, by the chain's stage in the host's prepare).
struct MrpChainInput {
    uint32_t start = 0, end = 0;  // the chain's first tag and its end (its last tag + 1, when it has no END)
    // tags at addresses in [first, last] walked over: their VIF codes and data not read (the MRP's world and mobys, the drop
    // shadows, the moby uploads). `mscals`: the VU1 program starts the range makes (its double buffer flipped that many times
    // when its first tag is met). `host_3d` non-zero: the MRP draws this range's 3D into a render target (a type-8 primitive at
    // the range's first tag: the menus' item models). `moby`: a range of the moby pass (moby_mark).
    // `dry` false: the range is read as any other (only its marks taken: a moby's when the MRP draws the mobys but the game did
    // not skip their GS work - the Vendor's screens)
    struct Skip {
        uint32_t first = 0, last = 0;
        uint32_t mscals = 0;
        uint32_t host_3d = 0;
        bool moby = false;
        bool dry = true;
#if defined(__WIIU__)
        // (host) ((2026-12-27) the Wii U) a moby range read (`dry` false) whose vertices the game did not write - their skinning skipped -: its GIF
        // packets alone are read, its other bytes are the packet buffer's older ones (Reader::vif_bare)
        bool bare = false;
#endif
    };
    std::vector<Skip> skips;
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
    // the Vendor's screens with their mobys' ranges dry: after each the texture filter its last kick would leave, which the panels take
    bool moby_filter = false;
#endif
    // the widened view's shadow chains (mrp_lod.h), each read before the real range [first, end) it stands for: the effects
    // (their 3D) from the substitute, the 2D from the real range (gs::Primitive::sub 1 / 2); the uploads and the GS state the
    // substitute changed put back before the real range
    struct Sub {
        uint32_t first = 0, end = 0;
        std::vector<uint8_t> bytes;
    };
    std::vector<Sub> subs;
    float side_widen[2] = {1.0f, 1.0f};  // the VU1 programs' side tests (vu1::g_side_widen)
    // the effects' ranges (mrp_fx: their primitives marked fx `kind`, fx_id `id`; `sub` 0 the real chain's, k substitute k - 1's)
    struct Fx {
        uint32_t first = 0, last = 0;
        uint8_t sub = 0;
        uint8_t kind = 1;
        uint32_t id = 0;
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
        bool engine = false;  // the engine draws it from the game's records (particles): its programs not run, a type-10 primitive in its place
#endif
    };
    std::vector<Fx> fx;
    // VU1 program 7's ranges (the draw lists' callbacks): each start of the program whose code hashes to vu7_hash at 0xc / 0xe
    // kept as a batch (gs::Vu7Batch), its kicks read for their clipping flags only
    struct Vu7 {
        uint32_t first = 0, last = 0;
        uint8_t sub = 0;
        uint32_t tag = 0;
    };
    std::vector<Vu7> vu7;
    uint64_t vu7_hash = 0;
    uint8_t vu7_kind = 0;
    std::vector<std::pair<uint32_t, uint32_t>> layers;  // a widened view's full-screen 2D layers (gs::Primitive::layer)
    struct Hud {
        uint32_t first = 0, last = 0;
        uint8_t side = 0;
        uint8_t sub = 0;  // 0 the real chain's, k substitute k - 1's (a space fight's HUD drawn in the effects' shadow)
    };
    std::vector<Hud> hud;  // a HUD wider than 4:3: its side elements (gs::Primitive::hud), sorted by (sub, first)
    // a widened view's space fight HUD (render_view_proj_note: gs::Primitive::proj): its 2D drawn past the frame's sides, from the
    // substitute when one stands in for the real range (the real range's then not drawn). Sorted by (sub, first)
    struct Proj {
        uint32_t first = 0, last = 0;
        uint8_t sub = 0;
    };
    std::vector<Proj> proj;
    // the effects block's HUD part (render_view_keep_note) when the effects' shadow stands in for the real block: the real range's
    // drawn as if no substitute stood in for it (sub 0), the substitute's (sub k) drawn not at all. Sorted by (sub, first)
    struct Keep {
        uint32_t first = 0, last = 0;
        uint8_t sub = 0;
    };
    std::vector<Keep> keep;
    // the frame (block, width in 64 pixels, rows; bw 0: none): an IMAGE transfer into it is a type-7 primitive (the Vendor's
    // screens putting their stored picture back)
    uint32_t scr_bp = 0, scr_bw = 0, scr_h = 0;
#if RAC1_WIIU_VIEW
    // (host) ((2026-12-26) the Wii U) that picture is not the Vendor's, which the port has as it was shown, but one the game sent - the credits'
    // slides -: its pixels read from the local memory
    bool scr_read = false;
    // (host) the tag at which the GS registers are kept as the reading has them before it (MrpChainFrame::regs_at; 0: none): the
    // Wii U's first world pass, whose registers its world backend takes in place of the walker's (MRP_LITE.md, the 2D on mrp_2d)
    uint32_t regs_tag = 0;
#endif
#if defined(__WIIU__)
    // (host) ((2026-12-26) the Wii U) nothing writes the game's memory until this reading is done - a frame whose drawing no update runs beside:
    // the menus, the Vendor's screens, the scenes, the fades -: the chain read where it lies, no copy made of it first. The pause menu's sends
    // ~1 MB of its pictures every frame: 8 ms of copying, with the main thread waiting, before the reading could start
    bool still = false;
#endif
};

// A frame's chain as read: its primitives in the chain's order (the 2D, the effects' (fx), type 7 / 8 / 9 markers), program 7's
// batches, and where the MRP's mobys (moby_mark) and effects (fx_mark) go in that order.
struct MrpChainFrame {
    std::vector<gs::Primitive> prims;
    std::vector<gs::Vu7Batch> vu7_batches;
    std::vector<gs::Vu7Vertex> vu7_verts;
    size_t fx_mark = SIZE_MAX, moby_mark = SIZE_MAX;
    bool fx_external = false;  // effects ranges were given: mrp_fx draws them
    // the primitives the VU1 programs outside the effects' ranges kicked (not kept): 3D nobody draws (the frame before's chain walked
    // again - its world's ranges unknown, the MRP's scene not of it - shows the picture kept instead)
    uint64_t dropped_3d = 0;
    uint64_t tags = 0, skipped_tags = 0, program_runs = 0, flips = 0;  // (statistics)
#if RAC1_WIIU_VIEW
    // the GS registers before the tag MrpChainInput::regs_tag (regs_at_ok false: no such tag met)
    bool regs_at_ok = false;
    uint64_t regs_at[0x80] = {};
#endif
#if defined(__WIIU__)
    // (host) ((2026-12-26) the effects' short way, ports/wiiu/game/wiiu_fx_direct.h) what a type-10 primitive stands for (its fx_id): vertices
    // made already, in the frame's own buffer (mrp_fx.h mrp_fx_direct_room)
    struct FxDirect {
        uint8_t kind = 0;
        uint32_t first = 0, count = 0;  // vertices; kFxvIndexed: indices, from the vertex `base`
        uint32_t base = 0;
        uint8_t amax = 255;  // the greatest alpha of its colours (255: not known)
    };
    std::vector<FxDirect> fx_direct;
    // (testing, RAC1_WIIU_FX_SURFACES=2: program 7's kept batches made the short way too, by their index in vu7_batches)
    struct FxCheck {
        uint32_t batch = 0;
        FxDirect fans, whole;
    };
    std::vector<FxCheck> fx_check;
    // (testing, RAC1_WIIU_FX_KICKS=2: an effect's triangle or sprite made the short way too, by its primitive's index in prims)
    struct KickCheck {
        uint32_t prim = 0;
        FxDirect run;
    };
    std::vector<KickCheck> kick_check;
#endif
};

// orig: (host) the frame's chain captured with `in` and its reading started (on the worker; `async` false: here, now)
void mrp_chain_start(MrpChainInput&& in, bool async);
// orig: (host) the reading waited for
void mrp_chain_join();
#if RAC1_WIIU_VIEW
// orig: (host) ((2026-11-09) the Wii U: the chain's capture - its copy out of EE memory - made by the worker itself, RAC1_WIIU_CHAIN_CAPTURE_W)
// the copy waited for: nothing may write EE memory (the game's update) before it; at once when there is none pending
void mrp_chain_wait_captured();
#if defined(__WIIU__)
// orig: (host) the worker has a chain it is not done with
bool mrp_chain_reading();
// orig: (host) ... asked without its lock, many times a frame: true or false a moment late
bool mrp_chain_busy();
#endif
#endif
#if defined(__WIIU__)
// orig: (host) ((2026-12-26) RAC1_WIIU_SKY_LATER) `fn` run once by the next mrp_chain_start's job before anything else - on the worker, ahead of
// its copy of the chain (what takes the copied buffer again waits for both) and of its reading, which shares VU1's memos with it -, or at
// once when that start has no worker: work of the frame's taken off the main thread while the game is held. It must not throw
void mrp_chain_before_copy(void (*fn)());
// orig: (host) ((2026-12-26) RAC1_WIIU_CHAIN_LIVE, default 1) whether the game's next update may start while the worker still copies the chain:
// as on the PS2, where the DMA reads the frame's packets during the update after it. The game writes the other of its two packet buffers
// then; what takes the copied one again waits for the copy (mrp_chain_buffer_taken: the game's flip), and so does a second update in the
// same host frame. 0: the update waits for the copy, as before; 2 (testing): as 0, and every update followed by mrp_chain_live_check
int mrp_chain_live_mode();
// orig: (host) the game starts to write the packet buffer at `start`: the copy under way of a chain in it waited for
void mrp_chain_buffer_taken(uint32_t start);
// orig: (host) ((2026-12-30) RAC1_WIIU_CHAIN_PLACE, default 1) whether a plain frame's chain is read where it lies too (MrpChainInput::still), the
// game's next update beside the reading: as the PS2's DMA read it, the packets in the one buffer while the EE filled the other. 0: copied
// first, as before; 2 (testing): copied as well, and the copy looked at against the memory once the reading is over
int mrp_chain_place_mode();
// orig: (host) what the last frame's chain names may be written over from here on (the game waits for its DMA, takes its first packet buffer
// again, unpacks or reads from the disc into its memory): a copy under way, or a reading where it lies, waited for. At once with neither
void mrp_chain_let_go();
// orig: (host) testing (RAC1_WIIU_CHAIN_LIVE=2): the first update that follows a chain's start (armed there) at its first wait for the copy,
// or at its end when it makes none: the bytes the copy took against the memory as it is then - what a copy made beside the update could
// have found changed -, told by place
void mrp_chain_live_arm(uint64_t frame, int level);
void mrp_chain_live_check();
#endif
// orig: (host) the last chain read (after mrp_chain_join); cleared by mrp_chain_clear
const MrpChainFrame& mrp_chain_frame();
void mrp_chain_clear();
// orig: (host) the frame read last is the reader's (true) or the GS replica's (false): which one the drawing takes
bool mrp_chain_used();
void mrp_chain_set_used(bool used);
// orig: (host) a GS register as the last chain read left it: the reader's, or the GS replica's when it read the chain (the moby
// renderer's FOGCOL, the world scene's registers before the frame's chain)
uint64_t mrp_chain_gs_reg(uint32_t r);
// orig: (host) on this thread, the reader is inside a moby range it reads as any other (MrpChainInput::Skip::dry false: the Vendor's
// screens, whose mobys the MRP draws): the moby programs' starts are run for the GS registers their kicks set (vu1::g_start_hook),
// their primitives dropped. The 2D after them draws with that state, as on the GS: the Vendor's panels, drawn into a render target
// and from it onto the screen, take their bilinear filter (TEX1 MMAG) from the last moby's kick
bool mrp_chain_reading_moby_state();
#if defined(__WIIU__)
// orig: (host) ((2026-12-26) the effects' short way) the program start under way on `vu` (a vu1::Vu1) is done without its program: the
// reader made what it draws and left the state it leaves (asked by vu1::g_start_hook)
bool mrp_chain_start_taken(const void* vu);
// orig: (host) ((2026-12-26) the uploads kept back, ports/wiiu/game/wiiu_gs_uploads.h) the GS's local memory made what the chains read so far
// leave in it: after gs::memory_join, before anything else reads or writes it
void mrp_chain_memory_settle();
// orig: (host) a level change: what is kept of the uploads and their images forgotten (their memory made whole first)
void mrp_chain_memory_forget();
#endif
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
// orig: (host) the program starting now on this thread is one the reader needs nothing of: program 7's on a batch it has kept, which is
// drawn from its input (asked by vu1::g_start_hook; RAC1_VU7_RUN)
bool mrp_chain_program_unneeded();
#endif
// orig: (host) whether the reader reads the frames' chains: the MRP draws the world, the mobys and the effects (RAC1_MRP_CHAIN=0,
// testing: the GS replica reads them, as before the reader)
bool mrp_chain_wanted();
// orig: (host) testing (RAC1_MRP_CHAIN_CHECK=1): the reader's last frame against the GS replica's walk of the same chain from the
// same local memory: their primitives (the replica's that the MRP never draws left out: program 7's kicks, the effects of a real
// range a substitute stood in for, the moby programs' kicks), program 7's batches, the marks; the differences printed
void mrp_chain_check(uint64_t frame, const std::vector<gs::Primitive>& prims, const std::vector<gs::Vu7Batch>& batches,
                     const std::vector<gs::Vu7Vertex>& verts, size_t fx_mark, size_t moby_mark);

}  // namespace rac1

#endif
