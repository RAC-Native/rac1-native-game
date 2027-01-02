// See mrp_chain.h.
#include <rac/texture_packs/gs.h>
#include <game/render/mrp_chain.h>

#include <game/render/mrp_fx.h>
#include <game/render/render_toggles.h>
#include <profiler/host_profiler.h>
#include <runtime/gs/gs_emu.h>
#include <runtime/gs/gs_memory.h>
#include <runtime/kernel/ee_memory.h>
#include <runtime/vu/vu1.h>
#if RAC1_WIIU_VIEW
#include <game/ovl/shadows_vu1.h>
#include <platform/core_timeline.h>
#include <platform/pinned_thread.h>
#endif
#if defined(__WIIU__)
#include <ports/wiiu/game/wiiu_fx_direct.h>
#include <game/ovl/ovl_reloc.h>
#include <ports/wiiu/game/wiiu_gs_uploads.h>
#endif

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <mutex>
#include <thread>
#if defined(__WIIU__)
#include <coreinit/core.h>
#include <cstddef>
#include <map>
#include <utility>
#include <coreinit/thread.h>
#include <coreinit/time.h>
#endif

namespace rac1 {

namespace {

using gs::DrawState;
using gs::Primitive;
using gs::TexImage;
using gs::Vertex;
using gs::Vu7Batch;
using gs::Vu7Vertex;

#if RAC1_WIIU_VIEW
// orig: (host) a doubleword of EE / VU memory: host-native 32-bit words, the low one first (ee_memory.h; the same on a
// little-endian host)
uint64_t r64(const uint8_t* p) {
    uint32_t w[2];
    std::memcpy(w, p, 8);
    return (static_cast<uint64_t>(w[1]) << 32) | w[0];
}
// orig: (host) the PS2's byte i of a word-aligned block of EE memory
uint8_t byte_at(const uint8_t* p, uint32_t i) { return p[i ^ EE_BYTE_SWIZZLE]; }
#else
// orig: (host)
uint64_t r64(const uint8_t* p) {
    uint64_t v;
    std::memcpy(&v, p, 8);
    return v;
}
#endif
// orig: (host)
uint32_t r32(const uint8_t* p) {
    uint32_t v;
    std::memcpy(&v, p, 4);
    return v;
}
// orig: (host)
float f32(uint32_t v) {
    float f;
    std::memcpy(&f, &v, 4);
    return f;
}
using gs::field;

constexpr uint32_t kSubFlag = 0x80000000u;
constexpr int kSubShift = 26;
constexpr int kMaxSubs = 4;
uint32_t sub_flagged(uint32_t a, int k) { return a | kSubFlag | (static_cast<uint32_t>(k) << kSubShift); }

// A frame's chain as the game's thread copied it: the input, and the bytes the reading asks for, in the order it asks
// (the tags, then each tag's data; the skipped tags' data not taken).
struct Capture {
    MrpChainInput in;
    std::vector<uint8_t> bytes;
    std::vector<std::array<uint32_t, 3>> spans;  // (address as asked, offset, length; 0xffffffff: none)
#if defined(__WIIU__)
    bool still = false;  // (MrpChainInput::still: no copy, the bytes read where they lie)
    bool runs = false;   // (a span for each row of bytes asked for one after the other, not for each asking: capture())
    // (runs) the bytes asked for next, the span `at` under way, `taken` of it asked for before (nullptr: the walk found none there)
    // orig: (host)
    const uint8_t* next(uint32_t a, uint32_t n, size_t& at, uint32_t& taken) const {
        if (at >= spans.size() || a != spans[at][0] + taken) return nullptr;  // (never: the capture followed the same tags)
        const std::array<uint32_t, 3>& sp = spans[at];
        if (sp[2] == 0xffffffffu) {
            ++at;
            return nullptr;
        }
        if (n > sp[2] - taken) return nullptr;
        const uint8_t* const b = bytes.data() + sp[1] + taken;
        taken += n;
        if (taken == sp[2]) ++at, taken = 0;
        return b;
    }
#endif
};

// The skip ranges sorted by `first`: the range holding the tag at `addr` (-1: none)
// orig: (host)
long skip_of(const std::vector<MrpChainInput::Skip>& sk, uint32_t addr) {
    if (sk.empty()) return -1;
    auto it = std::upper_bound(sk.begin(), sk.end(), addr, [](uint32_t a, const MrpChainInput::Skip& r) { return a < r.first; });
    while (it != sk.begin()) {
        --it;
        if (addr <= it->last) return static_cast<long>(it - sk.begin());
        if (addr - it->first > 0x100000u) break;  // (ranges are short: no need to look further back)
    }
    return -1;
}

// The walk of the chain's tags (shared by the capture and the reading, so that both ask for the same bytes in the same order):
// `on_tag(addr as asked, tag bytes, in_sub, sub index, sub state)` reads a tag, `data(addr as asked, length)` its data.
// The substitutes as the GS replica walks them: a substitute k from its real range's first tag, then the real range again.
struct Walk {
    const MrpChainInput& in;
    explicit Walk(const MrpChainInput& i) : in(i) {}
    const bool* stop = nullptr;  // (the reading's: set, the walk ends at the next tag)
    template <class Mem, class OnTag>
    void run(Mem&& mem, OnTag&& on_tag) {
        std::vector<uint32_t> stack;
        uint32_t addr = in.start & ee_dma_addr_mask();
        bool in_sub = false, drop = false;
        int cur = -1;
        uint32_t sub_lo = 0, sub_hi = 0, done = 0;
        const int nsubs = std::min(static_cast<int>(in.subs.size()), kMaxSubs);
        auto sub_addr = [&](uint32_t a) { return in_sub && a >= sub_lo && a < sub_hi ? sub_flagged(a, cur) : a; };
        // (host, 22/12) a chain that comes back to a tag with nothing called and the same substitute's state loops for good (a
        // guest's first frames after a join: the reading ran up to the guard, VU1 programs and all, for seconds): Brent's
        // cycle finding on those tags, the walk ended at the loop's first return
        uint64_t brent_key = ~0ull, brent_power = 1, brent_lam = 0;
        for (int guard = 0; guard < 200000 && (stop == nullptr || !*stop); ++guard) {
            if (stack.empty()) {
                const uint64_t key = static_cast<uint64_t>(addr) | static_cast<uint64_t>(in_sub) << 32 | static_cast<uint64_t>(drop) << 33 |
                                     static_cast<uint64_t>(cur + 1) << 34 | static_cast<uint64_t>(done) << 40;
                if (key == brent_key) {
                    static std::atomic<int> told{0};
                    if (told.fetch_add(1) < 8)
                        std::fprintf(stderr, "[mrp-chain] a frame's chain loops back to its tag at %08x after %llu tags: read up to there\n", addr,
                                     static_cast<unsigned long long>(brent_lam));
                    return;
                }
                if (brent_lam == brent_power) brent_key = key, brent_power <<= 1, brent_lam = 0;
                ++brent_lam;
            }
            int event = 0;  // 1: a substitute starts here, 2: it ended (the real range from here), 3: the real range ended
            if (!in_sub && !drop)
                for (int k = 0; k < nsubs; ++k)
                    if ((done >> k & 1u) == 0 && addr == in.subs[static_cast<size_t>(k)].first) {
                        cur = k;
                        sub_lo = in.subs[static_cast<size_t>(k)].first;
                        sub_hi = sub_lo + static_cast<uint32_t>(in.subs[static_cast<size_t>(k)].bytes.size());
                        in_sub = true;
                        stack.clear();
                        event = 1;
                        break;
                    }
            if (in_sub && addr == sub_hi) {
                in_sub = false;
                drop = true;
                addr = sub_lo;
                stack.clear();
                event = 2;
            }
            if (drop && addr == in.subs[static_cast<size_t>(cur)].end) {
                drop = false;
                done |= 1u << cur;
                cur = -1;
                event = event == 0 ? 3 : event;
            }
            if (in.end != 0 && !in_sub && addr == (in.end & ee_dma_addr_mask())) return;  // (the substitute may reach past the real chain's end)
            const uint8_t* t = mem(sub_addr(addr), 16u);
            if (t == nullptr) return;
            const uint64_t lo = r64(t);
            const uint32_t qwc = field(lo, 0, 16), id = field(lo, 28, 3);
            const uint32_t a = field(lo, 32, 31) & ee_dma_addr_mask();
            uint32_t data = addr + 16, next = addr + 16 + qwc * 16;
            bool stop = false;
            switch (id) {
            case 0: data = a; stop = true; break;               // REFE
            case 1: break;                                      // CNT
            case 2: next = a; break;                            // NEXT
            case 3: case 4: data = a; next = addr + 16; break;  // REF / REFS
            case 5: stack.push_back(next); next = a; break;     // CALL
            case 6:                                             // RET
                if (stack.empty()) stop = true;
                else { next = stack.back(); stack.pop_back(); }
                break;
            case 7: stop = true; break;  // END
            }
            const long skip = in_sub ? -1 : skip_of(in.skips, addr);
            const uint8_t* d = nullptr;
            if (qwc != 0 && (skip < 0 || !in.skips[static_cast<size_t>(skip)].dry)) d = mem(sub_addr(data), qwc * 16);
            on_tag(addr, t, d, qwc, skip, in_sub, drop, cur, event);
            if (stop) return;
            addr = next;
        }
    }
    // (EE memory, or substitute k's bytes for an address that carries kSubFlag and k)
    const uint8_t* sub_mem(uint32_t a) const {
        if ((a & kSubFlag) == 0) return static_cast<const uint8_t*>(ee_ram_ptr_read(a));
        const size_t k = (a >> kSubShift) & 7u;
        if (k >= in.subs.size()) return nullptr;
        const auto& u = in.subs[k];
        const uint32_t o = (a & 0x01ffffffu) - u.first;
        return o < u.bytes.size() ? u.bytes.data() + o : nullptr;
    }
};

// (the reader's thread inside a moby range read as any other: mrp_chain_reading_moby_state)
thread_local bool t_moby_state = false;

// The reader: the GS registers and the GIF's state, the VU1 the effects' programs run on, the frame read.
class Reader : public vu1::StartObserver {
public:
    MrpChainFrame frame;
    uint64_t regs[0x80] = {};
#if RAC1_WIIU_VIEW
    // TEX1 as the 3D passes leave it (MMAG / MMIN linear, L 0, K -7: the game's own word for its textures): their programs, which write it,
    // are not run here - the MRP draws the world and the mobys -, and the game's 2D writes none: the title's letters and panels, with no
    // effect's pass before them to write it, were sampled at the nearest texel
    Reader() { regs[0x14] = regs[0x15] = 0x0000ff9000000260ull; }
#endif

    void read(const Capture& c) {
        const MrpChainInput& in = c.in;
        in_ = &in;
#if RAC1_WIIU_VIEW
        ctl::chain_begin();  // ((2026-10-30) the cores' timeline, the Wii U's timing: the reading's start and its time by kind)
        t_read0_ = std::chrono::steady_clock::now();
        np_ = 0;  // (the primitives of the reading before kept to be made again: their vertices' memory - new_prim)
        if (!pool_on()) {  // (RAC1_MRP_CHAIN_POOL=0: each primitive made anew, as before)
            frame.prims.clear();
            spare_.clear();
        }
#else
        frame.prims.clear();
#endif
        frame.vu7_batches.clear();
        frame.vu7_verts.clear();
        frame.fx_mark = frame.moby_mark = SIZE_MAX;
        frame.fx_external = !in.fx.empty() || (!in.vu7.empty() && in.vu7_kind != 0);
        frame.tags = frame.skipped_tags = frame.program_runs = frame.flips = frame.dropped_3d = 0;
#if RAC1_WIIU_VIEW
        frame.regs_at_ok = false;
#endif
#if defined(__WIIU__)
        frame.fx_direct.clear();
        frame.fx_check.clear();
        frame.kick_check.clear();
        surf_made_[0] = surf_made_[1] = false;
        kicks_.id = kNoVertex;
        kicks_.np = SIZE_MAX;
        kicks_.left = 0;
        const bool direct = mrp_fx_direct_mode() != 0 || mrp_fx_surfaces_mode() != 0 || mrp_fx_kicks_mode() != 0;
        if (direct) mrp_fx_direct_begin();
#endif
        tag_left_ = 0;
        scr_prim_ = -1;
        skip_started_.assign(in.skips.size(), false);
        struct Observe {  // (program 7's starts: its batches taken before it runs; on this thread)
            vu1::StartObserver* before;
            explicit Observe(vu1::StartObserver* o) : before(vu1::g_start_observer) { vu1::g_start_observer = o; }
            ~Observe() { vu1::g_start_observer = before; }
        } observe{this};
        struct SideWiden {  // (the view's widening for the VU1 programs this reading runs, on this thread)
            float before[2];
            explicit SideWiden(const float w[2]) : before{vu1::g_side_widen[0], vu1::g_side_widen[1]} {
                vu1::g_side_widen[0] = w[0] > 1.0f ? w[0] : 1.0f;
                vu1::g_side_widen[1] = w[1] > 1.0f ? w[1] : 1.0f;
            }
            ~SideWiden() {
                vu1::g_side_widen[0] = before[0];
                vu1::g_side_widen[1] = before[1];
            }
        } side_widen{in.side_widen};
        gs::LocalMemory& mem = gs::local_memory();
#if defined(__WIIU__)
        if (c.still) {
            const uint8_t* const ram = static_cast<const uint8_t*>(ee_ram_ptr_read(0));
            uploads_.begin(ram, ram + ee_ram_size());  // (the bytes there until the reading's end)
        } else {
            uploads_.begin(c.bytes.data(), c.bytes.data() + c.bytes.size());
        }
#endif
        // the state a substitute's reading changes, put back before its real range (the uploads: the memory's undo)
        struct Saved {
            vu1::Vu1 vu;
            uint64_t regs[0x80];
            Vertex cur;
            std::vector<Vertex> queue;
            gs::LocalMemory::TransferState xfer;
            uint32_t tag_left, tag_flg, tag_nreg, tag_reg;
            uint64_t tag_regs;
        };
        std::unique_ptr<Saved> saved;
        size_t at = 0;
#if defined(__WIIU__)
        uint32_t taken = 0;  // (Capture::next)
#endif
        Walk w(in);
        // (host, 22/12) a reading that runs over 400 ms is let go: the frame drawn as far as it got. A guest's first frames
        // after a join had readings of 2 s to a minute (the game's thread waiting on it, the network not pumped, Orxon and
        // the tests: every thread's stack in net_play.cpp's [stall]); the game goes on, the next frame drawn whole
        const auto read_from = std::chrono::steady_clock::now();
        bool too_long = false;
        uint32_t tags_seen = 0;
        w.stop = &too_long;
        w.run(
#if defined(__WIIU__)
            [&c, &at, &taken, &w](uint32_t a, uint32_t n) -> const uint8_t* {
                if (c.still) return w.sub_mem(a);
                if (c.runs) return c.next(a, n, at, taken);
#else
            [&c, &at](uint32_t a, uint32_t) -> const uint8_t* {
#endif
                if (at < c.spans.size() && c.spans[at][0] == a) {
                    const auto& sp = c.spans[at++];
                    return sp[2] == 0xffffffffu ? nullptr : c.bytes.data() + sp[1];
                }
                return nullptr;  // (never: the capture followed the same tags)
            },
            [&](uint32_t addr, const uint8_t* t, const uint8_t* d, uint32_t qwc, long skip, bool in_sub, bool drop, int cur, int event) {
                if (event == 1) {  // a substitute's reading starts: the state kept
                    saved.reset(new Saved{vu_, {}, cur_, queue_, mem.transfer_state(), tag_left_, tag_flg_, tag_nreg_, tag_reg_, tag_regs_});
                    std::memcpy(saved->regs, regs, sizeof regs);
#if defined(__WIIU__)
                    uploads_.undo_begin();
#else
                    mem.undo_begin();
#endif
                } else if (event == 2 && saved != nullptr) {  // its end: the state put back, the real range read
#if defined(__WIIU__)
                    uploads_.undo_restore();
#else
                    mem.undo_restore();
#endif
                    vu_ = saved->vu;
                    std::memcpy(regs, saved->regs, sizeof regs);
                    cur_ = saved->cur;
                    queue_ = saved->queue;
#if defined(__WIIU__)
                    ++gen_;
                    kicks_.made[0] = kicks_.made[1] = kicks_.made[2] = kNoVertex;
#endif
                    mem.set_transfer_state(saved->xfer);
                    tag_left_ = saved->tag_left;
                    tag_flg_ = saved->tag_flg;
                    tag_nreg_ = saved->tag_nreg;
                    tag_reg_ = saved->tag_reg;
                    tag_regs_ = saved->tag_regs;
                    saved.reset();
                }
#if RAC1_WIIU_VIEW
#if defined(__WIIU__)
                // A local player's private chain lives above 32 MB.
                constexpr uint32_t regs_mask = 0x03fffff0u;
#else
                constexpr uint32_t regs_mask = 0x01fffff0u;
#endif
                if (in.regs_tag != 0 && !in_sub && !drop && !frame.regs_at_ok && addr == (in.regs_tag & regs_mask)) {  // (the registers before this tag)
                    std::memcpy(frame.regs_at, regs, sizeof regs);
                    frame.regs_at_ok = true;
                }
#endif
                if ((++tags_seen & 63u) == 0 && std::chrono::steady_clock::now() - read_from > std::chrono::milliseconds(400)) {
                    too_long = true;
                    std::fprintf(stderr, "[mrp-chain] a frame's reading let go after 400 ms: %u tags read, the last at %08x (qwc %u)\n",
                                 tags_seen, addr, qwc);
                    return;
                }
                sub_wide_ = in_sub;
                sub_drop_ = drop;
                ++frame.tags;
                const uint8_t sb = in_sub ? static_cast<uint8_t>(cur + 1) : 0;
                marks(addr, sb, in_sub);
                // (the effects block's HUD part, MrpChainInput::keep: the substitute's not drawn, the real range's drawn as if alone)
                sub_skip_ = false;
                if ((in_sub || drop) && keep_at(addr, sb)) {
                    if (in_sub) sub_skip_ = true;
                    else sub_wide_ = sub_drop_ = false;
                }
                const bool dry = skip >= 0 && in.skips[static_cast<size_t>(skip)].dry;
                if (skip >= 0) {
                    if (dry) ++frame.skipped_tags;
                    const size_t k = static_cast<size_t>(skip);
                    if (!skip_started_[k]) {  // the range's VU1 program starts, once: the double buffer flipped
                        skip_started_[k] = true;
                        const MrpChainInput::Skip& r = in.skips[k];
#if RAC1_WIIU_VIEW
                        if (r.moby && frame.moby_mark == SIZE_MAX) frame.moby_mark = np_;
                        if (r.host_3d != 0) {  // the host's 3D in the primitives' order, with context 1's state now
                            if (scr_prim_ >= 0) screen_picture();
                            Primitive& p = new_prim();
#else
                        if (r.moby && frame.moby_mark == SIZE_MAX) frame.moby_mark = frame.prims.size();
                        if (r.host_3d != 0) {  // the host's 3D in the primitives' order, with context 1's state now
                            if (scr_prim_ >= 0) screen_picture();
                            Primitive p;
#endif
                            p.type = 8;
                            DrawState& s = p.st;
                            s.prim = regs[0x00];
                            s.alpha = regs[0x42];
                            s.test = regs[0x47];
                            s.scissor = regs[0x40];
                            s.fba = regs[0x4a];
                            s.frame = regs[0x4c];
                            s.zbuf = regs[0x4e];
                            s.xyoffset = regs[0x18];
                            p.fx_id = r.host_3d;
#if RAC1_WIIU_VIEW
#else
                            frame.prims.push_back(std::move(p));
#endif
                        }
                        if (dry) {
                            for (uint32_t m = 0; m < r.mscals; ++m) vu1::flip_buffers(vu_, vu_.next_pc);
                            frame.flips += r.mscals;
                        }
                    }
                    if (dry) return;  // (its VIF codes and data not read)
                }
                // the tag's VIF codes (its upper 64 bits; its lower half, not sent to the VIF, as two NOPs), then its data from
                // the next quadword, one stream
                t_moby_state = skip >= 0 && in.skips[static_cast<size_t>(skip)].moby;  // (dry here is false)
#if defined(__WIIU__)
                bare_ = t_moby_state && in.skips[static_cast<size_t>(skip)].bare;
#endif
                // (host) the tag and its data read where they are when the data follows the tag (a CNT / NEXT...): the stream from
                // the tag's upper half, its quadwords as the copy's (RAC1_PERF_GS_MEM=0: always copied)
                static const bool in_place = std::getenv("RAC1_PERF_GS_MEM") == nullptr || std::atoi(std::getenv("RAC1_PERF_GS_MEM")) != 0;
                if (in_place && (d == nullptr || d == t + 16)) {
                    vif_stream(t, 16u + (d != nullptr ? qwc * 16u : 0u), 8u);
#if defined(__WIIU__)
                } else if (in_place && (r32(t + 12) >> 24 & 0x7e) == 0x50 && (r32(t + 12) & 0xffff) == qwc) {  // (a REF's data all the GIF's - the textures' -: read where it is)
                    vif_stream(t, 12u, 8u);
                    gif(d, qwc);
#endif
                } else {
                    buf_.assign(16, 0);
                    std::memcpy(buf_.data() + 8, t + 8, 8);
                    if (d != nullptr) buf_.insert(buf_.end(), d, d + static_cast<size_t>(qwc) * 16);
#if RAC1_WIIU_VIEW
                    vif_stream(buf_.data(), static_cast<uint32_t>(buf_.size()), 8u);
#else
                    vif_stream(buf_.data(), static_cast<uint32_t>(buf_.size()));
#endif
                }
#if defined(__WIIU__)
                // (a mobys' range read here - the Vendor's screens': its VU1 programs, which set TEX1 to bilinear for every textured part, are
                // not in this build: what the 2D after the range samples with set here, as they leave it)
                if (t_moby_state) {
                    regs[0x14] = regs[0x15] = 0x0000ff9000000260ull;
                    ++gen_;
                }
                bare_ = false;
#endif
                t_moby_state = false;
            });
        if (scr_prim_ >= 0) screen_picture();
#if defined(__WIIU__)
        if (saved != nullptr) uploads_.undo_end();
        uploads_.end();
#else
        if (saved != nullptr) mem.undo_end();  // (a chain that ended inside a substitute)
#endif
#if defined(__WIIU__)
        if (direct) mrp_fx_direct_end();
#endif
#if RAC1_WIIU_VIEW
        prims_end();
        frame_hash();
        in_ = nullptr;
        ctl::chain_end();
#else
        in_ = nullptr;
#endif
    }

    // vu1::StartObserver (this thread's program starts): program 7's batch in a vu7 range kept as the program finds it
    void before(vu1::Vu1& vu, uint32_t start, uint64_t hash) override;
    void after(vu1::Vu1&, uint32_t, uint64_t) override {
#if RAC1_WIIU_VIEW
        if (vu7_req_set_) vu7_host_after();
#endif
#if defined(__WIIU__)
        direct_taken_ = false;
        if (direct_cmp_.on) particles_compare();
        if (surf_cmp_.on) surface_compare();
#endif
        vu7_drop_ = false;
        if (vu1_t0_ >= 0.0) rac1::prof::detail::part_add(rac1::prof::kPartChainVu1, rac1::prof::detail::part_now() - vu1_t0_);
        vu1_t0_ = -1.0;
    }
#if defined(__WIIU__)
    bool direct_taken(const void* vu) const { return vu == &vu_ && direct_taken_; }
#endif
#if defined(__WIIU__)
    GsUploads& uploads() { return uploads_; }
#endif

private:
#if defined(__WIIU__)
    GsUploads uploads_;  // ((2026-12-26) in front of the GS's local memory)
    // ((2026-12-26) the effects' short way, wiiu_fx_direct.h) the particles' chunk of the start under way made into vertices here: true, its
    // program is not run. RAC1_WIIU_FX_PARTICLES=2 (testing): both, compared after it
    bool direct_taken_ = false;
    std::vector<FxRun> druns_;
    struct DirectCompare {
        bool on = false;
        FxEnd end;
        const FxV* v = nullptr;
        uint32_t first = 0, verts = 0;
        size_t prims = 0;  // the primitives before the program's
        uint64_t chunks = 0, checked = 0, count_bad = 0, state_bad = 0, colour_bad = 0, tex_bad = 0, end_bad = 0, out = 0, xy_bad = 0, z_bad = 0, st_bad = 0;
        double xy_max = 0.0, z_max = 0.0, st_max = 0.0;
    } direct_cmp_;
    uint64_t direct_chunks_ = 0, direct_long_ = 0;
    bool particles_direct(vu1::Vu1& vu);
    void particles_prims(const std::vector<FxRun>& runs);
    void particles_compare();
    // the same for program 7's surfaces (RAC1_WIIU_FX_SURFACES): a kept batch's, or a prim list's
    FxSurfaceView surf_view_[2];  // (a kept batch's constants last met this frame, a prim list's)
    bool surf_made_[2] = {};
    uint8_t surf_sides_[0x150] = {};
    enum { kWhyTransfer, kWhyBatch, kWhyRange, kWhyView, kWhyMips, kWhyRoom, kWhys };
    uint64_t surfaces_ = 0, surf_verts_ = 0, surf_state_ = 0, surf_kept_ = 0, surf_long_ = 0, surf_why_[kWhys] = {};
    struct SurfaceCompare {  // (RAC1_WIIU_FX_SURFACES=2: a prim list's batch, the program's own packet against it)
        bool on = false;
        const FxV* v = nullptr;
        const uint16_t* ix = nullptr;
        uint32_t count = 0, id = 0, cut = 0;
        size_t prims = 0;
        uint64_t batches = 0, skipped = 0, checked = 0, count_bad = 0, state_bad = 0, colour_bad = 0, fog_bad = 0, out = 0, xy_bad = 0, z_bad = 0, st_bad = 0;
        double xy_max = 0.0, z_max = 0.0, st_max = 0.0, fog_max = 0.0;
        gs::DrawState st;
    } surf_cmp_;
    bool surface_direct(vu1::Vu1& vu, uint32_t start);
    void surface_compare();
    void state_now(uint32_t prim0, DrawState& s) const;
    bool surface_joins(const DrawState& s, const std::shared_ptr<const TexImage>& tex, uint32_t base, uint8_t fx) const;
    void surface_run(const DrawState& s, const std::shared_ptr<const TexImage>& tex, uint32_t base, uint8_t fx, uint32_t start, bool join, uint32_t first, uint32_t count);
    // ((2026-12-27) the same for the triangles and the sprites that packets of the game's own kick in an effects' range (RAC1_WIIU_FX_KICKS)
    static constexpr uint32_t kNoVertex = 0xffffffffu;
    struct Kicks {
        uint32_t id = kNoVertex;  // the range this view is of
        bool ok = false;
        FxKickView view;
        // what the last one was drawn under, to go on with while nothing of it changes: the registers', the marks', the primitives' count
        uint32_t gen = 0, marks = 0, base = 0;
        size_t np = SIZE_MAX;
        bool fst = false, flat = false, none = false;
        double ox = 0.0, oy = 0.0, itw = 1.0, ith = 1.0;
        DrawState st;
        std::shared_ptr<const TexImage> tex;
        FxV* room = nullptr;  // the vertices taken from the frame's buffer: the next one's place, its index, how many are left
        uint32_t at = 0, left = 0;
        uint32_t made[3] = {kNoVertex, kNoVertex, kNoVertex}, rgba[3] = {};  // queue_'s, made already: their indices, the colours they have
    } kicks_;
    uint32_t gen_ = 0;  // (one more at every change of a register that is not a vertex's)
    bool kick_direct(uint64_t prim, int type);
#endif
#if RAC1_WIIU_VIEW
    // (RAC1_WIIU_VU7_HOST, shadows_vu1.h) the kept batch's request to program 7's port, taken back after its start
    Vu7HostRequest vu7_req_;
    bool vu7_req_set_ = false;
    void vu7_host_after();
#endif
    const MrpChainInput* in_ = nullptr;
    double vu1_t0_ = -1.0;  // (the profiler's part: the program's start time)
    vu1::Vu1 vu_;
    Vertex cur_;
    std::vector<Vertex> queue_;
    uint32_t tag_left_ = 0, tag_flg_ = 0, tag_nreg_ = 1, tag_reg_ = 0;
    uint64_t tag_regs_ = 0;
    bool vu_kick_ = false;
    std::vector<bool> skip_started_;
    bool sub_wide_ = false, sub_drop_ = false;
    bool sub_skip_ = false;  // (a substitute's HUD part: nothing of it drawn, MrpChainInput::keep)
#if defined(__WIIU__)
    bool bare_ = false;  // (in a moby range without its vertices: MrpChainInput::Skip::bare)
#endif
    uint8_t fx_now_ = 0;
    uint32_t fx_id_ = 0;
    bool layer_now_ = false;
    uint8_t hud_now_ = 0;
    bool proj_now_ = false;
    bool vu7_now_ = false;
    uint32_t vu7_tag_ = 0;
    bool vu7_drop_ = false;
    bool kicks_dropped_ = false;  // a program outside the ranges runs: its kicks read for the GS registers only
    long scr_prim_ = -1;
#if RAC1_WIIU_VIEW
    // ((2026-10-31) the primitives without an allocation each: frame.prims' elements made again from one reading to the next (their
    // vertices' vectors keep their memory), those past the reading's count kept aside, not freed)
    size_t np_ = 0;
    std::vector<Primitive> spare_;
    Primitive& new_prim() {
        auto& v = frame.prims;
        if (np_ == v.size()) {
            if (spare_.empty()) {
                v.emplace_back();
                ++np_;
                return v.back();
            }
            v.push_back(std::move(spare_.back()));
            spare_.pop_back();
        }
        Primitive& p = v[np_++];
        std::vector<Vertex> keep = std::move(p.v);
        p = Primitive{};
        keep.clear();
        p.v = std::move(keep);
        return p;
    }
    void prims_end() {
        auto& v = frame.prims;
        for (size_t i = np_; i < v.size(); ++i) spare_.push_back(std::move(v[i]));
        v.resize(np_);
    }
    static bool pool_on() {
        static const bool on = [] {
            const char* e = std::getenv("RAC1_MRP_CHAIN_POOL");
            return e == nullptr || std::atoi(e) != 0;
        }();
        return on;
    }
    void frame_hash();
    uint64_t readings_ = 0, vu7_kicks_ = 0;
    std::chrono::steady_clock::time_point t_read0_;
    bool kicked_done_ = false;  // (vu7_kick: the kept batch's ADC flags already taken)
    bool vu7_kick(const uint8_t* d, uint32_t qwc);
#endif

    // the tag at `addr` in a HUD part (MrpChainInput::keep) of the real chain (sb 0) or of substitute sb - 1
    bool keep_at(uint32_t addr, uint8_t sb) const {
        const MrpChainInput& in = *in_;
        if (in.keep.empty()) return false;
        auto it = std::upper_bound(in.keep.begin(), in.keep.end(), std::make_pair(sb, addr), [](const std::pair<uint8_t, uint32_t>& k, const MrpChainInput::Keep& r) {
            return k.first != r.sub ? k.first < r.sub : k.second < r.first;
        });
        return it != in.keep.begin() && std::prev(it)->sub == sb && addr >= std::prev(it)->first && addr <= std::prev(it)->last;
    }
    // the ranges the tag at `addr` is in (`sb`: the substitute's index + 1, 0 the real chain)
    void marks(uint32_t addr, uint8_t sb, bool in_sub) {
        const MrpChainInput& in = *in_;
        fx_now_ = 0;
        fx_id_ = 0;
        if (!in.fx.empty()) {
            auto it = std::upper_bound(in.fx.begin(), in.fx.end(), std::make_pair(sb, addr), [](const std::pair<uint8_t, uint32_t>& k, const MrpChainInput::Fx& r) {
                return k.first != r.sub ? k.first < r.sub : k.second < r.first;
            });
            if (it != in.fx.begin()) {
                --it;
                if (it->sub == sb && addr >= it->first && addr <= it->last) {
                    fx_now_ = it->kind;
                    fx_id_ = it->id;
                }
            }
        }
#if RAC1_WIIU_VIEW
        if (fx_now_ != 0 && frame.fx_mark == SIZE_MAX) frame.fx_mark = np_;
#else
        if (fx_now_ != 0 && frame.fx_mark == SIZE_MAX) frame.fx_mark = frame.prims.size();
#endif
        layer_now_ = false;
        if (!in.layers.empty() && !in_sub) {
            auto it = std::upper_bound(in.layers.begin(), in.layers.end(), addr, [](uint32_t a, const std::pair<uint32_t, uint32_t>& r) { return a < r.first; });
            layer_now_ = it != in.layers.begin() && addr <= std::prev(it)->second;
        }
        vu7_now_ = false;
        if (!in.vu7.empty()) {
            auto it = std::upper_bound(in.vu7.begin(), in.vu7.end(), std::make_pair(sb, addr), [](const std::pair<uint8_t, uint32_t>& k, const MrpChainInput::Vu7& r) {
                return k.first != r.sub ? k.first < r.sub : k.second < r.first;
            });
            if (it != in.vu7.begin()) {
                --it;
                vu7_now_ = it->sub == sb && addr >= it->first && addr <= it->last;
                vu7_tag_ = it->tag;
            }
        }
        hud_now_ = 0;
        if (!in.hud.empty()) {
            auto it = std::upper_bound(in.hud.begin(), in.hud.end(), std::make_pair(sb, addr), [](const std::pair<uint8_t, uint32_t>& k, const MrpChainInput::Hud& r) {
                return k.first != r.sub ? k.first < r.sub : k.second < r.first;
            });
            if (it != in.hud.begin() && std::prev(it)->sub == sb && addr <= std::prev(it)->last) hud_now_ = std::prev(it)->side;
        }
        proj_now_ = false;
        if (!in.proj.empty()) {
            auto it = std::upper_bound(in.proj.begin(), in.proj.end(), std::make_pair(sb, addr), [](const std::pair<uint8_t, uint32_t>& k, const MrpChainInput::Proj& r) {
                return k.first != r.sub ? k.first < r.sub : k.second < r.first;
            });
            proj_now_ = it != in.proj.begin() && std::prev(it)->sub == sb && addr <= std::prev(it)->last;
        }
    }

    std::vector<uint8_t> buf_;
    void vif_stream(const uint8_t* p, uint32_t n, uint32_t i = 0);  // (from byte i)
#if defined(__WIIU__)
    void vif_bare(const uint8_t* p, uint32_t n, uint32_t i);
#endif
    void gif(const uint8_t* p, uint32_t qwc);
    void packed(const uint8_t* q, uint32_t reg);
    void write_reg(uint32_t reg, uint64_t v);
    void vertex_kick(const Vertex& vin, bool draw);
    void screen_transfer(uint32_t dbp);
    void screen_picture();
    void mscal(uint32_t code);
};

#if defined(__WIIU__)
// orig: (host) ((2026-12-27) the Wii U) a tag of a moby range whose vertices the game did not write (MrpChainInput::Skip::bare: the Vendor's
// screens): its GIF packets read, its programs' starts only their double buffer's flips - they are not in this build -, its UNPACKs' data
// passed over. What is left of the last quadword after a packet's data is padding the skinning would have written, the buffer's older
// bytes here, not codes (as mrp_scene.cpp decode_chain_to reads it): taken for codes, one now and then started a program on whatever the
// VU's memory held, and the GIF tag it kicked took the rest of the frame's 2D for its own data - the screens without their texts, for a frame
void Reader::vif_bare(const uint8_t* p, uint32_t n, uint32_t i) {
    bool took = false;
    while (i + 4 <= n && !(took && n - i < 16)) {
        const uint32_t code = r32(p + i);
        i += 4;
        const uint32_t cmd = (code >> 24) & 0x7f, imm = code & 0xffff;
        if (cmd == 0x50 || cmd == 0x51) {
            const uint32_t q = imm == 0 ? 65536 : imm;
            i = (i + 15) & ~15u;
            const uint32_t take = std::min(q * 16, n - std::min(n, i));
            gif(p + i, take / 16);
            i += q * 16;
            took = true;
        } else if (cmd == 0x14 || cmd == 0x15 || cmd == 0x17) {
            vu1::flip_buffers(vu_, cmd == 0x17 ? vu_.next_pc : imm);
            if (cmd != 0x17) vu_.next_pc = imm;
            ++frame.flips;
        } else if (const uint32_t nb = vu1::vif_data_bytes(vu_, code); nb != 0) {
            i += nb;
            took = true;
        } else if (cmd == 0x01) {  // (STCYCL: the UNPACKs' sizes)
            vu1::vif1_command(vu_, code, p + i, nullptr);
        }
    }
}

#endif
// orig: (host)
void Reader::vif_stream(const uint8_t* p, uint32_t n, uint32_t i) {
#if defined(__WIIU__)
    if (__builtin_expect(bare_, 0)) {
        vif_bare(p, n, i);
        return;
    }
#endif
    while (i + 4 <= n) {
        const uint32_t code = r32(p + i);
        i += 4;
        const uint32_t cmd = (code >> 24) & 0x7f, imm = code & 0xffff;
        if (cmd == 0x50 || cmd == 0x51) {  // DIRECT / DIRECTHL: GIF data (path 2)
            const uint32_t q = imm == 0 ? 65536 : imm;
            i = (i + 15) & ~15u;
            const uint32_t take = std::min(q * 16, n - std::min(n, i));
            gif(p + i, take / 16);
            i += q * 16;
        } else {  // the VU1 side: cycle, masks, UNPACK, MPG, the double buffer, program starts
            const uint32_t nb = vu1::vif_data_bytes(vu_, code);
            if (nb == 0 || i + nb <= n) {
                if (cmd == 0x14 || cmd == 0x15 || cmd == 0x17) mscal(code);
                else vu1::vif1_command(vu_, code, p + i, nullptr);
            }
            i += nb;
        }
        // NOP, MSKPATH3, MARK, FLUSH*: nothing to do
    }
}

// A program start (MSCAL / MSCALF / MSCNT): run as the GS replica runs it (the host's hook first: the MRP's mobys' programs are not
// run, vu1::g_start_hook, except in the Vendor's moby ranges: mrp_chain_reading_moby_state), so that the VU1's state - its
// registers, its clip flags, which the next program reads - is the same; its kicks kept only inside the effects' and program 7's
// ranges (not in a real range a substitute stood in for: its 3D is the substitute's), elsewhere read for the GS registers they set
// and dropped (the moby programs' at the boot's title, whose logo draws with the state their last kick left; the Vendor's, whose
// panels draw with it).
// orig: (host)
void Reader::mscal(uint32_t code) {
    const bool range = (fx_now_ != 0 || vu7_now_) && !sub_drop_ && !sub_skip_;
    kicks_dropped_ = !range;
    ++frame.program_runs;
#if RAC1_WIIU_VIEW
    const uint64_t t0 = ctl::now();  // ((2026-10-30) the Wii U's timing: the run's time by program, its kicks apart)
    {
        const ctl::CatScope cs(range ? ctl::kCatVuRange : ctl::kCatVuOther);
        vu1::vif1_command(vu_, code, nullptr, [this](const uint8_t* d, uint32_t q) {
            const ctl::CatScope ck(ctl::kCatKick);
            vu_kick_ = true;
            if (!(vu7_drop_ && vu7_kick(d, q))) gif(d, q);
            vu_kick_ = false;
        });
    }
    ctl::prog_note(vu1::g_last_start, range, ctl::now() - t0);
    kicks_dropped_ = false;
}

// (2026-10-31) A kick of program 7's kept batch (vu7_drop_: the MRP draws the batch from its input, the kick is read for the strip's ADC
// flags and the GS state it leaves): the strip's packet - one PACKED tag ST, RGBAQ, XYZF2, EOP - read without making its vertices:
// every vertex's flag (XYZF2's ADC bit, as vertex_kick takes it), then its last vertices through gif() as before (the registers, the
// current vertex, the primitive's queue they leave: a strip keeps its last two, a list its last n mod 3), their flags not taken again.
// The same state as gif() over the whole packet. Anything else (another tag, a GIF transfer in progress): false, gif() reads it.
// RAC1_MRP_VU7_KICK=0: gif() always.
// orig: (host)
bool Reader::vu7_kick(const uint8_t* d, uint32_t qwc) {
    static const bool on = [] {
        const char* e = std::getenv("RAC1_MRP_VU7_KICK");
        return e == nullptr || std::atoi(e) != 0;
    }();
    if (!on || tag_left_ != 0 || qwc < 1 || frame.vu7_batches.empty()) return false;
    const uint64_t lo = r64(d), hi = r64(d + 8);
    const uint32_t n = field(lo, 0, 15);
    const bool pre = field(lo, 46, 1) != 0;
    if (field(lo, 15, 1) == 0 || field(lo, 58, 2) != 0 || field(lo, 60, 4) != 3 || (hi & 0xfff) != 0x412 || n == 0 || qwc != 1 + 3 * n) return false;
    const uint32_t type = pre ? field(lo, 47, 3) : field(regs[0x00], 0, 3);
    if ((type != 3 && type != 4) || (type == 3 && !pre && !queue_.empty())) return false;
    if (pre) write_reg(0x00, field(lo, 47, 11));
    std::vector<uint8_t>& kicked = frame.vu7_batches.back().kicked;
    const size_t at = kicked.size();
    kicked.resize(at + n);
    for (uint32_t k = 0; k < n; ++k) kicked[at + k] = ((r32(d + 16 * (3 + 3 * k) + 12) >> 15) & 1) != 0 ? 0 : 1;
    // the last vertices as gif() reads them (the tag's state as it leaves it)
    tag_flg_ = 0;
    tag_nreg_ = 3;
    tag_regs_ = hi;
    tag_reg_ = 0;
    const uint32_t last = type == 4 ? std::min(n, 2u) : n % 3;
    kicked_done_ = true;
    for (uint32_t k = n - last; k < n; ++k)
        for (uint32_t r = 0; r < 3; ++r) packed(d + 16 * (1 + 3 * k + r), field(hi, static_cast<int>(4 * r), 4));
    kicked_done_ = false;
    ++vu7_kicks_;
    ctl::vu7_kick_note(n);
    return true;
#else
    vu1::vif1_command(vu_, code, nullptr, [this](const uint8_t* d, uint32_t q) {
        vu_kick_ = true;
        gif(d, q);
        vu_kick_ = false;
    });
    kicks_dropped_ = false;
#endif
}

// GIF data, a quadword at a time: a tag and its data may arrive in separate transfers (an IMAGE tag in a CNT, its pixels in the
// next REF), so the tag in progress is kept.
// orig: (host)
void Reader::gif(const uint8_t* p, uint32_t qwc) {
    for (uint32_t i = 0; i < qwc; ++i) {
        const uint8_t* q = p + i * 16;
        if (tag_left_ == 0) {
            const uint64_t lo = r64(q), hi = r64(q + 8);
            const uint32_t nloop = field(lo, 0, 15);
            tag_flg_ = field(lo, 58, 2);
            tag_nreg_ = field(lo, 60, 4);
            if (tag_nreg_ == 0) tag_nreg_ = 16;
            tag_regs_ = hi;
            tag_reg_ = 0;
            if (tag_flg_ == 0 && field(lo, 46, 1)) write_reg(0x00, field(lo, 47, 11));
            // the data's size: PACKED nloop x nreg quadwords, REGLIST nloop x nreg double words, IMAGE nloop quadwords
            tag_left_ = tag_flg_ == 0 ? nloop * tag_nreg_ : tag_flg_ == 1 ? nloop * tag_nreg_ : nloop;
            continue;
        }
        if (tag_flg_ == 0) {
            packed(q, field(tag_regs_, static_cast<int>(4 * tag_reg_), 4));
            tag_reg_ = (tag_reg_ + 1) % tag_nreg_;
            --tag_left_;
        } else if (tag_flg_ == 1) {
            for (int h = 0; h < 2 && tag_left_ != 0; ++h) {
                const uint32_t d = field(tag_regs_, static_cast<int>(4 * tag_reg_), 4);
                if (d != 0xe && d != 0xf) write_reg(d, r64(q + 8 * h));
                tag_reg_ = (tag_reg_ + 1) % tag_nreg_;
                --tag_left_;
            }
        } else {
            const uint32_t take = std::min(tag_left_, qwc - i);
#if RAC1_WIIU_VIEW
            const ctl::CatScope cs(ctl::kCatXfer);
#endif
            const rac1::prof::PartTimer part(rac1::prof::kPartChainUploads);
#if defined(__WIIU__)
            uploads_.transfer_data(regs[0x50], regs[0x51], regs[0x52], q, take * 16);
#else
            gs::local_memory().transfer_data(regs[0x50], regs[0x51], regs[0x52], q, take * 16);
#endif
            tag_left_ -= take;
            i += take - 1;
        }
    }
}

// orig: (host)
void Reader::packed(const uint8_t* q, uint32_t d) {
    const uint32_t w0 = r32(q), w1 = r32(q + 4), w2 = r32(q + 8), w3 = r32(q + 12);
    switch (d) {
    case 0x0: write_reg(0x00, w0 & 0x7ff); break;
    case 0x1:
        cur_.r = w0 & 0xff; cur_.g = w1 & 0xff; cur_.b = w2 & 0xff; cur_.a = w3 & 0xff;
        regs[0x01] = (w0 & 0xff) | ((w1 & 0xff) << 8) | ((w2 & 0xff) << 16) | (static_cast<uint64_t>(w3 & 0xff) << 24);
        break;
    case 0x2: cur_.s = f32(w0); cur_.t = f32(w1); cur_.q = f32(w2); break;
    case 0x3: cur_.u = (w0 & 0x3fff) / 16.0f; cur_.v = (w1 & 0x3fff) / 16.0f; break;
    case 0x4: case 0xc: {
        Vertex k = cur_;
        k.x = static_cast<float>(w0 & 0xffff); k.y = static_cast<float>(w1 & 0xffff); k.z = (w2 >> 4) & 0xffffff; k.fog = (w3 >> 4) & 0xff;
        vertex_kick(k, d == 0x4 && !((w3 >> 15) & 1));
        break;
    }
    case 0x5: case 0xd: {
        Vertex k = cur_;
        k.x = static_cast<float>(w0 & 0xffff); k.y = static_cast<float>(w1 & 0xffff); k.z = w2;
        vertex_kick(k, d == 0x5 && !((w3 >> 15) & 1));
        break;
    }
    case 0xa: cur_.fog = (w3 >> 4) & 0xff; break;
#if RAC1_WIIU_VIEW
    case 0xe: write_reg(byte_at(q, 8), r64(q)); break;
#else
    case 0xe: write_reg(q[8], r64(q)); break;
#endif
    case 0xf: break;
    default: write_reg(d, r64(q)); break;  // TEX0 / CLAMP: the register's own layout
    }
}

// orig: (host)
void Reader::write_reg(uint32_t reg, uint64_t v) {
    reg &= 0x7f;
#if defined(__WIIU__)
    if (constexpr uint32_t kVertexRegs = 0x343eu; (reg > 0x1f || (kVertexRegs >> reg & 1u) == 0) && regs[reg] != v) ++gen_;  // (RGBAQ .. XYZ2, FOG, XYZF3, XYZ3)
#endif
    regs[reg] = v;
    switch (reg) {
    case 0x00: queue_.clear(); break;  // PRIM
    case 0x01:
        cur_.r = field(v, 0, 8); cur_.g = field(v, 8, 8); cur_.b = field(v, 16, 8); cur_.a = field(v, 24, 8);
        cur_.q = f32(field(v, 32, 32));
        break;
    case 0x02: cur_.s = f32(field(v, 0, 32)); cur_.t = f32(field(v, 32, 32)); break;
    case 0x03: cur_.u = field(v, 0, 14) / 16.0f; cur_.v = field(v, 16, 14) / 16.0f; break;
    case 0x0a: cur_.fog = field(v, 56, 8); break;
    case 0x04: case 0x0c: {  // XYZF2 / XYZF3
        Vertex k = cur_;
        k.x = static_cast<float>(field(v, 0, 16)); k.y = static_cast<float>(field(v, 16, 16)); k.z = field(v, 32, 24); k.fog = field(v, 56, 8);
        vertex_kick(k, reg == 0x04);
        break;
    }
    case 0x05: case 0x0d: {  // XYZ2 / XYZ3
        Vertex k = cur_;
        k.x = static_cast<float>(field(v, 0, 16)); k.y = static_cast<float>(field(v, 16, 16)); k.z = field(v, 32, 32);
        vertex_kick(k, reg == 0x05);
        break;
    }
    case 0x53:  // TRXDIR: host -> local
        if (field(v, 0, 2) == 0) {
#if RAC1_WIIU_VIEW
            const ctl::CatScope cs(ctl::kCatXfer);
#if defined(__WIIU__)
            ++gen_;  // (a texture may be another from here)
            uploads_.transfer_start();
#else
            gs::local_memory().transfer_start();
#endif
            if (in_->scr_bw != 0) screen_transfer(field(regs[0x50], 32, 14));
        } else {
            const ctl::CatScope cs(ctl::kCatXfer);
#else
            gs::local_memory().transfer_start();
            if (in_->scr_bw != 0) screen_transfer(field(regs[0x50], 32, 14));
        } else {
#endif
#if defined(__WIIU__)
            uploads_.transfer_stop();
#else
            gs::local_memory().transfer_stop();
#endif
        }
        break;
    default: break;
    }
}

// orig: (host)
void Reader::vertex_kick(const Vertex& vin, bool draw) {
#if RAC1_WIIU_VIEW
    if (vu7_drop_ && vu_kick_ && !kicked_done_ && !frame.vu7_batches.empty()) {  // (a kept batch's strip as the program kicked it: its ADC flags)
#else
    if (vu7_drop_ && vu_kick_ && !frame.vu7_batches.empty()) {  // (a kept batch's strip as the program kicked it: its ADC flags)
#endif
        const uint32_t t = field(regs[0x00], 0, 3);
        if (t == 3 || t == 4) frame.vu7_batches.back().kicked.push_back(draw ? 1 : 0);
    }
    const uint64_t prim = field(regs[0x1a], 0, 1) ? regs[0x00] : (regs[0x1b] & ~7ull) | (regs[0x00] & 7);
    const int ctx = field(prim, 9, 1);
    const uint64_t off = regs[0x18 + ctx];
    Vertex v = vin;
    v.x = (v.x - static_cast<float>(field(off, 0, 16))) / 16.0f;
    v.y = (v.y - static_cast<float>(field(off, 32, 16))) / 16.0f;
    queue_.push_back(v);
#if defined(__WIIU__)
    if (queue_.size() <= 3) kicks_.made[queue_.size() - 1] = kNoVertex;
#endif
    const int type = field(regs[0x00], 0, 3);
    int need = 0, assembled = 0;
    switch (type) {
    case 0: need = 1; assembled = 0; break;
    case 1: case 2: need = 2; assembled = 1; break;
    case 3: case 4: case 5: need = 3; assembled = 3; break;
    case 6: need = 2; assembled = 6; break;
    default: queue_.clear(); return;
    }
    if (static_cast<int>(queue_.size()) < need) return;
    // kept: not a kick of program 7's kept batch (the MRP draws the batch from its input), not a kick of a program run only for
    // its GS state, not an effect of a real range a substitute stood in for (the substitute's are drawn)
    const bool keep = draw && type != 0 && !(vu_kick_ && (vu7_drop_ || kicks_dropped_)) && !(sub_drop_ && fx_now_ != 0) && !sub_skip_;
    if (draw && type != 0 && vu_kick_ && kicks_dropped_) ++frame.dropped_3d;
#if defined(__WIIU__)
    if (keep && !(fx_now_ != 0 && kick_direct(prim, type))) {
#else
    if (keep) {
#endif
        if (scr_prim_ >= 0) screen_picture();  // (the frame's picture put back before this primitive)
#if RAC1_WIIU_VIEW
        Primitive& p = new_prim();
#else
        Primitive p;
#endif
        p.type = assembled;
        DrawState& s = p.st;
        s.prim = prim;
        s.tex0 = regs[0x06 + ctx];
        s.clamp = regs[0x08 + ctx];
        s.tex1 = regs[0x14 + ctx];
        s.miptbp1 = regs[0x34 + ctx];
        s.alpha = regs[0x42 + ctx];
        s.test = regs[0x47 + ctx];
        s.scissor = regs[0x40 + ctx];
        s.fba = regs[0x4a + ctx];
        s.frame = regs[0x4c + ctx];
        s.zbuf = regs[0x4e + ctx];
        s.texa = regs[0x3b];
        s.colclamp = regs[0x46];
        s.pabe = regs[0x49];
        s.fogcol = regs[0x3d];
        s.dthe = regs[0x45];
        s.xyoffset = off;
        p.v.assign(queue_.end() - need, queue_.end());
        if (field(prim, 4, 1) != 0) {
#if defined(__WIIU__)
            GsUploads& mem = uploads_;
#else
            gs::LocalMemory& mem = gs::local_memory();
#endif
            // mipmapping (TEX1 MXL > 0, MMIN *_MIPMAP_*): the levels the primitive's vertices span (LCM 0: log2(1 / |Q|) << L + K;
            // LCM 1: K), rounded, clamped to MXL; level n's base / width from MIPTBP1, its size halved n times
            const uint32_t mxl = std::min(field(s.tex1, 2, 3), 3u);
            if (mxl != 0 && !field(prim, 8, 1) && field(s.tex1, 6, 3) >= 2) {
                const float k = static_cast<float>(static_cast<int32_t>(field(s.tex1, 32, 12) << 20) >> 20) / 16.0f;
                auto level_of = [&](float q) {
                    if (std::isnan(q)) return 0;
                    const float lod = field(s.tex1, 0, 1) != 0 ? k : std::log2(1.0f / std::max(std::fabs(q), 1e-20f)) * static_cast<float>(1u << field(s.tex1, 19, 2)) + k;
                    if (std::isnan(lod) || lod <= 0.0f) return 0;
                    return std::min(static_cast<int>(std::floor(lod + 0.5f)), static_cast<int>(mxl));
                };
                int lo = 3, hi = 0;
                for (auto it = queue_.end() - need; it != queue_.end(); ++it) {
                    lo = std::min(lo, level_of(it->q));
                    hi = std::max(hi, level_of(it->q));
                }
                lo = std::clamp(lo, 0, static_cast<int>(mxl));
                hi = std::clamp(hi, lo, static_cast<int>(mxl));
                auto level_tex0 = [&](int level) -> uint64_t {
                    if (level == 0) return s.tex0;
                    const uint32_t lv = static_cast<uint32_t>(level - 1);
                    const uint64_t tbp = field(s.miptbp1, static_cast<int>(20 * lv), 14), tbw = field(s.miptbp1, static_cast<int>(20 * lv + 14), 6);
                    const uint64_t tw = field(s.tex0, 26, 4), th = field(s.tex0, 30, 4);
                    const uint64_t ntw = tw > lv + 1 ? tw - lv - 1 : 0, nth = th > lv + 1 ? th - lv - 1 : 0;
                    return (s.tex0 & ~((0x3fffull) | (0x3full << 14) | (0xfull << 26) | (0xfull << 30))) | tbp | (tbw << 14) | (ntw << 26) | (nth << 30);
                };
                p.mip_lo = lo;
                p.mip_n = hi - lo;
                for (int l = lo + 1; l <= hi; ++l) {
                    const int idx = l - lo - 1;
                    if (idx >= 0 && idx < 3) {
                        p.mip_tex0[idx] = level_tex0(l);
#if RAC1_WIIU_VIEW
                        const ctl::CatScope cs(ctl::kCatTex);
#endif
                        p.mip_tex[idx] = mem.texture_at_kick(p.mip_tex0[idx], s.texa);
                    }
                }
                s.tex0 = level_tex0(lo);
            }
#if RAC1_WIIU_VIEW
            const ctl::CatScope cs(ctl::kCatTex);
#endif
            p.tex = mem.texture_at_kick(s.tex0, s.texa);
            rac::packs::draw(p);
        }
        if (!field(prim, 3, 1))  // flat: the last vertex's colour
            for (Vertex& w : p.v) { w.r = p.v.back().r; w.g = p.v.back().g; w.b = p.v.back().b; w.a = p.v.back().a; }
        p.vu = vu_kick_;
        p.vu_start = vu_kick_ ? vu1::g_last_start : 0;
        p.sub = sub_wide_ ? 1 : sub_drop_ ? 2 : 0;
        p.wide = sub_wide_;
        p.fx = fx_now_;
        p.fx_id = fx_id_;
        p.layer = layer_now_;
        p.hud = hud_now_;
        p.proj = proj_now_;
#if RAC1_WIIU_VIEW
#else
        frame.prims.push_back(std::move(p));
#endif
    }
    switch (type) {
    case 2: queue_.erase(queue_.begin(), queue_.end() - 1); break;
#if defined(__WIIU__)
    case 4:
        queue_.erase(queue_.begin());
        for (int i = 0; i < 2; ++i) kicks_.made[i] = kicks_.made[i + 1], kicks_.rgba[i] = kicks_.rgba[i + 1];
        break;
    case 5:
        queue_.erase(queue_.begin() + 1);
        kicks_.made[1] = kicks_.made[2], kicks_.rgba[1] = kicks_.rgba[2];
        break;
#else
    case 4: queue_.erase(queue_.begin()); break;
    case 5: queue_.erase(queue_.begin() + 1); break;
#endif
    default: queue_.clear(); break;
    }
}

// an IMAGE transfer into the frame (MrpChainInput::scr_*): a type-7 primitive, its picture read once the transfers in a row are done
// orig: (host)
void Reader::screen_transfer(uint32_t dbp) {
    const MrpChainInput& in = *in_;
    const uint32_t blocks = in.scr_bw * 64 * in.scr_h * 4 / 256;
    if (dbp < in.scr_bp || dbp >= in.scr_bp + blocks || scr_prim_ >= 0) return;
#if RAC1_WIIU_VIEW
    scr_prim_ = static_cast<long>(np_);
    Primitive& p = new_prim();
#else
    Primitive p;
#endif
    p.type = 7;
    p.v.resize(2);
    p.v[1].x = static_cast<float>(in.scr_bw * 64);
    p.v[1].y = static_cast<float>(in.scr_h);
    p.st.frame = (in.scr_bp / 32) | (static_cast<uint64_t>(in.scr_bw) << 16);
#if RAC1_WIIU_VIEW
#else
    scr_prim_ = static_cast<long>(frame.prims.size());
    frame.prims.push_back(std::move(p));
#endif
}

// orig: (host)
void Reader::screen_picture() {
    const MrpChainInput& in = *in_;
#if RAC1_WIIU_VIEW
    const ctl::CatScope cs(ctl::kCatTex);
#endif
#if defined(__WIIU__)
    // (the picture is the port's own copy of the frame shown, wiiu_gfx.cpp: the local memory's not read, only its place in the 2D kept -
    // but for the credits' slides, MrpChainInput::scr_read)
    static const std::shared_ptr<const gs::TexImage> its_place = std::make_shared<gs::TexImage>();
    frame.prims[static_cast<size_t>(scr_prim_)].tex =
        in.scr_read ? uploads_.picture_ct32(in.scr_bp, in.scr_bw, in.scr_bw * 64, in.scr_h) : its_place;
#else
    frame.prims[static_cast<size_t>(scr_prim_)].tex = gs::local_memory().picture_ct32(in.scr_bp, in.scr_bw, in.scr_bw * 64, in.scr_h);
#endif
    scr_prim_ = -1;
}

// Before a program start on the reader's VU1: a batch of program 7 in a vu7 range kept as the program finds it (its GIF tag, then
// per vertex ST, RGBA, XYZ at XTOP; the constants the start-up loaded: vf18..vf21, vf30, vf31.w, vf7), with the GS state its kick
// would have, and its place in the primitives' order (a type-9 primitive)
// orig: (host)
void Reader::before(vu1::Vu1& vu, uint32_t start, uint64_t hash) {
    vu1_t0_ = rac1::prof::on() ? rac1::prof::detail::part_now() : -1.0;  // (the profiler's part: the VU1 programs)
#if defined(__WIIU__)
    if (start == 0x14 && hash == 0x901435981696d0d3ull) {  // (the particle program: particles_vu1.cpp)
        direct_taken_ = particles_direct(vu);
        return;
    }
    if ((start == 0xc || start == 0xe) && hash == kMrpVu7Hash && surface_direct(vu, start)) {  // (program 7: shadows_vu1.cpp)
        direct_taken_ = true;
        return;
    }
#endif
    const MrpChainInput& in = *in_;
    if (!vu7_now_ || sub_drop_ || hash != in.vu7_hash || in.vu7_kind == 0 || (start != 0xc && start != 0xe)) return;
    const VUState& st = vu.st;
    auto q = [&st](uint32_t a) { return &st.mem[(a & 0x3ffu) << 4]; };
    const uint32_t x = st.xtop;
#if RAC1_WIIU_VIEW
    const uint64_t tag = r64(q(x));
#else
    uint64_t tag;
    std::memcpy(&tag, q(x), 8);
#endif
    const uint32_t n = static_cast<uint32_t>(tag & 0x7fff);
    if (n < 3 || n > 0x150) return;  // (a batch holds at most (0x1d2 - 1) / 3 vertices)
    Vu7Batch b;
    // the GS state a kick under a GIF tag `t` would have now (its PRIM when PRE, the context's registers)
    auto state_of = [this](uint64_t t, DrawState& s, std::shared_ptr<const TexImage>& tex, bool* mip) {
        const uint64_t prim0 = field(t, 46, 1) != 0 ? field(t, 47, 11) : regs[0x00];
        const uint64_t prim = field(regs[0x1a], 0, 1) ? prim0 : (regs[0x1b] & ~7ull) | (prim0 & 7);
        const int ctx = field(prim, 9, 1);
        s.prim = prim;
        s.tex0 = regs[0x06 + ctx];
        s.clamp = regs[0x08 + ctx];
        s.tex1 = regs[0x14 + ctx];
        s.miptbp1 = regs[0x34 + ctx];
        s.alpha = regs[0x42 + ctx];
        s.test = regs[0x47 + ctx];
        s.scissor = regs[0x40 + ctx];
        s.fba = regs[0x4a + ctx];
        s.frame = regs[0x4c + ctx];
        s.zbuf = regs[0x4e + ctx];
        s.texa = regs[0x3b];
        s.colclamp = regs[0x46];
        s.pabe = regs[0x49];
        s.fogcol = regs[0x3d];
        s.dthe = regs[0x45];
        s.xyoffset = regs[0x18 + ctx];
        if (field(prim, 4, 1) != 0) {
#if RAC1_WIIU_VIEW
            const ctl::CatScope cs(ctl::kCatTex);
#endif
#if defined(__WIIU__)
            tex = uploads_.texture_at_kick(s.tex0, s.texa);
#else
            tex = gs::local_memory().texture_at_kick(s.tex0, s.texa);
#endif
            if (mip != nullptr) *mip = std::min(field(s.tex1, 2, 3), 3u) != 0 && field(s.tex1, 6, 3) >= 2;
        }
    };
    state_of(tag, b.st, b.tex, &b.mip);
    if (start == 0xe) {
#if RAC1_WIIU_VIEW
        const uint64_t ft = r64(reinterpret_cast<const uint8_t*>(&st.vf[31].u[0]));
#else
        uint64_t ft;
        std::memcpy(&ft, &st.vf[31].u[0], 8);
#endif
        state_of(ft, b.st_fan, b.tex_fan, nullptr);
    }
    const DrawState& s = b.st;
    for (int c = 0; c < 4; ++c)
        for (int l = 0; l < 4; ++l) b.m[4 * c + l] = st.vf[static_cast<size_t>(18 + c)].f[l];
    for (int c = 0; c < 4; ++c)
        for (int l = 0; l < 4; ++l) b.clip[4 * c + l] = st.vf[static_cast<size_t>(22 + c)].f[l];
    for (int l = 0; l < 4; ++l) b.off[l] = st.vf[30].f[l];
    b.k = st.vf[31].f[3];
    b.fog[0] = st.vf[7].f[0];
    b.fog[1] = st.vf[7].f[1];
    b.first = static_cast<uint32_t>(frame.vu7_verts.size());
    b.n = n;
    b.start = start;
    b.tag = vu7_tag_;
    b.sub = sub_wide_ ? 1 : 0;
    for (uint32_t i = 0; i < n; ++i) {
        Vu7Vertex v;
        float f[4];
        uint32_t u[4];
        std::memcpy(f, q(x + 1 + 3 * i), 16);
        v.st[0] = f[0];
        v.st[1] = f[1];
        v.st[2] = f[2];
        std::memcpy(u, q(x + 2 + 3 * i), 16);
        for (int l = 0; l < 4; ++l) v.rgba[l] = static_cast<uint8_t>(u[l]);
        std::memcpy(f, q(x + 3 + 3 * i), 16);
        v.xyz[0] = f[0];
        v.xyz[1] = f[1];
        v.xyz[2] = f[2];
        frame.vu7_verts.push_back(v);
    }
    if (scr_prim_ >= 0) screen_picture();
#if RAC1_WIIU_VIEW
    Primitive& p = new_prim();  // (its place in the primitives' order)
#else
    Primitive p;  // (its place in the primitives' order)
#endif
    p.type = 9;
    p.st = s;
    p.fx = in.vu7_kind;
    p.fx_id = static_cast<uint32_t>(frame.vu7_batches.size());
    p.sub = b.sub;
    p.wide = sub_wide_;
    p.vu = true;
    p.vu_start = start;
#if RAC1_WIIU_VIEW
    frame.vu7_batches.push_back(std::move(b));
    vu7_drop_ = true;
#if RAC1_WIIU_VIEW
    // (RAC1_WIIU_VU7_HOST: 0 off, 1 - the default since 2026-12-26: Aridia's effects 9.9 -> 4.2 ms of the reader's a frame on the console,
    // Blarg's and Novalis' as before, mode 2 without a difference - the flags on the host and the program on the last three vertices, 2 both
    // and compared: shadows_vu1.h)
    static const int host_mode = [] {
        const char* e = std::getenv("RAC1_WIIU_VU7_HOST");
        return e != nullptr ? std::atoi(e) : 1;
    }();
    if (host_mode != 0) {
        vu7_req_.mode = host_mode;
        vu7_req_.done = vu7_req_.replaced = false;
        vu7_req_.flags.clear();
        shadows_vu1_host_request(&vu7_req_);
        vu7_req_set_ = true;
    }
#endif
}

#if RAC1_WIIU_VIEW
// orig: (host) the request's outcome: mode 1, the host's flags become the batch's (the program ran on its last vertices, whose
// own flags are compared with the host's last two); mode 2, the host's against the whole program's. A line every 2,000 batches (100 on the PC).
void Reader::vu7_host_after() {
    vu7_req_set_ = false;
    shadows_vu1_host_request(nullptr);
    static uint64_t batches = 0, taken = 0, replaced = 0, sized = 0, first_diff = 0, diff = 0, diff_flags = 0;
    ++batches;
    if (vu7_req_.done && !frame.vu7_batches.empty()) {
        ++taken;
        std::vector<uint8_t>& kicked = frame.vu7_batches.back().kicked;
        const std::vector<uint8_t>& h = vu7_req_.flags;
        if (vu7_req_.replaced) {
            ++replaced;
            const size_t t = vu7_req_.tail;
            if (kicked.size() != t || h.size() < t) {
                ++sized;
            } else {
                const uint64_t d = (kicked[t - 2] != h[h.size() - 2]) + (kicked[t - 1] != h[h.size() - 1]);
                if (d != 0) ++diff, diff_flags += d;
            }
            kicked.assign(h.begin(), h.end());
        } else if (kicked.size() != h.size()) {
            ++sized;
        } else {
            if (h.size() > 1 && kicked[1] != h[1]) ++first_diff;
            uint64_t d = 0;
            for (size_t k = 2; k < h.size(); ++k) d += kicked[k] != h[k];
            if (d != 0) ++diff, diff_flags += d;
        }
    }
    // (a line every 2,000 batches; the PC's view, RAC1_WIIU_VIEW_PC: every 100, so that a level with few batches still says its totals)
#if defined(__WIIU__)
    if (batches % 2000 == 0)
#else
    if (batches % 100 == 0)
#endif
        std::printf("[vu7-host] mode %d: %llu batches, %llu taken, %llu replaced; %llu of another size, %llu with kicked[1] apart, %llu differing "
                    "(%llu flags)\n", vu7_req_.mode, static_cast<unsigned long long>(batches), static_cast<unsigned long long>(taken),
                    static_cast<unsigned long long>(replaced), static_cast<unsigned long long>(sized), static_cast<unsigned long long>(first_diff),
                    static_cast<unsigned long long>(diff), static_cast<unsigned long long>(diff_flags));
}
#endif

// (2026-10-31) testing (RAC1_MRP_CHAIN_HASH=<file>): a line per reading - its number and a hash of everything it made: the primitives
// (type, GS state, vertices field by field, textures' ids and sizes, mip levels, marks), program 7's batches (state, matrices, kicked
// flags, vertices), the marks, the GS registers at its end and at regs_tag - to compare two runs' readings (the switches of
// 2026-10-31 on and off: RAC1_VU1_FAST, RAC1_VU1_LOOKUP, RAC1_MRP_VU7_KICK, RAC1_MRP_CHAIN_POOL, RAC1_GS_TEX_MEMO)
// orig: (host)
void Reader::frame_hash() {
    static FILE* const out = [] {
        const char* e = std::getenv("RAC1_MRP_CHAIN_HASH");
        return e != nullptr ? std::fopen(e, "w") : nullptr;
    }();
    ++readings_;
    if (out == nullptr) return;
    uint64_t h = 0xcbf29ce484222325ull;
    auto mix = [&h](const void* p, size_t n) {
        const uint8_t* b = static_cast<const uint8_t*>(p);
        for (size_t i = 0; i < n; ++i) h = (h ^ b[i]) * 0x100000001b3ull;
    };
    auto mixv = [&mix](uint64_t v) { mix(&v, sizeof v); };
    auto mixtex = [&mixv](const std::shared_ptr<const TexImage>& t) {
        mixv(t != nullptr ? t->id : 0);
        mixv(t != nullptr ? static_cast<uint64_t>(t->w) << 32 | static_cast<uint32_t>(t->h) : 0);
    };
    for (const Primitive& p : frame.prims) {
        mixv(static_cast<uint64_t>(p.type));
        mix(&p.st, sizeof p.st);
        mixv(p.v.size());
        for (const Vertex& v : p.v) {
            const float f[7] = {v.x, v.y, v.q, v.s, v.t, v.u, v.v};
            mix(f, sizeof f);
            const uint32_t u[3] = {v.z, static_cast<uint32_t>(v.r) | v.g << 8 | v.b << 16 | static_cast<uint32_t>(v.a) << 24, v.fog};
            mix(u, sizeof u);
        }
        mixtex(p.tex);
        mixv(static_cast<uint64_t>(p.mip_lo) << 32 | static_cast<uint32_t>(p.mip_n));
        for (int k = 0; k < 3; ++k) {
            mixv(p.mip_tex0[k]);
            mixtex(p.mip_tex[k]);
        }
        const uint32_t m[9] = {p.vu, p.moby, p.wide, p.sub, p.vu_start, p.fx, p.fx_id, p.layer, p.hud};
        mix(m, sizeof m);
    }
    for (const gs::Vu7Batch& b : frame.vu7_batches) {
        mix(&b.st, sizeof b.st);
        mix(&b.st_fan, sizeof b.st_fan);
        mixtex(b.tex);
        mixtex(b.tex_fan);
        mix(b.m, sizeof b.m);
        mix(b.clip, sizeof b.clip);
        mix(b.off, sizeof b.off);
        mix(&b.k, sizeof b.k);
        mix(b.fog, sizeof b.fog);
        const uint32_t u[6] = {b.first, b.n, b.start, b.tag, b.sub, b.mip};
        mix(u, sizeof u);
        mixv(b.kicked.size());
        if (!b.kicked.empty()) mix(b.kicked.data(), b.kicked.size());
    }
    for (const gs::Vu7Vertex& v : frame.vu7_verts) mix(&v, sizeof v);
    mixv(frame.fx_mark);
    mixv(frame.moby_mark);
    mixv(frame.dropped_3d);
    mix(regs, sizeof regs);
    mixv(frame.regs_at_ok);
    if (frame.regs_at_ok) mix(frame.regs_at, sizeof frame.regs_at);
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t_read0_).count();
#if defined(__WIIU__)
    const vu1::LookupStats ls = vu1::lookup_stats();
#else
    const struct { uint32_t misses = 0; uint64_t hashed_bytes = 0; } ls;  // (the PC's view: the engine counts the lookups on the Wii U only)
#endif
    std::fprintf(out, "%llu %zu %zu %016llx (kicks read without their vertices so far: %llu; ports' lookups so far %u, %llu KB hashed; the reading %.3f ms)\n",
                 static_cast<unsigned long long>(readings_), frame.prims.size(), frame.vu7_batches.size(), static_cast<unsigned long long>(h),
                 static_cast<unsigned long long>(vu7_kicks_), ls.misses, static_cast<unsigned long long>(ls.hashed_bytes / 1024), ms);
    if (readings_ % 60 == 0) std::fflush(out);
#else
    frame.prims.push_back(std::move(p));
    frame.vu7_batches.push_back(std::move(b));
    vu7_drop_ = true;
#endif
}

#if defined(__WIIU__)
// The particles' chunk the start on `vu` would read, made into the GPU's vertices (wiiu_fx_direct.h): its runs as type-10 primitives in
// their place in the frame's order, the VU1's double buffer and the GS's registers as the program and its packets leave them. Outside
// the effects' ranges (a real range a substitute stands in for): that state alone.
// orig: (host)
bool Reader::particles_direct(vu1::Vu1& vu) {
    const int mode = mrp_fx_direct_mode();
    if (mode == 0) return false;
    const bool range = (fx_now_ != 0 || vu7_now_) && !sub_drop_ && !sub_skip_;
    const uint64_t t1 = regs[0x14];
    const FxParticleView* V = range && fx_now_ == kMrpFxParticles ? mrp_fx_direct_view(fx_id_) : nullptr;
    FxChunk c;
    ++direct_chunks_;
    // (a GIF transfer under way; TEX1's mipmaps: the long way)
    const bool ok = tag_left_ == 0 && (!range || V != nullptr) && !(field(t1, 2, 3) != 0 && field(t1, 6, 3) >= 2) && fx_particles_chunk(vu.st, V, c);
    FxV* out = nullptr;
    uint32_t first = 0;
    if (ok && range) out = mrp_fx_direct_room(c.verts(), first);
    if (!ok || (range && out == nullptr)) {
        ++direct_long_;
        if (direct_long_ == 1 || direct_long_ % 1000 == 0)
            std::printf("[fx-direct] %llu of %llu particle chunks the long way (the last: transfer %d, range %d, view %d, chunk %d, room %d)\n",
                        static_cast<unsigned long long>(direct_long_), static_cast<unsigned long long>(direct_chunks_), tag_left_ != 0, range, V != nullptr, ok,
                        out != nullptr);
        return false;
    }
    FxEnd end;
    fx_particles_end(vu.st, c, end);
    if (range) {
        druns_.clear();
        fx_particles_write(vu.st, *V, c, out, first, druns_);
        mrp_fx_direct_done(out, c.verts());
    }
    if (mode == 2) {
        if (range) {
            DirectCompare& d = direct_cmp_;
            d.on = true;
            d.end = end;
            d.v = out;
            d.first = first;
            d.verts = c.verts();
            d.prims = np_;
        }
        return false;
    }
    if (range) particles_prims(druns_);
    else frame.dropped_3d += 2 * c.quads + c.lines;
    vu.st.vi[15] = static_cast<int16_t>(c.from);
    regs[0x00] = end.prim;
    regs[0x42] = end.alpha;
    regs[0x01] = end.rgba[0] | static_cast<uint32_t>(end.rgba[1]) << 8 | static_cast<uint32_t>(end.rgba[2]) << 16 | static_cast<uint64_t>(end.rgba[3]) << 24;
    cur_.r = end.rgba[0];
    cur_.g = end.rgba[1];
    cur_.b = end.rgba[2];
    cur_.a = end.rgba[3];
    if (end.quads) {
        regs[0x06] = end.tex0;
        cur_.s = end.stq[0];
        cur_.t = end.stq[1];
        cur_.q = end.stq[2];
    }
    queue_.clear();  // (the strip's last two vertices: every packet of the game's starts with its PRIM)
    ++gen_;
    return true;
}

// orig: (host) the GS state a kick under the PRIM `prim0` would have now
void Reader::state_now(uint32_t prim0, DrawState& s) const {
    const uint64_t prim = field(regs[0x1a], 0, 1) ? prim0 : (regs[0x1b] & ~7ull) | (prim0 & 7u);
    const int ctx = field(prim, 9, 1);
    s.prim = prim;
    s.tex0 = regs[0x06 + ctx];
    s.clamp = regs[0x08 + ctx];
    s.tex1 = regs[0x14 + ctx];
    s.miptbp1 = regs[0x34 + ctx];
    s.alpha = regs[0x42 + ctx];
    s.test = regs[0x47 + ctx];
    s.scissor = regs[0x40 + ctx];
    s.fba = regs[0x4a + ctx];
    s.frame = regs[0x4c + ctx];
    s.zbuf = regs[0x4e + ctx];
    s.texa = regs[0x3b];
    s.colclamp = regs[0x46];
    s.pabe = regs[0x49];
    s.fogcol = regs[0x3d];
    s.dthe = regs[0x45];
    s.xyoffset = regs[0x18 + ctx];
}

// orig: (host) the runs as primitives, with the state a kick of their packets would have now
void Reader::particles_prims(const std::vector<FxRun>& runs) {
    if (scr_prim_ >= 0) screen_picture();
    for (const FxRun& r : runs) {
        Primitive& p = new_prim();
        p.type = 10;
        DrawState& s = p.st;
        state_now(r.prim, s);
        if (r.kind == kFxvQuads) s.tex0 = r.tex0;
        s.alpha = r.alpha;
        const uint64_t prim = s.prim;
        if (field(prim, 4, 1) != 0) {
            const ctl::CatScope cs(ctl::kCatTex);
            p.tex = uploads_.texture_at_kick(s.tex0, s.texa);
        }
        p.vu = true;
        p.vu_start = 0x14;
        p.sub = sub_wide_ ? 1 : 0;
        p.wide = sub_wide_;
        p.fx = fx_now_;
        p.fx_id = static_cast<uint32_t>(frame.fx_direct.size());
        p.layer = layer_now_;
        p.hud = hud_now_;
        p.proj = proj_now_;
        frame.fx_direct.push_back(MrpChainFrame::FxDirect{r.kind, r.first, r.count, 0, r.amax});
    }
}

// orig: (host) whether a run of a surface's under `s` may go on from the last primitive: the same state, texture and marks, its indices the
// last written (one draw of both, in their order)
bool Reader::surface_joins(const DrawState& s, const std::shared_ptr<const TexImage>& tex, uint32_t base, uint8_t fx) const {
    if (np_ == 0 || scr_prim_ >= 0 || np_ == frame.moby_mark || np_ == frame.fx_mark) return false;
    const Primitive& p = frame.prims[np_ - 1];
    if (p.type != 10 || p.fx != fx || p.fx_id + 1 != frame.fx_direct.size()) return false;
    const MrpChainFrame::FxDirect& d = frame.fx_direct.back();
    return d.kind == kFxvIndexed && d.base == base && p.tex == tex && p.sub == (sub_wide_ ? 1 : 0) && p.layer == layer_now_ && p.hud == hud_now_ && p.proj == proj_now_ &&
           std::memcmp(&p.st, &s, sizeof s) == 0;
}

// orig: (host) the run as a primitive of its own, or as more of the last one
void Reader::surface_run(const DrawState& s, const std::shared_ptr<const TexImage>& tex, uint32_t base, uint8_t fx, uint32_t start, bool join, uint32_t first, uint32_t count) {
    if (join) {
        frame.fx_direct.back().count += count;
        return;
    }
    if (scr_prim_ >= 0) screen_picture();
    Primitive& p = new_prim();
    p.type = 10;
    p.st = s;
    p.tex = tex;
    p.vu = true;
    p.vu_start = start;
    p.sub = sub_wide_ ? 1 : 0;
    p.wide = sub_wide_;
    p.fx = fx;
    p.fx_id = static_cast<uint32_t>(frame.fx_direct.size());
    p.layer = layer_now_;
    p.hud = hud_now_;
    p.proj = proj_now_;
    frame.fx_direct.push_back(MrpChainFrame::FxDirect{kFxvIndexed, first, count, base, 0});
}

// The triangle or the sprite whose last vertex was just kicked in an effects' range, under `prim`, made into the GPU's (wiiu_fx_direct.h
// FxKickView): what mrp_fx_wiiu_prepare makes of its primitive. A strip's vertex is made once, by the first triangle that has it; under a
// flat PRIM with the last one's colour, again if that is another. false: the long way (lines, mipmaps, a range without a view, no room)
// orig: (host)
bool Reader::kick_direct(uint64_t prim, int type) {
    const int mode = mrp_fx_kicks_mode();
    if (mode == 0 || type < 3 || fx_now_ == kMrpFxVu7) return false;  // (kMrpFxVu7: only its batches are drawn)
    if (vu_kick_ && (mrp_fx_direct_mode() == 2 || mrp_fx_surfaces_mode() == 2)) return false;  // (testing: compared with these programs' primitives)
    Kicks& K = kicks_;
    if (K.id != fx_id_) {
        K.id = fx_id_;
        K.ok = mrp_fx_kick_view(fx_id_, K.view);
    }
    if (!K.ok) return false;
    if (scr_prim_ >= 0) screen_picture();
    const uint32_t marks = static_cast<uint32_t>(fx_now_) << 16 | static_cast<uint32_t>(hud_now_) << 8 | (layer_now_ ? 1u : 0u) | (proj_now_ ? 2u : 0u) | (sub_wide_ ? 4u : 0u);
    bool same = K.np == np_ && K.gen == gen_ && K.marks == marks && np_ != frame.moby_mark && np_ != frame.fx_mark;
    if (!same) {
        K.np = SIZE_MAX;
        K.made[0] = K.made[1] = K.made[2] = kNoVertex;
        const int ctx = field(prim, 9, 1);
        const bool tme = field(prim, 4, 1) != 0;
        K.fst = field(prim, 8, 1) != 0;
        const uint64_t tex1 = regs[0x14 + ctx];
        if (tme && !K.fst && field(tex1, 2, 3) != 0 && field(tex1, 6, 3) >= 2) return false;
        state_now(static_cast<uint32_t>(regs[0x00]), K.st);
        K.flat = field(prim, 3, 1) == 0;
        K.st.prim = (K.st.prim & ~7ull) | 8u | 3u;  // (triangles, each vertex with its colour)
        K.tex = nullptr;
        if (tme) {
            const ctl::CatScope cs(ctl::kCatTex);
            K.tex = uploads_.texture_at_kick(K.st.tex0, K.st.texa);
        }
        K.none = tme && K.tex == nullptr;
        K.itw = K.tex != nullptr && K.tex->w > 0 ? 1.0 / K.tex->w : 1.0;
        K.ith = K.tex != nullptr && K.tex->h > 0 ? 1.0 / K.tex->h : 1.0;
        K.ox = field(K.st.xyoffset, 0, 16) / 16.0;
        K.oy = field(K.st.xyoffset, 32, 16) / 16.0;
        K.gen = gen_;
        K.marks = marks;
    }
    const size_t next = mode == 2 ? np_ + 1 : np_;  // (the primitives' count at the next one: the long way's own among them)
    if (K.none) {  // (no texture to draw it with: nothing)
        K.np = next;
        return mode == 1;
    }
    if (K.left < 4) {
        K.room = mrp_fx_direct_room(64, K.at);
        if (K.room == nullptr) return false;
        K.left = 64;
    }
    const auto rgba_of = [](const Vertex& v) {
        uint32_t c;
        std::memcpy(&c, &v.r, 4);
        return c;
    };
    static_assert(offsetof(Vertex, g) == offsetof(Vertex, r) + 1 && offsetof(Vertex, b) == offsetof(Vertex, r) + 2 && offsetof(Vertex, a) == offsetof(Vertex, r) + 3);
    const auto make = [&K](double X, double Y, uint32_t z, double s, double t, double q, uint32_t rgba, uint8_t fog) {
        fx_kick_vertex(K.view, X, Y, z, s, t, q, rgba, static_cast<float>(fog), K.room);
        ++K.room;
        --K.left;
        return K.at++;
    };
    uint32_t c[4], n = 3, low, amax = 0;
    const size_t last = queue_.size() - 1;
    if (type == 6) {
        const Vertex &a = queue_[last - 1], &b = queue_[last];
        const float qa = a.q != 0.0f ? a.q : 1.0f;
        const double as = K.fst ? a.u * K.itw : static_cast<double>(a.s / qa * b.q), at = K.fst ? a.v * K.ith : static_cast<double>(a.t / qa * b.q);
        const double bs = K.fst ? b.u * K.itw : static_cast<double>(b.s), bt = K.fst ? b.v * K.ith : static_cast<double>(b.t), q = K.fst || b.q == 0.0f ? 1.0 : b.q;
        const double X0 = a.x + K.ox, X1 = b.x + K.ox, Y0 = a.y + K.oy, Y1 = b.y + K.oy;
        const uint32_t rgba = rgba_of(b);
        c[0] = make(X0, Y0, b.z, as, at, q, rgba, b.fog);
        c[1] = make(X1, Y0, b.z, bs, at, q, rgba, b.fog);
        c[2] = make(X0, Y1, b.z, as, bt, q, rgba, b.fog);
        c[3] = make(X1, Y1, b.z, bs, bt, q, rgba, b.fog);
        n = 6;
        low = c[0];
        amax = b.a;
    } else {
        const uint32_t flat = rgba_of(queue_[last]);
        low = kNoVertex;
        for (uint32_t i = 0; i < 3; ++i) {
            const Vertex& v = queue_[last - 2 + i];
            const uint32_t rgba = K.flat ? flat : rgba_of(v);
            if (K.made[i] == kNoVertex || K.rgba[i] != rgba) {
                K.made[i] = K.fst ? make(v.x + K.ox, v.y + K.oy, v.z, v.u * K.itw, v.v * K.ith, 1.0, rgba, v.fog)
                                  : make(v.x + K.ox, v.y + K.oy, v.z, v.s, v.t, v.q != 0.0f ? v.q : 1.0f, rgba, v.fog);
                K.rgba[i] = rgba;
            }
            c[i] = K.made[i];
            low = std::min(low, c[i]);
            amax = std::max<uint32_t>(amax, K.flat ? queue_[last].a : v.a);
        }
    }
    const uint32_t base = low & ~0x7fffu;  // (16-bit indices, counted from here)
    const bool join = mode == 1 && ((same && base == K.base) || surface_joins(K.st, K.tex, base, fx_now_));
    uint32_t first = 0;
    uint16_t* const ix = mrp_fx_direct_index_room(n, join, first);
    if (ix == nullptr) {
        K.np = SIZE_MAX;
        return false;
    }
    ix[0] = static_cast<uint16_t>(c[0] - base);
    ix[1] = static_cast<uint16_t>(c[1] - base);
    ix[2] = static_cast<uint16_t>(c[2] - base);
    if (n == 6) {
        ix[3] = static_cast<uint16_t>(c[1] - base);
        ix[4] = static_cast<uint16_t>(c[3] - base);
        ix[5] = static_cast<uint16_t>(c[2] - base);
    }
    mrp_fx_direct_index_done(n);
    if (mode == 2) {
        frame.kick_check.push_back(MrpChainFrame::KickCheck{static_cast<uint32_t>(np_), MrpChainFrame::FxDirect{kFxvIndexed, first, n, base, static_cast<uint8_t>(amax)}});
        K.np = next;
        K.base = base;
        return false;
    }
    surface_run(K.st, K.tex, base, fx_now_, 0, join, first, n);
    MrpChainFrame::FxDirect& d = frame.fx_direct.back();
    d.amax = std::max(d.amax, static_cast<uint8_t>(amax));
    K.np = np_;
    K.base = base;
    return true;
}

// Program 7's batch the start 0xc / 0xe on `vu` would read, made into the GPU's vertices and indices (wiiu_fx_direct.h): a kept batch of the
// draw lists' ranges (drawn as mrp_fx draws the kept ones, from its input), a prim list's (its input: the world's points), or neither (a
// range a substitute stands in for: the state its packet leaves alone). false: the long way.
// orig: (host)
bool Reader::surface_direct(vu1::Vu1& vu, uint32_t start) {
    const int mode = mrp_fx_surfaces_mode();
    if (mode == 0) return false;
    VUState& st = vu.st;
    const bool kept = vu7_now_ && !sub_drop_ && in_->vu7_kind != 0;
    const bool list = !kept && fx_now_ == kMrpFxPrimList && !sub_drop_ && !sub_skip_;
    const bool other = !kept && !list && (fx_now_ != 0 || vu7_now_) && !sub_drop_ && !sub_skip_;  // (another producer's range)
    const uint8_t fx = kept ? in_->vu7_kind : fx_now_;
    ++surfaces_;
    FxSurface s;
    int why = tag_left_ != 0 ? kWhyTransfer : other ? kWhyRange : fx_surface_batch(st, start, s) ? -1 : kWhyBatch;
    DrawState ds, df;
    std::shared_ptr<const TexImage> tex, texf;
    FxV* out = nullptr;
    uint32_t first = 0, base = 0;
    uint8_t all = 0, amax = 255;
    const auto mips = [](const DrawState& d) { return field(d.prim, 4, 1) != 0 && field(d.tex1, 2, 3) != 0 && field(d.tex1, 6, 3) >= 2; };
    const auto texture = [this](const DrawState& d) {
        if (field(d.prim, 4, 1) == 0) return std::shared_ptr<const TexImage>();
        const ctl::CatScope cs(ctl::kCatTex);
        return std::shared_ptr<const TexImage>(uploads_.texture_at_kick(d.tex0, d.texa));
    };
    const uint32_t fan_prim = field(st.vf[31].u[1], 14, 1) != 0 ? field(st.vf[31].u[1], 15, 11) : s.prim;  // (the cut triangles' own tag's)
    if (why < 0 && (kept || list)) {
        FxSurfaceView& V = surf_view_[list ? 1 : 0];
        bool& made = surf_made_[list ? 1 : 0];
        if (!made || !fx_surface_view_is(st, V)) {
            float key[21];
            fx_surface_view_key(st, key);
            mrp_fx_surface_view(key, list, V);
            made = true;
        }
        state_now(s.prim, ds);
        if (start == 0xe) state_now(fan_prim, df);
        if (!V.ok) why = kWhyView;
        else if (list && (mips(ds) || (start == 0xe && mips(df)))) why = kWhyMips;
        else if ((out = mrp_fx_direct_room(s.n, first)) == nullptr) why = kWhyRoom;
        if (why < 0) {
            base = first & ~0x7fffu;  // (16-bit indices, counted from here: consecutive batches in one draw)
            all = fx_surface_write(st, s, V, (field(ds.prim, 5, 1) | (start == 0xe ? field(df.prim, 5, 1) : 0u)) != 0, out, surf_sides_, amax);
            mrp_fx_direct_done(out, s.n);
        }
    }
    MrpChainFrame::FxDirect cut, whole;
    uint32_t cuts = 0;
    if (why < 0 && (kept || list)) {
        const uint32_t room = 3 * s.triangles();
        // (the type apart: triangles all)
        ds.prim = (ds.prim & ~7ull) | 3u;
        tex = texture(ds);
        if (start == 0xe && (all & kFxOutBand) != 0) {
            df.prim = (df.prim & ~7ull) | 3u;
            texf = texture(df);
            const bool join = mode == 1 && surface_joins(df, texf, base, fx);
            uint32_t at = 0;
            uint16_t* const ix = mrp_fx_direct_index_room(room, join, at);
            if (ix == nullptr) why = kWhyRoom;
            else if ((cuts = fx_surface_fans(s, surf_sides_, first - base, ix)) != 0) {
                mrp_fx_direct_index_done(cuts);
                cut = MrpChainFrame::FxDirect{kFxvIndexed, at, cuts, base, amax};
                if (mode == 1) {
                    surface_run(df, texf, base, fx, start, join, at, cuts);
                    frame.fx_direct.back().amax = std::max(frame.fx_direct.back().amax, amax);
                }
            }
        }
        if (why < 0) {
            const bool join = mode == 1 && surface_joins(ds, tex, base, fx);
            uint32_t at = 0;
            uint16_t* const ix = mrp_fx_direct_index_room(room, join, at);
            if (ix == nullptr) {
                if (cuts == 0) why = kWhyRoom;  // (its cut triangles taken already: the others wait for the next frame's larger buffer)
            } else if (const uint32_t n = fx_surface_whole(s, all, surf_sides_, first - base, ix); n != 0) {
                mrp_fx_direct_index_done(n);
                whole = MrpChainFrame::FxDirect{kFxvIndexed, at, n, base, amax};
                if (mode == 1) {
                    surface_run(ds, tex, base, fx, start, join, at, n);
                    frame.fx_direct.back().amax = std::max(frame.fx_direct.back().amax, amax);
                }
            }
        }
    }
    if (why >= 0) {
        ++surf_long_;
        ++surf_why_[why];
    } else {
        if (kept) ++surf_kept_;
        else if (!list) ++surf_state_;
        if (kept || list) surf_verts_ += s.n;
    }
    if ((why >= 0 && (surf_long_ == 1 || surf_long_ % 1000 == 0)) || surfaces_ == 2000 || surfaces_ % 50000 == 0)
        std::printf("[fx-direct] surfaces: %llu batches (%llu kept, %llu for their state alone), %llu vertices; the long way %llu: a transfer under way %llu, the batch %llu, "
                    "another range %llu, the view %llu, mipmaps %llu, no room %llu\n",
                    static_cast<unsigned long long>(surfaces_), static_cast<unsigned long long>(surf_kept_), static_cast<unsigned long long>(surf_state_),
                    static_cast<unsigned long long>(surf_verts_), static_cast<unsigned long long>(surf_long_), static_cast<unsigned long long>(surf_why_[kWhyTransfer]),
                    static_cast<unsigned long long>(surf_why_[kWhyBatch]), static_cast<unsigned long long>(surf_why_[kWhyRange]),
                    static_cast<unsigned long long>(surf_why_[kWhyView]), static_cast<unsigned long long>(surf_why_[kWhyMips]), static_cast<unsigned long long>(surf_why_[kWhyRoom]));
    if (why >= 0) return false;
    if (mode == 2) {
        if (kept) {
            frame.fx_check.push_back(MrpChainFrame::FxCheck{static_cast<uint32_t>(frame.vu7_batches.size()), cut, whole});
        } else if (list) {
            SurfaceCompare& c = surf_cmp_;
            c.on = true;
            c.v = out - (first - base);
            c.ix = whole.count != 0 ? mrp_fx_direct_index(whole.first) : nullptr;
            c.count = whole.count;
            c.cut = cuts;
            c.id = fx_id_;
            c.prims = np_;
            c.st = ds;
        }
        return false;
    }
    if (!kept && !list) frame.dropped_3d += s.triangles();
    ctl::vu7_kick_note(s.n);
    // the state its packet leaves in the GS and the GIF, the program's in the VU1
    write_reg(0x00, s.prim);
    const float* const l = reinterpret_cast<const float*>(&st.mem[(s.x + 1 + 3 * (s.n - 1)) << 4]);
    uint32_t c[4];
    std::memcpy(c, l + 4, 16);
    packed(reinterpret_cast<const uint8_t*>(c), 0x1);
    const VUVector* const m = &st.vf[18];
    const float w = m[0].f[3] * l[8] + m[1].f[3] * l[9] + m[2].f[3] * l[10] + m[3].f[3];
    const float q = w != 0.0f ? st.vf[31].f[3] / w : 0.0f;
    cur_.s = l[0] * q;
    cur_.t = l[1] * q;
    cur_.q = l[2] * q;
    tag_flg_ = 0;
    tag_nreg_ = 3;
    tag_regs_ = 0x412;
    tag_reg_ = 0;
    st.vi[15] = static_cast<int16_t>(st.xtop);
    std::memcpy(&st.vf[31], &st.mem[0x3acu << 4], 16);
    return true;
}

// orig: (host) RAC1_WIIU_FX_SURFACES=2: a prim list's batch against the triangles the program's packet made, on the GS's frame (the direct
// ones' corners projected with the range's own view): not where it cut some (its fans' polygons are others)
void Reader::surface_compare() {
    SurfaceCompare& d = surf_cmp_;
    d.on = false;
    ++d.batches;
    if (d.cut != 0) {
        ++d.skipped;
    } else {
        const size_t n = np_ - d.prims;
        if (3 * n != d.count) {
            if (++d.count_bad <= 8) std::printf("[fx-direct] a prim list's batch: %zu triangles the long way, %u the short one\n", n, d.count / 3);
        } else {
            for (size_t i = 0; i < n; ++i) {
                const Primitive& p = frame.prims[d.prims + i];
                DrawState t = p.st;
                t.prim = (t.prim & ~7ull) | 3u;
                if (std::memcmp(&t, &d.st, sizeof t) != 0) ++d.state_bad;
                const double ox = static_cast<double>(field(t.xyoffset, 0, 16)) / 16.0, oy = static_cast<double>(field(t.xyoffset, 32, 16)) / 16.0;
                for (size_t j = 0; j < 3; ++j) {
                    const FxV& a = d.v[d.ix[3 * i + j]];
                    const Vertex& b = p.v[j];
                    ++d.checked;
                    if (a.rgba[0] != b.r || a.rgba[1] != b.g || a.rgba[2] != b.b || a.rgba[3] != b.a) ++d.colour_bad;
                    if (field(t.prim, 5, 1) != 0) {
                        const double f = std::fabs(static_cast<double>(a.fog) - b.fog);
                        d.fog_max = std::max(d.fog_max, f);
                        if (f > 0.0) ++d.fog_bad;
                    }
                    double s[4];
                    if (!mrp_fx_direct_screen(d.id, a.wp, s) || !(s[0] >= 0.0 && s[0] < 4095.0 && s[1] >= 0.0 && s[1] < 4095.0 && s[2] >= 0.0 && s[2] < 16777215.0)) {
                        ++d.out;
                        continue;
                    }
                    const double xy = std::max(std::fabs(s[0] - (static_cast<double>(b.x) + ox)), std::fabs(s[1] - (static_cast<double>(b.y) + oy)));
                    const double z = std::fabs(s[2] - static_cast<double>(b.z));
                    d.xy_max = std::max(d.xy_max, xy);
                    d.z_max = std::max(d.z_max, z);
                    if (xy > 0.13) ++d.xy_bad;
                    if (z > 4.0 + 5e-6 * std::fabs(s[2] - s[3])) ++d.z_bad;
                    if (field(t.prim, 4, 1) != 0) {
                        const double e = std::max(std::fabs(static_cast<double>(a.stq[0]) / a.stq[2] - static_cast<double>(b.s) / b.q),
                                                  std::fabs(static_cast<double>(a.stq[1]) / a.stq[2] - static_cast<double>(b.t) / b.q));
                        d.st_max = std::max(d.st_max, e);
                        if (!(e < 1e-5 * std::max(1.0, std::fabs(static_cast<double>(a.stq[0])) + std::fabs(static_cast<double>(a.stq[1]))))) ++d.st_bad;
                    }
                }
            }
        }
    }
    if (d.batches % 1000 == 0)
        std::printf("[fx-direct] prim lists: %llu batches compared (%llu with cut triangles: not), %llu corners: counts %llu, states %llu, colours %llu, fog %llu (%.0f), S / T %llu (%.2g), "
                    "x / y %llu (largest %.3f px), Z %llu (%.1f); %llu off the frame's 16 bits or behind\n",
                    static_cast<unsigned long long>(d.batches), static_cast<unsigned long long>(d.skipped), static_cast<unsigned long long>(d.checked),
                    static_cast<unsigned long long>(d.count_bad), static_cast<unsigned long long>(d.state_bad), static_cast<unsigned long long>(d.colour_bad),
                    static_cast<unsigned long long>(d.fog_bad), d.fog_max, static_cast<unsigned long long>(d.st_bad), d.st_max, static_cast<unsigned long long>(d.xy_bad), d.xy_max,
                    static_cast<unsigned long long>(d.z_bad), d.z_max, static_cast<unsigned long long>(d.out));
}

// orig: (host) RAC1_WIIU_FX_PARTICLES=2: the chunk's vertices against the primitives the program's packets made: their corners on the GS's
// frame (the direct ones' projected with the range's own view), their Z, colours, S / T / Q, TEX0, ALPHA and PRIM, in the same order
void Reader::particles_compare() {
    DirectCompare& d = direct_cmp_;
    d.on = false;
    ++d.chunks;
    const auto& prims = frame.prims;
    size_t at = d.prims;
    const double ox = static_cast<double>(field(regs[0x18], 0, 16)) / 16.0, oy = static_cast<double>(field(regs[0x18], 32, 16)) / 16.0;
    for (const FxRun& r : druns_) {
        const uint32_t step = r.kind == kFxvLines ? 2 : 4, np = r.kind == kFxvLines ? 1 : 2;
        for (uint32_t i = 0; i < r.count; i += step) {
            for (uint32_t k = 0; k < np; ++k, ++at) {
                if (at >= np_) {
                    ++d.count_bad;
                    continue;
                }
                const Primitive& p = prims[at];
                const size_t nv = r.kind == kFxvLines ? 2 : 3;
                if (p.v.size() != nv || p.type != (nv == 2 ? 1 : 3)) {
                    ++d.count_bad;
                    continue;
                }
                if (p.st.alpha != r.alpha || (p.st.prim & 0x7ff) != r.prim || (r.kind == kFxvQuads && p.st.tex0 != r.tex0)) ++d.state_bad;
                for (size_t j = 0; j < nv; ++j) {
                    const FxV& a = d.v[r.first - d.first + i + k + j];
                    const Vertex& b = p.v[j];
                    ++d.checked;
                    if (a.rgba[0] != b.r || a.rgba[1] != b.g || a.rgba[2] != b.b || a.rgba[3] != b.a) ++d.colour_bad;
                    double s[4];
                    if (!mrp_fx_direct_screen(fx_id_, a.wp, s)) {
                        ++d.out;
                        continue;
                    }
                    if (!(s[0] >= 0.0 && s[0] < 4095.0 && s[1] >= 0.0 && s[1] < 4095.0 && s[2] >= 0.0 && s[2] < 16777215.0)) {  // (the packet's 16 bits wrapped)
                        ++d.out;
                        continue;
                    }
                    const double xy = std::max(std::fabs(s[0] - (static_cast<double>(b.x) + ox)), std::fabs(s[1] - (static_cast<double>(b.y) + oy)));
                    const double z = std::fabs(s[2] - static_cast<double>(b.z));
                    d.xy_max = std::max(d.xy_max, xy);
                    d.z_max = std::max(d.z_max, z);
                    if (xy > 0.13) ++d.xy_bad;
                    if (z > 4.0 + 5e-6 * std::fabs(s[2] - s[3])) ++d.z_bad;
                    if (r.kind == kFxvQuads) {
                        const double e = std::max(std::fabs(static_cast<double>(a.stq[0]) / a.stq[2] - static_cast<double>(b.s) / b.q),
                                                  std::fabs(static_cast<double>(a.stq[1]) / a.stq[2] - static_cast<double>(b.t) / b.q));
                        d.st_max = std::max(d.st_max, e);
                        if (!(e < 1e-5)) ++d.st_bad;
                    }
                }
            }
        }
    }
    if (at != np_) ++d.count_bad;
    if (regs[0x00] != d.end.prim || regs[0x42] != d.end.alpha || (d.end.quads && (regs[0x06] != d.end.tex0 || cur_.s != d.end.stq[0] || cur_.t != d.end.stq[1] || cur_.q != d.end.stq[2])) ||
        cur_.r != d.end.rgba[0] || cur_.g != d.end.rgba[1] || cur_.b != d.end.rgba[2] || cur_.a != d.end.rgba[3])
        ++d.end_bad;
    if (d.chunks % 200 == 0)
        std::printf("[fx-direct] %llu chunks compared (%llu of %llu the long way), %llu vertices: counts %llu, states %llu, end states %llu, colours %llu, S / T %llu (%.2g), "
                    "x / y %llu (largest %.3f px), Z %llu (%.1f); %llu off the frame's 16 bits or behind\n",
                    static_cast<unsigned long long>(d.chunks), static_cast<unsigned long long>(direct_long_), static_cast<unsigned long long>(direct_chunks_),
                    static_cast<unsigned long long>(d.checked), static_cast<unsigned long long>(d.count_bad), static_cast<unsigned long long>(d.state_bad),
                    static_cast<unsigned long long>(d.end_bad), static_cast<unsigned long long>(d.colour_bad), static_cast<unsigned long long>(d.st_bad), d.st_max,
                    static_cast<unsigned long long>(d.xy_bad), d.xy_max, static_cast<unsigned long long>(d.z_bad), d.z_max, static_cast<unsigned long long>(d.out));
}
#endif
#if defined(__WIIU__)
// (RAC1_WIIU_CHAIN_RUNS=2, testing: what the walk asks for, an asking at a time, against the copy made by rows - its bytes and their places)
// orig: (host)
void runs_check(const Capture& c) {
    static uint64_t frames = 0, asked = 0, bad = 0;
    size_t at = 0, size = 0;
    uint32_t taken = 0;
    Walk w(c.in);
    w.run(
        [&](uint32_t a, uint32_t n) -> const uint8_t* {
            const uint8_t* const src = w.sub_mem(a);
            const uint8_t* const got = c.next(a, n, at, taken);
            ++asked;
            if (src == nullptr ? got != nullptr : got != c.bytes.data() + size || std::memcmp(got, src, n) != 0) ++bad;
            if (src != nullptr) size += n;
            return src;
        },
        [](uint32_t, const uint8_t*, const uint8_t*, uint32_t, long, bool, bool, int, int) {});
    if (size != c.bytes.size() || at != c.spans.size()) ++bad;
    if (++frames % 600 == 0)
        std::printf("[chain-copy] %llu frames, %llu askings, %llu differ\n", static_cast<unsigned long long>(frames), static_cast<unsigned long long>(asked),
                    static_cast<unsigned long long>(bad));
}
#endif
#if defined(__WIIU__)
// (RAC1_WIIU_CHAIN_PLACE=2, testing: the reading is over; the copy made at its start against the memory as it is now)
// orig: (host)
void place_check(const Capture& c) {
    static uint64_t readings = 0, spans = 0, bytes = 0, bad = 0;
    static int told = 0;
    for (const std::array<uint32_t, 3>& sp : c.spans) {
        if ((sp[0] & kSubFlag) != 0 || sp[2] == 0xffffffffu) continue;
        ++spans;
        bytes += sp[2];
        const uint8_t* const now = static_cast<const uint8_t*>(ee_ram_ptr_read(sp[0]));
        const uint8_t* const was = c.bytes.data() + sp[1];
        if (std::memcmp(now, was, sp[2]) == 0) continue;
        ++bad;
        if (told < 60) {
            ++told;
            uint32_t first = 0, n = 0;
            for (uint32_t i = sp[2]; i-- > 0;)
                if (now[i] != was[i]) first = i, ++n;
            std::printf("[chain-place] level %d mode %d: %08x, %u bytes (the chain %08x .. %08x): %u of them changed under the reading, the first at +%x\n",
                        ee_read<int32_t>(0x0015ed84u), ee_read<int32_t>(OV(0x0015f5c4u)), sp[0], sp[2], c.in.start, c.in.end, n, first);
        }
    }
    if (++readings % 600 == 0)
        std::printf("[chain-place] %llu readings, %.0f KB and %.0f rows each: %llu rows changed under them\n", static_cast<unsigned long long>(readings),
                    static_cast<double>(bytes) / 1024.0 / static_cast<double>(readings), static_cast<double>(spans) / static_cast<double>(readings),
                    static_cast<unsigned long long>(bad));
}
#endif
// The capture: the walk's tags and data copied in its order (the game's thread)
// orig: (host)
void capture(MrpChainInput&& in, Capture& c) {
    c.in = std::move(in);
    std::sort(c.in.skips.begin(), c.in.skips.end(), [](const MrpChainInput::Skip& a, const MrpChainInput::Skip& b) { return a.first < b.first; });
    std::sort(c.in.fx.begin(), c.in.fx.end(), [](const MrpChainInput::Fx& a, const MrpChainInput::Fx& b) { return a.sub != b.sub ? a.sub < b.sub : a.first < b.first; });
    std::sort(c.in.vu7.begin(), c.in.vu7.end(), [](const MrpChainInput::Vu7& a, const MrpChainInput::Vu7& b) { return a.sub != b.sub ? a.sub < b.sub : a.first < b.first; });
    std::sort(c.in.layers.begin(), c.in.layers.end());
    std::sort(c.in.hud.begin(), c.in.hud.end(), [](const MrpChainInput::Hud& a, const MrpChainInput::Hud& b) { return a.sub != b.sub ? a.sub < b.sub : a.first < b.first; });
    std::sort(c.in.proj.begin(), c.in.proj.end(), [](const MrpChainInput::Proj& a, const MrpChainInput::Proj& b) { return a.sub != b.sub ? a.sub < b.sub : a.first < b.first; });
    for (auto& u : c.in.subs) {
        u.first &= ee_dma_addr_mask();
        u.end &= ee_dma_addr_mask();
    }
    c.in.subs.erase(std::remove_if(c.in.subs.begin(), c.in.subs.end(), [](const MrpChainInput::Sub& u) { return u.bytes.empty() || u.first == 0; }), c.in.subs.end());
    if (c.in.subs.size() > static_cast<size_t>(kMaxSubs)) c.in.subs.resize(kMaxSubs);
    c.bytes.clear();
    c.spans.clear();
#if defined(__WIIU__)
    c.still = c.in.still;
    if (c.still && mrp_chain_place_mode() != 2) return;
#endif
    Walk w(c.in);
#if defined(__WIIU__)
    // ((2026-12-30) RAC1_WIIU_CHAIN_RUNS, default 1) what the walk asks for in a row and lies in a row - a tag, its data, the next tag - is one span
    // and one copy, made as the row ends: the same bytes at the same places, with a call and a span for some hundreds of bytes in place of 16
    static const int runs = std::getenv("RAC1_WIIU_CHAIN_RUNS") != nullptr ? std::atoi(std::getenv("RAC1_WIIU_CHAIN_RUNS")) : 1;
    c.runs = runs != 0;
    if (runs != 0) {
        constexpr uint32_t kRow = 4096;  // (a row is copied at the latest here: what was read of it is still in the first cache)
        const uint8_t* from = nullptr;   // the row under way where it lies, its length, the address after it
        uint32_t len = 0, next = 0;
        w.run(
            [&](uint32_t a, uint32_t n) -> const uint8_t* {
                const uint8_t* const src = w.sub_mem(a);
                if (src != nullptr && a == next && src == from + len && len < kRow) {
                    len += n;
                    next += n;
                    c.spans.back()[2] += n;
                    return src;
                }
                if (len != 0) c.bytes.insert(c.bytes.end(), from, from + len);
                c.spans.push_back({a, static_cast<uint32_t>(c.bytes.size()), src == nullptr ? 0xffffffffu : n});
                from = src;
                len = src == nullptr ? 0 : n;
                next = a + n;
                return src;
            },
            [](uint32_t, const uint8_t*, const uint8_t*, uint32_t, long, bool, bool, int, int) {});
        if (len != 0) c.bytes.insert(c.bytes.end(), from, from + len);
        if (runs == 2) runs_check(c);
        return;
    }
#endif
    w.run(
        [&c, &w](uint32_t a, uint32_t len) -> const uint8_t* {
            const uint8_t* src = w.sub_mem(a);
            const size_t at = c.bytes.size();
            c.spans.push_back({a, static_cast<uint32_t>(at), src == nullptr ? 0xffffffffu : len});
            if (src == nullptr) return nullptr;
            c.bytes.insert(c.bytes.end(), src, src + len);
            return c.bytes.data() + at;  // (valid until the next take: the walk reads the tag's words before asking for its data)
        },
        [](uint32_t, const uint8_t*, const uint8_t*, uint32_t, long, bool, bool, int, int) {});
}

// the reading on a worker thread of its own
struct Worker {
    std::mutex m;
    std::condition_variable cv;
#if defined(__WIIU__)
    PinnedThread th;
    bool job = false, busy = false, quit = false;
    std::exception_ptr error;
#if defined(__WIIU__)
    double fpscr = 0.0;  // (the game's thread's float rules, mffs at the start: the VU1 programs read on the worker run under them, as job_pool.cpp's FloatEnv)
    // ((2026-11-09) RAC1_WIIU_CHAIN_CAPTURE_W) the capture left to the job: its input, and whether it is still to be made
    MrpChainInput pending;
    bool capture_pending = false;
    void (*before)() = nullptr;  // (mrp_chain_before_copy's, for this job)
#endif
#else
    std::thread th;
    bool job = false, busy = false, quit = false;
    std::exception_ptr error;
#endif
    void loop();
    ~Worker() {
        {
            std::lock_guard<std::mutex> lk(m);
            quit = true;
        }
        cv.notify_all();
        if (th.joinable()) th.join();
    }
};

Reader g_reader;
Capture g_capture;
Worker g_worker;
bool g_used = false;
#if defined(__WIIU__)
std::atomic<uint32_t> g_copying{0};  // (the start of the chain the worker is to copy, 0 when it has; of one read where it lies, until it is read)
std::atomic<void (*)()> g_before{nullptr};  // (mrp_chain_before_copy's, for the next start)
std::atomic<uint32_t> g_read_end{0};        // (OSGetTick at the last reading's end)
#endif

// orig: (host)
void Worker::loop() {
    std::unique_lock<std::mutex> lk(m);
    for (;;) {
        cv.wait(lk, [this] { return job || quit; });
        if (quit) return;
        job = false;
#if defined(__WIIU__)
#if defined(__WIIU__)
        __asm__ volatile("mtfsf 0xff, %0" : : "f"(fpscr));
#endif
        lk.unlock();
        try {
            const rac1::prof::Job prof_job(rac1::prof::kWorkerChain);  // (the debug menu's profiler: the job's time)
#if defined(__WIIU__)
            if (auto* const fn = std::exchange(before, nullptr); fn != nullptr) fn();
            if (capture_pending) {  // (the game's update waits for this copy: mrp_chain_wait_captured)
                try {
                    capture(std::move(pending), g_capture);
                } catch (...) {
                    lk.lock();
                    capture_pending = false;
                    g_copying.store(0, std::memory_order_release);
                    cv.notify_all();
                    lk.unlock();
                    throw;
                }
                lk.lock();
                capture_pending = false;
                if (!g_capture.still) g_copying.store(0, std::memory_order_release);
                cv.notify_all();
                lk.unlock();
            }
#endif
#else
        lk.unlock();
        try {
            const rac1::prof::Job prof_job(rac1::prof::kWorkerChain);  // (the debug menu's profiler: the job's time)
#endif
            g_reader.read(g_capture);
#if defined(__WIIU__)
            if (g_capture.still && mrp_chain_place_mode() == 2) place_check(g_capture);
#endif
        } catch (...) {
            error = std::current_exception();
        }
#if defined(__WIIU__)
        g_read_end.store(OSGetTick(), std::memory_order_relaxed);
#endif
        lk.lock();
#if defined(__WIIU__)
        g_copying.store(0, std::memory_order_release);
#endif
        busy = false;
        cv.notify_all();
    }
}

}  // namespace

// orig: (host) see mrp_chain.h
void mrp_chain_start(MrpChainInput&& in, bool async) {
    mrp_chain_join();
    gs::add_memory_join(&mrp_chain_join);
#if defined(__WIIU__)
    // ((2026-11-09) RAC1_WIIU_CHAIN_CAPTURE_W, default 1: the copy made by the worker on its core, the main thread on to the mobys'
    // prepare meanwhile - ~1.2 ms of copying and 3 ms sooner a reading on Kerwan's critical path; the game's update waits for the copy)
    static const bool capture_w = std::getenv("RAC1_WIIU_CHAIN_CAPTURE_W") == nullptr || std::atoi(std::getenv("RAC1_WIIU_CHAIN_CAPTURE_W")) != 0;
    if (async && capture_w) {
        g_used = true;
        Worker& w = g_worker;
        std::lock_guard<std::mutex> lk(w.m);
        if (w.th.joinable()) {
            g_copying.store(in.start, std::memory_order_release);
            w.pending = std::move(in);
            w.capture_pending = true;
            w.before = g_before.exchange(nullptr);
            __asm__ volatile("mffs %0" : "=f"(w.fpscr));
            w.error = nullptr;
            w.busy = true;
            w.job = true;
            w.cv.notify_all();
            return;
        }
    }
#endif
#if defined(__WIIU__)
    if (auto* const fn = g_before.exchange(nullptr); fn != nullptr) fn();
#endif
    capture(std::move(in), g_capture);
    g_used = true;
    if (!async) {
        g_reader.read(g_capture);
        return;
    }
    Worker& w = g_worker;
    std::lock_guard<std::mutex> lk(w.m);
#if defined(__WIIU__)
    if (!w.th.joinable()) {
        // (the Wii U: the worker on a core of its own - RAC1_WIIU_CHAIN_CORE, default 0; the game thread on core 2, the main thread on
        // core 1 -, -1: any core. Created there: pinned_thread.h)
        const char* ce = std::getenv("RAC1_WIIU_CHAIN_CORE");
        const int core = ce != nullptr ? std::atoi(ce) : 0;
        // ((2026-12-30) its priority there, RAC1_WIIU_CHAIN_PRIO: over the sound's mirror (15, wiiu_audio.cpp), 2 ms of a frame: the picture waits for
        // this reading, and the second core with it, where the voices hold 50 ms. Under what is shared out of the game's step (12): over it, a piece
        // begun was held for the whole of the reading and the game's thread waited for it - Pokitaru's 13th stop at 43 pictures a second, not 58)
        const char* const pe = std::getenv("RAC1_WIIU_CHAIN_PRIO");
        const int prio = pe != nullptr ? std::clamp(std::atoi(pe), 4, 28) : 14;
        w.th.start(core, prio, "MRP chain worker", [&w, core] {
            rac1::prof::thread_name("MRP chain worker");
#if defined(__WIIU__)
            std::printf("[mrp-chain] the chain worker on core %u (RAC1_WIIU_CHAIN_CORE %d)\n", OSGetCoreId(), core);
#else
            (void)core;
#endif
            w.loop();
        });
    }
#if defined(__WIIU__)
    __asm__ volatile("mffs %0" : "=f"(w.fpscr));
#endif
#else
    if (!w.th.joinable()) w.th = std::thread([&w] {
        rac1::prof::thread_name("MRP chain worker");
        w.loop();
    });
#endif
#if defined(__WIIU__)
    g_copying.store(g_capture.still ? g_capture.in.start : 0u, std::memory_order_release);
#endif
    w.error = nullptr;
    w.busy = true;
    w.job = true;
    w.cv.notify_all();
}

// orig: (host) see mrp_chain.h
void mrp_chain_join() {
    RAC1_PROF_ZONE(kChainJoinWait);
    Worker& w = g_worker;
    std::unique_lock<std::mutex> lk(w.m);
    w.cv.wait(lk, [&w] { return !w.busy; });
    if (w.error) {
        std::exception_ptr e = w.error;
        w.error = nullptr;
        std::rethrow_exception(e);
    }
}

// orig: (host) see mrp_chain.h
#if defined(__WIIU__)
#if defined(__WIIU__)
static void live_check_if_armed();
#endif
void mrp_chain_wait_captured() {
#if defined(__WIIU__)
    live_check_if_armed();
    Worker& w = g_worker;
    std::unique_lock<std::mutex> lk(w.m);
    w.cv.wait(lk, [&w] { return !w.capture_pending && !(w.busy && g_capture.still); });  // (still: read where it lies, the reading itself waited for)
#endif
}

#if defined(__WIIU__)
// orig: (host) see mrp_chain.h
void mrp_chain_before_copy(void (*fn)()) { g_before.store(fn); }

// orig: (host) (declared where used: wiiu_gfx.cpp) when the worker's last reading ended, in OSGetTick's units
uint32_t mrp_chain_read_end();
uint32_t mrp_chain_read_end() { return g_read_end.load(std::memory_order_relaxed); }

// orig: (host) see mrp_chain.h
bool mrp_chain_reading() {
    Worker& w = g_worker;
    std::lock_guard<std::mutex> lk(w.m);
    return w.busy;
}

// orig: (host) see mrp_chain.h
bool mrp_chain_busy() { return __atomic_load_n(&g_worker.busy, __ATOMIC_RELAXED); }

// orig: (host) see mrp_chain.h
int mrp_chain_live_mode() {
    static const int mode = std::getenv("RAC1_WIIU_CHAIN_LIVE") != nullptr ? std::atoi(std::getenv("RAC1_WIIU_CHAIN_LIVE")) : 1;
    return mode;
}

// orig: (host) see mrp_chain.h
void mrp_chain_buffer_taken(uint32_t start) {
    constexpr uint32_t kPackets = 0x170000;  // (*(0x1611cc): a packet buffer's size)
    if (start == g_capture.in.start) live_check_if_armed();
    if (const uint32_t at = g_copying.load(std::memory_order_acquire); at != 0 && start != 0 && at - start < kPackets) mrp_chain_wait_captured();
}

// orig: (host) see mrp_chain.h
int mrp_chain_place_mode() {
    static const int mode = mrp_chain_live_mode() != 1 ? 0 : std::getenv("RAC1_WIIU_CHAIN_PLACE") != nullptr ? std::atoi(std::getenv("RAC1_WIIU_CHAIN_PLACE")) : 1;
    return mode;
}

// orig: (host) see mrp_chain.h
void mrp_chain_let_go() {
    if (g_copying.load(std::memory_order_acquire) != 0) mrp_chain_wait_captured();
}

// (testing: the check's frame and level; armed at the start of an update, off at its first wait for the copy or at its end: game thread only)
static bool g_live_armed = false;
static uint64_t g_live_frame = 0;
static int g_live_level = 0;

// orig: (host) see mrp_chain.h
void mrp_chain_live_arm(uint64_t frame, int level) {
    g_live_armed = true;
    g_live_frame = frame;
    g_live_level = level;
}

static void live_check();
static void live_check_if_armed() {
    if (!g_live_armed) return;
    g_live_armed = false;
    live_check();
}
// orig: (host) see mrp_chain.h
void mrp_chain_live_check() { live_check_if_armed(); }

static void live_check() {
    const uint64_t frame = g_live_frame;
    const int level = g_live_level;
    struct Place {
        uint32_t frames = 0, spans = 0, bytes = 0;
        uint64_t last = ~0ull;
    };
    static std::map<uint32_t, Place> places;  // (by 4 KB of the game's memory)
    static uint64_t checked = 0, changed = 0, all_bytes = 0;
    static int told = 0;
    mrp_chain_wait_captured();
    const Capture& c = g_capture;
    if (!g_used || c.spans.empty()) return;
    ++checked;
    bool any = false;
    uint32_t tag = 0;
    for (const std::array<uint32_t, 3>& sp : c.spans) {
        if (sp[2] == 16) tag = sp[0];  // (a tag, or a quadword of data: near enough to tell where in the chain it was)
        if ((sp[0] & kSubFlag) != 0 || sp[2] == 0xffffffffu) continue;
        all_bytes += sp[2];
        const uint8_t* now = static_cast<const uint8_t*>(ee_ram_ptr_read(sp[0]));
        const uint8_t* was = c.bytes.data() + sp[1];
        if (now == nullptr || std::memcmp(now, was, sp[2]) == 0) continue;
        any = true;
        uint32_t first = 0, n = 0;
        for (uint32_t i = 0; i < sp[2]; ++i)
            if (now[i] != was[i]) {
                if (n++ == 0) first = i;
            }
        Place& p = places[(sp[0] + first) >> 12];
        ++p.spans;
        p.bytes += n;
        if (p.last != frame) p.last = frame, ++p.frames;
        if (told < 40 && p.frames <= 2 && p.spans <= 4) {
            ++told;
            std::printf("[chain-live] level %d frame %llu: %08x, %u bytes, asked for near the tag %08x (the chain %08x .. %08x): %u of them changed by the update, "
                        "the first at +%x\n",
                        level, static_cast<unsigned long long>(frame), sp[0], sp[2], tag, c.in.start, c.in.end, n, first);
        }
    }
    if (any) ++changed;
    if (checked % 300 == 0) {
        std::printf("[chain-live] level %d: %llu updates checked, %.0f KB a chain, %llu found something changed", level, static_cast<unsigned long long>(checked),
                    static_cast<double>(all_bytes) / 1024.0 / static_cast<double>(checked), static_cast<unsigned long long>(changed));
        int k = 0;
        for (const auto& [page, p] : places)
            if (k++ < 12) std::printf("; %05x000: %u frames, %u spans, %u bytes", page, p.frames, p.spans, p.bytes);
        std::printf("%s\n", places.size() > 12 ? "; and others" : "");
    }
}
#endif

// orig: (host) see mrp_world_wiiu.inc
void mrp_chain_wait_idle() {
    Worker& w = g_worker;
    std::unique_lock<std::mutex> lk(w.m);
    w.cv.wait(lk, [&w] { return !w.busy; });
}

// orig: (host) see mrp_world_wiiu.inc
bool mrp_chain_is_idle() {
    Worker& w = g_worker;
    std::lock_guard<std::mutex> lk(w.m);
    return !w.busy;
}

// orig: (host) see mrp_chain.h
#endif
const MrpChainFrame& mrp_chain_frame() { return g_reader.frame; }

// orig: (host) see mrp_chain.h
void mrp_chain_clear() {
    mrp_chain_join();
    g_reader.frame.prims.clear();
    g_reader.frame.vu7_batches.clear();
    g_reader.frame.vu7_verts.clear();
#if defined(__WIIU__)
    g_reader.frame.fx_direct.clear();
#endif
    g_reader.frame.fx_mark = g_reader.frame.moby_mark = SIZE_MAX;
    g_reader.frame.fx_external = false;
#if RAC1_WIIU_VIEW
    g_reader.frame.regs_at_ok = false;
#endif
}

// orig: (host) see mrp_chain.h
bool mrp_chain_used() { return g_used; }
// orig: (host) see mrp_chain.h
void mrp_chain_set_used(bool used) { g_used = used; }

// orig: (host) see mrp_chain.h
bool mrp_chain_reading_moby_state() { return t_moby_state; }
#if defined(__WIIU__)
// orig: (host) see mrp_chain.h
bool mrp_chain_start_taken(const void* vu) { return g_reader.direct_taken(vu); }
// orig: (host) see mrp_chain.h
void mrp_chain_memory_settle() { g_reader.uploads().settle(); }
// orig: (host) see mrp_chain.h
void mrp_chain_memory_forget() { g_reader.uploads().forget(); }
#endif

// orig: (host) see mrp_chain.h
uint64_t mrp_chain_gs_reg(uint32_t r) { return g_used ? g_reader.regs[r & 0x7f] : gs::gs_global().reg(r); }

#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
// orig: (host) see mrp_chain.h (this reader runs every program it meets: none left out)
bool mrp_chain_program_unneeded() { return false; }

#endif
// orig: (host) see mrp_chain.h
bool mrp_chain_wanted() {
    static const bool env_off = [] {
        const char* e = std::getenv("RAC1_MRP_CHAIN");
        return e != nullptr && std::atoi(e) == 0;
    }();
    return !env_off && g_moby_renderer == MobyRenderer::kMrp && g_world_mrp && g_mrp_fx && g_mrp_seas;
}

namespace {
uint64_t g_chk_frames = 0, g_chk_bad = 0;
}  // namespace

// orig: (host) see mrp_chain.h
void mrp_chain_check(uint64_t fr, const std::vector<gs::Primitive>& prims, const std::vector<gs::Vu7Batch>& batches,
                     const std::vector<gs::Vu7Vertex>& verts, size_t fx_mark, size_t moby_mark) {
    const MrpChainFrame& f = g_reader.frame;
    // the replica's primitives the MRP draws (the reader keeps only those), and where the marks fall among them
    std::vector<size_t> keep;
    size_t rfx = SIZE_MAX, rmoby = SIZE_MAX;
    for (size_t i = 0; i < prims.size(); ++i) {
        if (i == fx_mark && rfx == SIZE_MAX) rfx = keep.size();
        if (i == moby_mark && rmoby == SIZE_MAX) rmoby = keep.size();
        const gs::Primitive& p = prims[i];
        if (p.fx != 0 && p.fx_id == gs::Gs::kVu7Kicked) continue;
        if (p.fx != 0 && p.sub == 2) continue;
        if (p.moby) continue;
        keep.push_back(i);
    }
    if (fx_mark == prims.size()) rfx = keep.size();
    if (moby_mark == prims.size()) rmoby = keep.size();
    ++g_chk_frames;
    int shown = 0;
    auto bad = [&](const char* what, size_t i) {
        ++g_chk_bad;
        if (shown++ < 4) std::printf("[chain-check] frame %llu: %s at %zu (replica %zu prims kept of %zu, reader %zu)\n", static_cast<unsigned long long>(fr), what, i, keep.size(),
                                     prims.size(), f.prims.size());
    };
    if (keep.size() != f.prims.size()) bad("primitive count", 0);
    if (rfx != f.fx_mark && !(rfx == SIZE_MAX && f.fx_mark == f.prims.size())) bad("fx mark", rfx);
    if (rmoby != f.moby_mark && !(rmoby == SIZE_MAX && f.moby_mark == f.prims.size())) bad("moby mark", rmoby);
    const size_t n = std::min(keep.size(), f.prims.size());
    for (size_t k = 0; k < n; ++k) {
        const gs::Primitive& a = prims[keep[k]];
        const gs::Primitive& b = f.prims[k];
        // (a type-9 primitive's id is its batch's index: the replica's count the batches of the real ranges substitutes stood in for,
        // the reader keeps none of those - the batches themselves are compared below)
        const bool id_ok = a.type == 9 ? (a.fx_id < batches.size() && b.fx_id < f.vu7_batches.size() && batches[a.fx_id].n == f.vu7_batches[b.fx_id].n &&
                                          batches[a.fx_id].first < verts.size() && std::memcmp(&verts[batches[a.fx_id].first], &f.vu7_verts[f.vu7_batches[b.fx_id].first], sizeof(gs::Vu7Vertex)) == 0)
                                       : a.fx_id == b.fx_id;
        if (a.type != b.type || a.fx != b.fx || !id_ok || a.sub != b.sub || a.wide != b.wide || a.layer != b.layer || a.hud != b.hud || a.vu != b.vu) {
            if (shown < 4)
                std::printf("[chain-check]   marks replica type %d fx %u id %u sub %u wide %d layer %d hud %u vu %d | reader type %d fx %u id %u sub %u wide %d layer %d hud %u vu %d\n", a.type, a.fx, a.fx_id, a.sub,
                            a.wide, a.layer, a.hud, a.vu, b.type, b.fx, b.fx_id, b.sub, b.wide, b.layer, b.hud, b.vu);
            bad("primitive marks", k);
            continue;
        }
        if (std::memcmp(&a.st, &b.st, sizeof a.st) != 0) { bad("primitive state", k); continue; }
        if (a.v.size() != b.v.size()) { bad("vertex count", k); continue; }
        bool vd = false;
        for (size_t j = 0; j < a.v.size(); ++j) {
            const gs::Vertex& x = a.v[j];
            const gs::Vertex& y = b.v[j];
            auto fd = [](float p, float q) { return std::memcmp(&p, &q, sizeof p) != 0; };  // (bit for bit: a NaN Q is a NaN on both)
            vd = vd || fd(x.x, y.x) || fd(x.y, y.y) || x.z != y.z || x.r != y.r || x.g != y.g || x.b != y.b || x.a != y.a || fd(x.q, y.q) || fd(x.s, y.s) || fd(x.t, y.t) ||
                 fd(x.u, y.u) || fd(x.v, y.v) || x.fog != y.fog;
        }
        if (vd) {
            if (shown < 4)
                for (size_t j = 0; j < a.v.size(); ++j) {
                    const gs::Vertex& x = a.v[j];
                    const gs::Vertex& y = b.v[j];
                    std::printf("[chain-check]   v%zu replica xy %.2f %.2f z %u rgba %u %u %u %u q %g st %g %g uv %g %g f %u | reader xy %.2f %.2f z %u rgba %u %u %u %u q %g st %g %g uv %g %g f %u\n", j,
                                x.x, x.y, x.z, x.r, x.g, x.b, x.a, x.q, x.s, x.t, x.u, x.v, x.fog, y.x, y.y, y.z, y.r, y.g, y.b, y.a, y.q, y.s, y.t, y.u, y.v, y.fog);
                }
            bad("vertices", k);
            continue;
        }
        if ((a.tex == nullptr) != (b.tex == nullptr) || (a.tex != nullptr && (a.tex->w != b.tex->w || a.tex->h != b.tex->h || a.tex->px != b.tex->px))) bad("texture", k);
        if (a.mip_n != b.mip_n || a.mip_lo != b.mip_lo) bad("mip", k);
    }
    // program 7's batches: the replica's of the real chain and the substitutes (its sub-2 ones are never drawn)
    std::vector<size_t> rb;
    for (size_t i = 0; i < batches.size(); ++i)
        if (batches[i].sub != 2) rb.push_back(i);
    if (rb.size() != f.vu7_batches.size()) bad("vu7 batch count", rb.size());
    for (size_t k = 0; k < std::min(rb.size(), f.vu7_batches.size()); ++k) {
        const gs::Vu7Batch& a = batches[rb[k]];
        const gs::Vu7Batch& b = f.vu7_batches[k];
        bool d = a.n != b.n || a.start != b.start || a.tag != b.tag || a.sub != b.sub || a.mip != b.mip || a.kicked != b.kicked || std::memcmp(&a.st, &b.st, sizeof a.st) != 0 ||
                 std::memcmp(&a.st_fan, &b.st_fan, sizeof a.st_fan) != 0 || std::memcmp(a.m, b.m, sizeof a.m) != 0 || std::memcmp(a.off, b.off, sizeof a.off) != 0 ||
                 a.k != b.k || std::memcmp(a.fog, b.fog, sizeof a.fog) != 0 || std::memcmp(a.clip, b.clip, sizeof a.clip) != 0;
        for (uint32_t j = 0; !d && j < a.n; ++j)
            d = std::memcmp(&verts[a.first + j], &f.vu7_verts[b.first + j], sizeof(gs::Vu7Vertex)) != 0;
        if (!d && ((a.tex == nullptr) != (b.tex == nullptr) || (a.tex != nullptr && a.tex->px != b.tex->px))) d = true;
        if (d && shown < 4)
            std::printf("[chain-check]   batch n %u/%u start %x/%x tag %x/%x sub %u/%u mip %d/%d kicked %zu/%zu eq %d st %d fan %d m %d off %d k %d fog %d clip %d tex %d/%d\n", a.n, b.n, a.start, b.start, a.tag,
                        b.tag, a.sub, b.sub, a.mip, b.mip, a.kicked.size(), b.kicked.size(), a.kicked == b.kicked, std::memcmp(&a.st, &b.st, sizeof a.st) == 0,
                        std::memcmp(&a.st_fan, &b.st_fan, sizeof a.st_fan) == 0, std::memcmp(a.m, b.m, sizeof a.m) == 0, std::memcmp(a.off, b.off, sizeof a.off) == 0, a.k == b.k,
                        std::memcmp(a.fog, b.fog, sizeof a.fog) == 0, std::memcmp(a.clip, b.clip, sizeof a.clip) == 0, a.tex != nullptr, b.tex != nullptr);
        if (d && shown < 2 && a.kicked != b.kicked) {
            std::printf("[chain-check]   kicked replica");
            for (uint8_t x : a.kicked) std::printf(" %u", x);
            std::printf(" | reader");
            for (uint8_t x : b.kicked) std::printf(" %u", x);
            std::printf("\n");
        }
        if (d) bad("vu7 batch", k);
    }
    if (g_chk_frames % 300 == 0 || shown > 0)
        std::printf("[chain-check] %llu frames compared, %llu differences (frame %llu: reader %zu prims, %llu tags, %llu skipped, %llu program runs, %llu flips)\n",
                    static_cast<unsigned long long>(g_chk_frames), static_cast<unsigned long long>(g_chk_bad), static_cast<unsigned long long>(fr), f.prims.size(),
                    static_cast<unsigned long long>(f.tags), static_cast<unsigned long long>(f.skipped_tags), static_cast<unsigned long long>(f.program_runs),
                    static_cast<unsigned long long>(f.flips));
}

}  // namespace rac1
