// orig: (host) The MRP's per-frame scene state for the mobys (see mrp_scene.h).
//
// Sources (all EE memory written by the ported moby pass):
//  - the draw loop's observer (moby_draw.h) gives, per moby drawn, the moby, its chain parts and its
//    skinning record (the 0x10-byte units the loop built on the scratchpad, then sent to the ring);
//  - the pose observer (moby_skin.h) gives the joint matrices on the scratchpad the skinning reads;
//  - the chain (DMA tags + VIF codes in the packet buffer) is decoded into the parts and UNPACKs.
#include <bit>
#include <game/render/mrp_scene.h>
#if defined(__WIIU__)
#include <game/render/vec_room.h>
#if defined(__WIIU__)
#include <game/render/mrp_chain.h>
#endif
#endif
#include <game/camera/cameras.h>
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
#include <game/enhance/advanced.h>
#include <game/ovl/moby_joints.h>
#endif
#include <game/render/mrp_pose_memo.h>
#include <game/render/skins.h>

#include <game/ovl/moby_draw.h>
#if defined(__WIIU__)
#include <game/ovl/moby_pass.h>
#endif
#include <game/ovl/moby_skin.h>
#include <game/ovl/ovl_common.h>
#include <game/ovl/ovl_reloc.h>
#include <runtime/vu/vu_interpreter.h>
#include <jobs/job_pool.h>
#include <profiler/perf_switch.h>

#include <algorithm>
#include <chrono>
#if defined(__WIIU__)
#include <game/render/mrp_moby_backend.inc>
#endif
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <optional>
#include <string>
#if defined(__WIIU__)
#include <runtime/ee/game_thread.h>
#include <runtime/vu/vu0.h>
extern "C" {  // ports/wiiu/game/wiiu_three.h
void rac1_wiiu_pieces_on(void (*piece)(void* with, int which, int core), void* with, int pieces, int sides);
void rac1_wiiu_aside_wait();
void rac1_wiiu_stream(int sides);
void rac1_wiiu_give(void (*piece)(void* with, int which, int core), void* with, int which, int count);
void rac1_wiiu_given_all();
}
#endif

namespace rac1 {

namespace {

constexpr uint32_t SPR = 0x70000000u;

MrpFrame g_frame;
MrpFrame g_shadow_frame, g_kept_frame;
bool g_shadow_valid = false;
size_t g_next_pose = 0;
size_t g_last_pose = ~size_t(0);  // the moby of the pose just seen (on_pose), for the skinning's skip
bool g_have_camera = false;
int g_frame_no = 0;

const bool g_check = std::getenv("RAC1_MRP_SCENE_CHECK") != nullptr;
const bool g_prof = std::getenv("RAC1_FRAME_PROF") != nullptr;
double g_prof_obs_ms = 0, g_prof_decode_ms = 0;
int g_prof_frames = 0;

double now_ms() { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

// (host, RAC1_PERF_SCENE_READS) the observers' reads of EE memory: 1 (default) a range at a time through one pointer (the same
// bytes), 0 a word at a time through the accessors (as before), 2 both, compared (counted, reported)
const int g_reads = [] {
    const char* v = std::getenv("RAC1_PERF_SCENE_READS");
    return v == nullptr ? 1 : std::atoi(v);
}();
uint64_t g_reads_checked = 0, g_reads_differing = 0;
static_assert(sizeof(MrpVec4) == 16 && sizeof(MrpMat4) == 64, "the EE's layout");

// orig: (host) a vector at an EE address
MrpVec4 vec4_at_words(uint32_t a) { return MrpVec4{lwc1(a), lwc1(a + 4), lwc1(a + 8), lwc1(a + 12)}; }
// orig: (host) `n` bytes at `a` (RAM below 64 MB, or a session's RAM, or within the scratchpad) as a pointer for reading;
// null: not plain memory
const uint8_t* range_at(uint32_t a, uint32_t n) {
    const bool spr = a >= 0x70000000u && a - 0x70000000u <= 0x4000u - n;
    const bool ram = a != 0 && a < ee_ram_size() && n <= ee_ram_size() - a;
    return spr || ram ? static_cast<const uint8_t*>(ee_ram_ptr_read(a)) : nullptr;
}
// orig: (host) `n` bytes at `a` into `out` (the observers' copies): see g_reads
void copy_at(void* out, uint32_t a, uint32_t n) {
    const uint8_t* p = g_reads != 0 ? range_at(a, n) : nullptr;
    if (p != nullptr && g_reads == 1) {
        std::memcpy(out, p, n);
        return;
    }
    uint8_t* o = static_cast<uint8_t*>(out);
    for (uint32_t i = 0; i < n; i += 4) {
        const uint32_t w = lwu(a + i);
        std::memcpy(o + i, &w, 4);
    }
    if (p != nullptr) {  // (2: compared)
        ++g_reads_checked;
        if (std::memcmp(o, p, n) != 0) ++g_reads_differing;
    }
}
MrpVec4 vec4_at(uint32_t a) {
    if (g_reads == 0) return vec4_at_words(a);
    MrpVec4 v;
    copy_at(&v, a, 16);
    return v;
}
MrpMat4 mat4_at(uint32_t a) {
    MrpMat4 m;
#if defined(__WIIU__)
#if defined(__WIIU__)
    static_assert(sizeof(MrpMat4) == 64, "four rows of four floats");
    if ((a & 3u) == 0 && a - SPR_BASE <= static_cast<uint32_t>(SPR_SIZE) - 64u) {  // (the scratchpad's words as lwc1 reads them)
        std::memcpy(&m, ee_ram_ptr_read(a), 64);
        return m;
    }
    for (int i = 0; i < 4; ++i) m.r[i] = vec4_at(a + 16 * static_cast<uint32_t>(i));
#else
    if (g_reads != 0) {
        copy_at(&m, a, sizeof m);
        return m;
    }
    for (int i = 0; i < 4; ++i) m.r[i] = vec4_at_words(a + 16 * static_cast<uint32_t>(i));
#endif
    return m;
}

// orig: (host) the GS state of a part's DIRECT (A+D, PACKED: the frame's TEST_1 0x47 / ALPHA_1 0x42) from its GIF packet, `qwc`
// quadwords read by `q(i)` (the quadword's four words): as mrp_moby_renderer.cpp's gif_ad reads it at the draw
template <typename Q>
void gs_resolve(MrpPart& p, uint32_t qwc, Q q) {
    p.gs_resolved = true;
    uint32_t off = 0;
    while (off < qwc) {
        uint32_t w[4];
        q(off, w);
        const uint64_t lo = static_cast<uint64_t>(w[0]) | (static_cast<uint64_t>(w[1]) << 32);
        const uint64_t hi = static_cast<uint64_t>(w[2]) | (static_cast<uint64_t>(w[3]) << 32);
        const uint32_t nloop = lo & 0x7fff, flg = (lo >> 58) & 3, nreg0 = (lo >> 60) & 0xf;
        const uint32_t nreg = nreg0 == 0 ? 16 : nreg0;
        if (flg != 0) break;
        for (uint32_t i = 0; i < nloop; ++i)
            for (uint32_t r = 0; r < nreg; ++r) {
                if (((hi >> (4 * r)) & 0xf) != 0xe) continue;
                uint32_t d[4];
                q(off + 1 + i * nreg + r, d);
                const uint64_t v = static_cast<uint64_t>(d[0]) | (static_cast<uint64_t>(d[1]) << 32);
                const uint32_t reg = d[2] & 0xff;
                if (reg == 0x47) p.test = v, p.has_test = true;
                if (reg == 0x42) p.alpha = v, p.has_alpha = true;
            }
        off += 1 + nloop * nreg;
        if ((lo >> 15) & 1) break;
    }
}
// orig: (host) the same from EE memory at `a`
void gs_resolve_at(MrpPart& p, uint32_t a, uint32_t qwc) {
    gs_resolve(p, qwc, [a](uint32_t i, uint32_t w[4]) {
        for (uint32_t k = 0; k < 4; ++k) w[k] = lwu(a + i * 16 + 4 * k);
    });
}

// orig: (host) the parts the MRP-only draw loop gave (moby_draw.h MobyDrawPart) as decode_chain_to makes them from the chain:
// each MSCAL a part, its model-to-view matrix the latest upload to its buffer (its own, or the one two parts back's), the
// moby's the first upload; appended to `parts`
void direct_parts(uint32_t mi, const MobyDrawPart* dp, uint32_t n, std::vector<MrpPart>& parts, uint32_t unpack_first, uint32_t& first,
                  MrpMat4* model_to_view) {  // (null: not asked for)
    first = static_cast<uint32_t>(parts.size());
    bool have_matrix = false;
    static_assert(sizeof(MrpMat4) == sizeof dp->matrix);
    const uint32_t* last_mat[2] = {nullptr, nullptr};  // (the latest upload to each buffer, where the loop left it)
    vec_room_zeroed(parts, n);
    for (uint32_t k = 0; k < n; ++k) {
        const MobyDrawPart& d = dp[k];
        uint16_t dest;
        if (d.matrix_dest != 0) {
            const int bi = d.matrix_dest == 0x28d ? 1 : 0;
            last_mat[bi] = d.matrix;
            if (!have_matrix) {
                if (model_to_view != nullptr) std::memcpy(model_to_view, d.matrix, sizeof *model_to_view);
                have_matrix = true;
            }
            dest = d.matrix_dest;
        } else if (k >= 2) {
            dest = parts[parts.size() - 2].matrix_dest;
        } else if (k == 1) {
            dest = parts.back().matrix_dest == 0x129 ? 0x28d : 0x129;
        } else {
            dest = 0x129;
        }
        // (made in its place in the list, not built aside and copied in)
        MrpPart& cur = parts.emplace_back();
        cur.moby_index = mi;
        cur.unpack_first = unpack_first;
        cur.mscal = d.mscal;
        cur.matrix_dest = dest;
        const int bi = cur.matrix_dest == 0x28d ? 1 : 0;
        if (last_mat[bi] != nullptr) std::memcpy(&cur.model_to_view, last_mat[bi], sizeof cur.model_to_view);
        if (d.gs_qwc != 0) {
            cur.has_gs_state = true;
            cur.direct_qwc = d.gs_qwc;
        }
        gs_resolve(cur, d.gs_qwc, [&d](uint32_t i, uint32_t w[4]) {
            for (uint32_t j = 0; j < 4; ++j) w[j] = i < 2 ? d.gs[4 * i + j] : 0u;
        });
    }
}
#else
    if (g_reads != 0) {
        copy_at(&m, a, sizeof m);
        return m;
    }
    for (int i = 0; i < 4; ++i) m.r[i] = vec4_at_words(a + 16 * static_cast<uint32_t>(i));
    return m;
}

#endif
// (the draw loop's key of a moby's distance decisions, g_moby_draw_lod, against what the loop then did: its model, its tint's alpha)
uint64_t g_lod_key_bad = 0;

// ---- observers -----------------------------------------------------------------------------

// orig: (host) the draw loop's observer (0x002559c0, at the record's send, 0x256668)
#if defined(__WIIU__)
void decode_record(MrpFrame& f, MrpMoby& m, bool lean);
// ((2026-12-27) RAC1_WIIU_MOBY_LEAN, default 1; 0: every field, as before) a moby given with its parts: only what the drawing reads of it written
// (MrpMoby, mrp_scene.h), and its record without the list of its packets. Not with the checks and the traces that go through all of it
const bool g_moby_lean = [] {
    if (const char* e = std::getenv("RAC1_WIIU_MOBY_LEAN"); e != nullptr && std::atoi(e) == 0) return false;
    for (const char* v : {"RAC1_MRP_CHECK", "RAC1_MRP_SCENE_CHECK", "RAC1_MRP_SCENE_HASH", "RAC1_MRP_TRACE_MOBY", "RAC1_MRP_CLASS_CHECK", "RAC1_WIIU_REPLICA"})
        if (std::getenv(v) != nullptr) return false;
    return true;
}();
// room for one more moby, the lines of the cache of the fields always written zeroed first (vec_room.h), the others not asked for
void moby_room(std::vector<MrpMoby>& v) {
    if (v.capacity() < v.size() + 1) v.reserve(std::max(v.capacity() * 2, v.size() + 1));
    const uintptr_t b = reinterpret_cast<uintptr_t>(v.data() + v.size());
    const auto lines = [b](size_t from, size_t to) {  // (that begin in the moby and end in it)
        for (uintptr_t a = std::max((b + from) & ~uintptr_t{31}, (b + 31u) & ~uintptr_t{31}); a < b + to && a + 32u <= b + sizeof(MrpMoby); a += 32u)
            __asm__ volatile("dcbz 0,%0" : : "r"(a) : "memory");
    };
    lines(0, offsetof(MrpMoby, rot));
    lines(offsetof(MrpMoby, tint), offsetof(MrpMoby, check_first));
}
// the view the loop uses now is the frame's, word by word
bool view_is(const MrpFrame& f) {
    static_assert(offsetof(MrpFrame, view_trans) == offsetof(MrpFrame, view_rows) + 48, "the four rows, one after another");
    const MrpVec4 at = std::bit_cast<MrpVec4>(camera_view().position.value());
    uint32_t a[4], b[4], apart = 0;
    std::memcpy(a, &at, 16);
    std::memcpy(b, &f.cam_pos, 16);
    for (int i = 0; i < 3; ++i) apart |= a[i] ^ b[i];
    const auto* const now = reinterpret_cast<const uint32_t*>(range_at(OV(0x00166cc0), 64));
    const auto* const was = reinterpret_cast<const uint32_t*>(&f.view_rows[0]);
    for (int i = 0; i < 16; ++i) apart |= now[i] ^ was[i];
    return apart == 0;
}
bool job_note(MrpFrame& f, const MrpMoby& m, uint32_t mi);
extern bool g_noting, g_notes_ok, g_stream;
void notes_begin(MrpFrame& f);
void stream_room(MrpFrame& f, size_t bytes, size_t parts);
uint32_t ru(const MrpFrame& f, const MrpMoby& m, uint32_t off);
void on_draw(uint32_t moby, uint32_t chain_begin, uint32_t chain_end, uint32_t ring, uint32_t spr_rec, uint32_t qwords, uint32_t far_lod, uint32_t deferred,
             const MobyDrawPart* parts, uint32_t nparts) {
#else
void on_draw(uint32_t moby, uint32_t chain_begin, uint32_t chain_end, uint32_t ring, uint32_t spr_rec, uint32_t qwords, uint32_t far_lod, uint32_t deferred) {
#endif
    const double t0 = g_prof ? now_ms() : 0.0;
    MrpFrame& f = g_frame;
    // a moby drawn into a render target (the screen globals the texture's size, not the display's)
    const int32_t view_w = lw(0x0013e500), view_h = lw(0x0013e504);
    const bool rt = view_w != static_cast<int32_t>(lhu(0x001518d0)) || view_h != static_cast<int32_t>(lhu(0x001518d2));
    if (!g_have_camera && !rt) {  // the VU1 constant block and the view the loop sends / uses (0x16ca40 x 6, 0x166dc0, 0x166cc0..0x166cf0)
        for (uint32_t i = 0; i < 6; ++i) f.proj[i] = vec4_at(OV(0x0016ca40) + 16 * i);
        f.cam_pos = std::bit_cast<MrpVec4>(camera_view().position.value());
        for (uint32_t i = 0; i < 3; ++i) f.view_rows[i] = vec4_at(OV(0x00166cc0) + 16 * i);
        f.view_trans = vec4_at(OV(0x00166cf0));
        g_have_camera = true;
#if defined(__WIIU__)
        f.view_ok = mrp_moby_view_ok(f);
#endif
    }
#if defined(__WIIU__)
    const bool lean = g_moby_lean && parts != nullptr && !g_moby_pass_mrp_verify && !rt && f.view_ok;
#endif
    // (host, RAC1_PERF_COPIES) made in its place in the frame's list: a moby record is ~650 bytes, built aside and copied in it was a
    // good part of the observer's time (=0: built aside and copied, as before)
    static const bool in_place = std::getenv("RAC1_PERF_COPIES") == nullptr || std::atoi(std::getenv("RAC1_PERF_COPIES")) != 0;
#if defined(__WIIU__)
    static std::optional<MrpMoby> aside;  // (one for all: on the stack its ~600 bytes were made zero for each moby)
#else
    std::optional<MrpMoby> aside;
#endif
#if defined(__WIIU__)
    if (in_place) {
        if (!g_noting) notes_begin(f);
        if (g_stream) stream_room(f, qwords * 16u, nparts);
        moby_room(f.mobys);
    }
    MrpMoby& m = in_place ? f.mobys.emplace_back() : aside.emplace();
    const uint32_t mi = static_cast<uint32_t>(f.mobys.size()) - (in_place ? 1u : 0u);  // (its index in the frame's list)
#else
    MrpMoby& m = in_place ? f.mobys.emplace_back() : aside.emplace();
#endif
#if defined(__WIIU__)
    if (!lean) m.whole();
    if (!rt) m.other_view = !view_is(f);  // (the view the loop uses now against the frame's)
#else
    if (!rt) {  // (the view the loop uses now against the frame's)
        auto same = [](const MrpVec4& a, const MrpVec4& b, size_t n) { return std::memcmp(&a, &b, n) == 0; };
        bool s = same(f.cam_pos, std::bit_cast<MrpVec4>(camera_view().position.value()), 12);
        for (uint32_t i = 0; s && i < 4; ++i) s = same(i < 3 ? f.view_rows[i] : f.view_trans, vec4_at(OV(0x00166cc0) + 16 * i), 16);
        m.other_view = !s;
    }
#endif
    m.moby = moby;
    m.class_ptr = lwu(moby + 0x24);
    m.class_id = lh(moby + 0xa6);
    m.flags = lhu(moby + 0x34);
    m.state = lbu(moby + 0x20);
    m.far_lod = far_lod != 0;
    m.deferred = deferred != 0;
    m.mscal = static_cast<uint16_t>(g_moby_draw_mscal);
    m.lod_key = static_cast<uint16_t>(g_moby_draw_lod);
    if (((g_moby_draw_lod & 0x100u) != 0) != (far_lod != 0)) ++g_lod_key_bad;  // (the key's model is the loop's own)
#if defined(__WIIU__)
    if (!lean)
#endif
    m.noted = g_moby_draw_parts;
    for (int i = 0; i < 3; ++i) m.pos[i] = lwc1(moby + 0x10 + 4 * static_cast<uint32_t>(i));
    m.scale = lwc1(moby + 0x2c);
#if defined(__WIIU__)
    if (!lean)
#endif
    for (uint32_t i = 0; i < 3; ++i) m.rot[i] = vec4_at(moby + 0xc0 + 0x10 * i);
    m.light_set_a = lbu(moby + 0x38);
    m.light_set_b = lbu(moby + 0x39);
    m.light_blend = lbu(moby + 0x3a);
    m.alpha_base = lbu(moby + 0x23);
    if (!rt && skins::clank_class(m.class_id)) {
        int owner = skins::hero_of(moby, m.class_id);
        if (!owner && m.class_id == 419 && lw(OV(0x0015f5c4)) == 2) owner = skins::menu_hero();
        m.skin_owner = static_cast<uint8_t>(owner);
    }
    if (rt) {
        m.rt = true;
        if (m.class_id == 0 || skins::clank_class(m.class_id)) m.skin_owner = static_cast<uint8_t>(skins::menu_hero());
        for (uint32_t i = 0; i < 6; ++i) m.rt_proj[i] = vec4_at(OV(0x0016ca40) + 16 * i);
        m.rt_w = view_w;
        m.rt_h = view_h;
    }
    m.chain_begin = chain_begin;
    m.chain_end = chain_end;
    m.ring = ring;
    m.record_qwords = qwords;
    m.record_first = static_cast<uint32_t>(f.records.size());
#if defined(__WIIU__)
#if defined(__WIIU__)
    const uint32_t nbytes = lean ? std::min(qwords, 0xcu) * 16 : qwords * 16;  // (lean: to the tint, not the list of its packets)
    if ((spr_rec & 3u) == 0 && spr_rec - SPR_BASE < static_cast<uint32_t>(SPR_SIZE) && nbytes <= SPR_SIZE - (spr_rec - SPR_BASE)) {
        // (the scratchpad's words in the host's order, as lwu reads them: one copy, the same bytes; appended, not zeroed first)
        const uint8_t* src = static_cast<const uint8_t*>(ee_ram_ptr_read(spr_rec));
        vec_room_zeroed(f.records, nbytes);
        f.records.insert(f.records.end(), src, src + nbytes);
    } else {
        f.records.resize(f.records.size() + nbytes);
        for (uint32_t i = 0; i < nbytes; i += 4) {
            const uint32_t w = lwu(spr_rec + i);
            std::memcpy(&f.records[m.record_first + i], &w, 4);
        }
    }
#else
    f.records.resize(f.records.size() + static_cast<size_t>(qwords) * 16);
    if (qwords != 0) copy_at(&f.records[m.record_first], spr_rec, qwords * 16);
#endif
    if (parts != nullptr) {  // the MRP-only pass: its parts as the chain would have had them (with the verify: kept aside)
        if (g_moby_pass_mrp_verify) {
            direct_parts(mi, parts, nparts, f.check_parts, 0, m.check_first, &m.check_model_to_view);
            m.check_count = nparts;
        } else {
            m.direct = true;
            // (MrpMoby::one_part: the first alone. The checks and the traces that go through every part: all of them)
            static const bool one = [] {
                if (const char* e = std::getenv("RAC1_WIIU_PARTS_ONE"); e != nullptr && std::atoi(e) == 0) return false;
                for (const char* v : {"RAC1_MRP_CHECK", "RAC1_MRP_SCENE_CHECK", "RAC1_MRP_SCENE_HASH", "RAC1_MRP_TRACE_MOBY", "RAC1_MRP_CLASS_CHECK", "RAC1_WIIU_REPLICA"})
                    if (std::getenv(v) != nullptr) return false;
                return true;
            }();
            m.one_part = one && nparts > 1 && g_moby_draw_parts.groups != 0;
            direct_parts(mi, parts, m.one_part ? 1u : nparts, f.parts, static_cast<uint32_t>(f.unpacks.size()), m.part_first, lean ? nullptr : &m.model_to_view);
            m.part_count = nparts;
        }
    }
    // ((2026-12-27) its record read now, while it and the moby are in the cache: decode_all went back to each of them at the frame's end)
    decode_record(f, m, lean);
    for (uint32_t i = 0; i < 3; ++i) m.sub_now[i] = lbu(moby + 0x90 + i);
    if (!(lean && in_place && job_note(f, m, mi))) {
        g_notes_ok = false;  // (a pass with one that is not noted: shared out as before, or not at all)
        mrp_moby_draw_make(f, m);
    }
    if (m.direct) {
        ++f.chain_run_mobys;
        if (chain_end > chain_begin) {
            MrpChainRun* const r = f.chain_runs.empty() ? nullptr : &f.chain_runs.back();
            if (r != nullptr && !rt && r->rt == 0 && r->last + 1 == chain_begin) {
                r->last = chain_end - 1;
                r->programs += nparts;
            } else {
                f.chain_runs.push_back({chain_begin, chain_end - 1, nparts, rt ? moby : 0u});
            }
        }
    }
#else
    f.records.resize(f.records.size() + static_cast<size_t>(qwords) * 16);
    if (qwords != 0) copy_at(&f.records[m.record_first], spr_rec, qwords * 16);
#endif
    if (!in_place) f.mobys.push_back(m);
    if (g_prof) g_prof_obs_ms += now_ms() - t0;
}

// orig: (host) the pose observer (0x002558e0, after 0x250fe0): the joint matrices the skinning reads
void on_pose(uint32_t rec, uint32_t /*work*/) {
    const double t0 = g_prof ? now_ms() : 0.0;
    MrpFrame& f = g_frame;
    // the skinning goes through the ring in the order the draw loop wrote it
    size_t idx = f.mobys.size();
    if (g_next_pose < f.mobys.size() && f.mobys[g_next_pose].ring == rec && f.mobys[g_next_pose].joint_count == 0) idx = g_next_pose;
    else
        for (size_t i = f.mobys.size(); i-- > 0;)
            if (f.mobys[i].ring == rec && f.mobys[i].joint_count == 0) {
                idx = i;
                break;
            }
    g_last_pose = ~size_t(0);
    if (idx == f.mobys.size()) return;  // (a pose of a record the draw loop did not report: counted by the check)
    g_last_pose = idx;
    g_next_pose = idx + 1;
    MrpMoby& m = f.mobys[idx];
    const int32_t n = lh(rec + 0x10);  // the joint count (0: one identity matrix, 0x250fe0)
    const uint32_t count = n <= 0 ? 1u : static_cast<uint32_t>(n);
    m.joint_first = static_cast<uint32_t>(f.joints.size());
    m.joint_count = count;
#if defined(__WIIU__)
    // (the scratchpad's words in the host's order, as mat4_at reads them: one copy of the whole pose when it fits - ~10,000 matrices a
    // frame on Kerwan, copied one by one twice before)
    static_assert(sizeof(MrpMat4) == 64 && std::is_trivially_copyable_v<MrpMat4>, "the scratchpad's matrices as they are");
    if (count * 64u <= static_cast<uint32_t>(SPR_SIZE)) {
        const MrpMat4* src = static_cast<const MrpMat4*>(ee_ram_ptr_read(SPR));
        // (RAC1_WIIU_POSE_HERE: what the GPU reads of them made now; the joints themselves only for the drop shadows, which read them)
        if (mrp_moby_pose_make(f, m, src, count) && !m.deferred && (m.flags & 0xc00u) == 0 && !mrpm::pose_checking()) {
            m.joint_first = MrpMoby::kNoJoints;
        } else {
            vec_room_zeroed(f.joints, count);
            f.joints.insert(f.joints.end(), src, src + count);
        }
        if (idx < f.shorts.size()) {
            f.shorts[idx].joint_first = m.joint_first;
            f.shorts[idx].joint_count = static_cast<uint16_t>(count);
        }
    } else {
        if (idx < f.shorts.size()) f.shorts[idx].cg = nullptr;
        for (uint32_t j = 0; j < count; ++j) f.joints.push_back(mat4_at(SPR + 0x40 * j));
    }
#else
    if (g_reads != 0) {  // (the matrices at once: 0x40 bytes each, as MrpMat4)
        f.joints.resize(f.joints.size() + count);
        copy_at(&f.joints[m.joint_first], SPR, 0x40 * count);
    } else
        for (uint32_t j = 0; j < count; ++j) f.joints.push_back(mat4_at(SPR + 0x40 * j));
#endif
    if (g_prof) g_prof_obs_ms += now_ms() - t0;
}

// orig: (host) the MRP skip of the skinning (moby_skin.h): the record after `rec` -- the draw loop's record
// is `record_qwords` quadwords in the ring and the next follows it (proved: RAC1_MRP_SKIP=verify runs the skinning too
// and compares what it returns). 0 when the pose seen last was not `rec`'s.
uint32_t skip_next(uint32_t rec) {
    if (g_last_pose >= g_frame.mobys.size()) return 0;
    const MrpMoby& m = g_frame.mobys[g_last_pose];
    if (m.ring != rec || m.record_qwords == 0) return 0;
#if defined(__WIIU__)
    return moby_ring_next(rec + 16 * m.record_qwords);  // (or where the draw loop's second ring begins)
#else
    return rec + 16 * m.record_qwords;
#endif
}
#if defined(__WIIU__)
// ---- the poses beside the game ((2026-12-29) RAC1_WIIU_POSE_ASIDE) ----------------------------
// A pass's poses were 1.4 ms of a step where a level is full of mobys (Kerwan), on the one thread the two other cores wait for in a room. A record is
// read by its own pose alone and nothing of the game reads what comes of it, so the cores share them out: each takes the next few that nobody has,
// works in a room of its own (moby_joints_pose_aside) and leaves the matrices where the drawing reads them. The game's thread goes on with the
// frame's drawing meanwhile, and takes its part once it waits for them (moby_poses_wait). It sets the scene's marks first, in the scene's order, and
// poses two kinds itself as before, on the scratchpad: Ratchet's records (111 joints), for the turn of his legs (advanced_pose_hook), and those with
// a drop shadow, whose shapes are taken from the joints as soon as the pass is over (mrp_shadows.cpp). The scratchpad's joints are not the ones the
// original leaves there: nothing reads them after the pass (moby_pose_pairs.h).
// =0: every pose one after another, here; =2 (testing): that too, and the others' joints compared with it bit by bit
// ((2026-12-30) RAC1_WIIU_DRAW_ASIDE) What the drawing reads of a moby besides its matrices - its MrpMobyShort, its contexts, its matrices' place - was
// made by the draw loop and by the walk that shares the poses out: 1.7 ms of a step at the second Veldin's first place (344 mobys), each moby's
// lines of the cache asked for three times by the game's thread. Now the draw loop notes the moby, and who poses it makes all of it first.
// =0: as before; =2 (testing): made again by the game's thread once all are done, and compared
// ((2026-12-30) RAC1_WIIU_POSE_STREAM) ... and they begin while the draw loop still goes. Begun once it was over, the two other cores - idle for
// most of the second half of a step - had 4,700 joints to do in the time the game's thread takes for the particles and the glows: it did a part of
// them itself, then waited: 2.2 ms of a step at the same place. Now the notes are given in groups as they come (rac1_wiiu_give), and what is left at
// the end is the last few. The scene's lists stand still meanwhile: when one has no room left for the next moby the loop waits for what is given
// (stream_room), and goes on with more. Not for a pass whose last one was small, which is shared out at its end, or not at all, as before.
// =0: never; =2 (testing): each matrix made again by the game's thread, and compared
struct PoseJob {
    uint32_t rec = 0, moby = 0;            // the record, and its moby's place in the scene
    uint32_t joints = MrpMoby::kNoJoints;  // its joints' place in the scene's, when somebody wants them
    uint16_t count = 0;
    bool own = false;     // the game's thread's
    bool failed = false;  // (one moby_joints_pose_aside leaves)
    bool make = false;    // its MrpMobyShort and its place are still to be made
    bool keep = false;    // (its joints wanted, whatever its place)
    MrpPosePlace place;   // its matrices', when it has them
};
std::vector<PoseJob> g_jobs;
std::vector<uint32_t> g_job_pieces;  // each piece's first job, and the last one's end
bool g_jobs_out = false;
double g_jobs_fpscr = 0.0;          // the game's thread's float rules, the others' while they pose
std::vector<MrpMat4> g_jobs_check;  // (=2) the jobs' joints, made here
bool g_noting = false;              // g_jobs are the notes of a pass under way
bool g_notes_ok = false;            // ... every moby of it so far, one record after another
uint32_t g_notes_next = 0, g_notes_joints = 0;
// (the joints of a noted moby that finds no place for its matrices: few, and nobody knows them before)
constexpr uint32_t kSpareJoints = 256;
uint32_t g_spare_first = 0, g_spare_used = 0, g_jobs_failed = 0;
bool g_spare = false;
constexpr uint32_t kStreamFrom = 1200;  // (the last pass's joints from which this one's are given as they come)
bool g_stream = false;                  // this pass's are
uint32_t g_group_joints = 0;            // ... those noted and not given yet
uint32_t g_keep_next = 0;               // ... the next joints somebody wants (the drop shadows): room for them in the scene's list
std::vector<uint32_t> g_jobs_own;       // ... the game's thread's
struct {
    uint32_t joints = 0, keep = 0;
    size_t mobys = 0, bytes = 0, parts = 0;
} g_last_pass;
struct {
    uint32_t passes = 0, jobs = 0, joints = 0, own = 0, left = 0, compared = 0, differ = 0, second = 0, noted = 0, made = 0, made_differ = 0;
    uint32_t streams = 0, grown = 0, undone = 0, again = 0, again_differ = 0;
    double begun = 0.0, wait = 0.0;
} g_jobs_log;
int aside_mode() {
    static const int m = std::getenv("RAC1_WIIU_POSE_ASIDE") == nullptr ? 1 : std::atoi(std::getenv("RAC1_WIIU_POSE_ASIDE"));
    return m;
}
bool aside_logs() {
    static const bool on = aside_mode() == 2 || (std::getenv("RAC1_WIIU_TIMING") != nullptr && std::atoi(std::getenv("RAC1_WIIU_TIMING")) != 0);
    return on;
}
class FloatRules {  // `fpscr`'s on this thread while it lives
public:
    explicit FloatRules(double fpscr) {
        __asm__ volatile("mffs %0" : "=f"(was_) : : "memory");
        __asm__ volatile("mtfsf 0xff, %0" : : "f"(fpscr) : "memory");
    }
    ~FloatRules() { __asm__ volatile("mtfsf 0xff, %0" : : "f"(was_) : "memory"); }
    FloatRules(const FloatRules&) = delete;
    FloatRules& operator=(const FloatRules&) = delete;

private:
    double was_ = 0.0;
};
void pose_to_scene(const PoseJob& j, const void* joints) {
    if (j.place.out != nullptr) mrp_moby_pose_fill(j.place, static_cast<const MrpMat4*>(joints), j.count);
    if (j.joints != MrpMoby::kNoJoints) std::memcpy(static_cast<void*>(&g_frame.joints[j.joints]), joints, j.count * sizeof(MrpMat4));
}
int draw_aside_mode() {
    static const int m = std::getenv("RAC1_WIIU_DRAW_ASIDE") == nullptr ? 1 : std::atoi(std::getenv("RAC1_WIIU_DRAW_ASIDE"));
    return m;
}
bool aside_can() {
    return aside_mode() != 0 && g_moby_poses_awaited && !g_prof && game_thread::on_game_thread() && moby_joints_aside_ok() && !g_moby_pass_shadow_run && !g_moby_pose_memo.fill &&
           g_moby_mrp_skip && (g_moby_mrp_skip_parts & 1) != 0 && !g_moby_mrp_skip_verify && g_moby_pose_observer == on_pose && g_moby_skip_next == skip_next;
}
int stream_mode() {
    static const int m = std::getenv("RAC1_WIIU_POSE_STREAM") == nullptr ? 1 : std::atoi(std::getenv("RAC1_WIIU_POSE_STREAM"));
    return m;
}
void poses_piece(void*, int which, int core);
// (not on the first core while the frame's chain is read there: a picture waits for that reading, and the second core for both.
// RAC1_WIIU_POSE_CORES: 1 the first alone, 2 the second alone, 3 both; 0, the default: as said)
int pose_sides() {
    static const int cores = std::getenv("RAC1_WIIU_POSE_CORES") != nullptr ? std::atoi(std::getenv("RAC1_WIIU_POSE_CORES")) & 3 : 0;
    return cores != 0 ? cores : mrp_chain_reading() ? 2 : 3;
}
// orig: (host) the pass that begins: its poses given as it goes, if the last one's were many
void stream_begin(MrpFrame& f) {
    const auto& L = g_last_pass;
    g_stream = stream_mode() != 0 && L.joints >= kStreamFrom && aside_mode() == 1 && !mrpm::pose_checking();
    if (!g_stream) return;
    f.mobys.reserve(f.mobys.size() + L.mobys + L.mobys / 4 + 16);
    f.shorts.reserve(f.mobys.capacity());
    f.records.reserve(f.records.size() + L.bytes + L.bytes / 4 + 4096);
    f.parts.reserve(f.parts.size() + L.parts + L.parts / 4 + 64);
    g_jobs.reserve(f.mobys.capacity());
    g_jobs_own.clear();
    g_job_pieces.reserve(512);
    g_job_pieces.assign(1, 0u);
    g_group_joints = 0;
    g_spare = false;
    g_spare_first = static_cast<uint32_t>(f.joints.size());
    g_spare_used = g_jobs_failed = 0;
    g_keep_next = g_spare_first + kSpareJoints;
    vec_resize_raw(f.joints, g_keep_next + L.keep + L.keep / 4 + 256);  // (each written by who poses it)
    __asm__ volatile("mffs %0" : "=f"(g_jobs_fpscr) : : "memory");
    g_jobs_out = true;
    if (aside_logs()) g_jobs_log.begun = now_ms();
    ++g_jobs_log.streams;
    const int sides = pose_sides();
    g_jobs_log.second += sides == 2 ? 1u : 0u;
    rac1_wiiu_stream(sides);
}
// orig: (host) ... the draw loop is about to write one more moby: the lists where they are, or nobody reading them
void stream_room(MrpFrame& f, size_t bytes, size_t parts) {
    if (f.mobys.size() < f.mobys.capacity() && f.shorts.size() < f.shorts.capacity() && f.records.capacity() - f.records.size() >= bytes &&
        f.parts.capacity() - f.parts.size() >= parts && g_jobs.size() < g_jobs.capacity())
        return;
    rac1_wiiu_aside_wait();
    ++g_jobs_log.grown;
    f.mobys.reserve(f.mobys.size() * 3 / 2 + 16);
    f.shorts.reserve(f.mobys.capacity());
    f.records.reserve(f.records.size() * 3 / 2 + bytes);
    f.parts.reserve(f.parts.size() * 3 / 2 + parts);
    g_jobs.reserve(f.mobys.capacity());
}
// orig: (host) ... the joints somebody wants of a moby: their place in the scene's list
uint32_t stream_joints(MrpFrame& f, uint32_t count) {
    if (g_keep_next + count > f.joints.size()) {
        rac1_wiiu_aside_wait();
        ++g_jobs_log.grown;
        f.joints.resize(f.joints.size() * 3 / 2 + count);
    }
    const uint32_t at = g_keep_next;
    g_keep_next += count;
    return at;
}
// orig: (host) ... the mobys noted since the last ones given
void stream_give() {
    const uint32_t from = g_job_pieces.back(), to = static_cast<uint32_t>(g_jobs.size());
    if (from == to) return;
    if (g_job_pieces.size() == g_job_pieces.capacity()) rac1_wiiu_aside_wait();
    g_job_pieces.push_back(to);
    g_group_joints = 0;
    rac1_wiiu_stream(pose_sides());  // (the first core joins in once the chain is read)
    rac1_wiiu_give(poses_piece, nullptr, static_cast<int>(g_job_pieces.size()) - 2, 1);
}
// orig: (host) a pass begins: its first moby is about to be written
void notes_begin(MrpFrame& f) {
    if (g_jobs_out) return;
    g_jobs.clear();
    g_noting = true;
    g_notes_joints = 0;
    g_notes_ok = draw_aside_mode() != 0 && aside_can();
    if (g_notes_ok) stream_begin(f);
}
// orig: (host) the moby the draw loop just wrote, the scene's last, left to who poses it; false: it is to be made here
bool job_note(MrpFrame& f, const MrpMoby& m, uint32_t mi) {
    if (!g_noting || !g_notes_ok) return false;
    if (!g_jobs.empty() && m.ring != moby_ring_next(g_notes_next)) return false;  // (asked now: the second ring begins with this record, if it does)
    const int32_t n = m.record_qwords < 2 ? -1 : static_cast<int16_t>(ru(f, m, 0x10) & 0xffffu);
    if (n < 0 || n > 0xff || !mrp_moby_draw_open(f, m)) return false;
    g_notes_next = m.ring + 16 * m.record_qwords;
    vec_room_zeroed(g_jobs, 1);
    PoseJob& j = g_jobs.emplace_back();
    j.rec = m.ring;
    j.moby = mi;
    j.count = static_cast<uint16_t>(n == 0 ? 1 : n);  // (0: one identity matrix, 0x250fe0)
    j.own = n == 111 || m.deferred;
    j.keep = m.deferred || (m.flags & 0xc00u) != 0;
    j.make = true;
    g_notes_joints += j.count;
    if (!g_stream) return true;
    if (j.own) {
        g_jobs_own.push_back(static_cast<uint32_t>(g_jobs.size() - 1));
    } else if (j.keep) {  // (with the marks the drop shadows look for)
        j.joints = stream_joints(f, j.count);
        f.mobys[mi].joint_first = j.joints;
        f.mobys[mi].joint_count = j.count;
    }
    g_group_joints += j.own ? 0u : j.count + 8u;
    if (g_group_joints >= 192) stream_give();
    return true;
}
// ... a pass that is not shared out after all: its noted mobys' made here
void notes_here(MrpFrame& f) {
    if (g_stream) {  // (... though some are posed: as if they were not)
        rac1_wiiu_aside_wait();
        g_jobs_out = g_stream = false;
        g_last_pass.joints = 0;  // (nor the next pass's, then)
        ++g_jobs_log.undone;
        for (PoseJob& j : g_jobs) {
            MrpMoby& m = f.mobys[j.moby];
            MrpMobyShort& s = f.shorts[j.moby];
            m.joint_first = MrpMoby::kNoJoints;
            m.joint_count = 0;
            m.mats = nullptr;
            s = MrpMobyShort{};
            s.moby = m.moby;
            s.class_id = m.class_id;
        }
        f.joints.resize(g_spare_first);
    }
    for (PoseJob& j : g_jobs)
        if (j.make) mrp_moby_draw_fill(f, f.mobys[j.moby], f.shorts[j.moby]);
    g_jobs.clear();
}
// ... one of them, by the core that poses it
void job_make(PoseJob& j) {
    MrpFrame& f = g_frame;
    MrpMoby& m = f.mobys[j.moby];
    MrpMobyShort& s = f.shorts[j.moby];
    mrp_moby_draw_fill(f, m, s);
    if (!mrp_moby_pose_place(f, m, j.place) && j.joints == MrpMoby::kNoJoints) {
        const uint32_t at = __atomic_fetch_add(&g_spare_used, static_cast<uint32_t>(j.count), __ATOMIC_RELAXED);
        if (at + j.count <= kSpareJoints) j.joints = g_spare_first + at;
    }
    m.joint_first = s.joint_first = j.joints;
    m.joint_count = s.joint_count = j.count;
}
void poses_piece(void*, int which, int core) {
    const FloatRules rules(g_jobs_fpscr);
    for (uint32_t i = g_job_pieces[static_cast<size_t>(which)]; i != g_job_pieces[static_cast<size_t>(which) + 1]; ++i) {
        PoseJob& j = g_jobs[i];
        if (j.own) continue;
        if (j.make) job_make(j);
        const void* const p = j.place.out != nullptr || j.joints != MrpMoby::kNoJoints ? moby_joints_pose_aside(j.rec, core) : nullptr;
        if (p != nullptr) {
            pose_to_scene(j, p);
        } else {
            j.failed = true;
            __atomic_fetch_add(&g_jobs_failed, 1u, __ATOMIC_RELAXED);
        }
    }
    __asm__ volatile("sync" : : : "memory");  // (the matrices are out of this core's cache: mrpm::pose_fill)
}
// orig: (host) the end of a pass whose poses were given as it went: the last of them, and the game's thread's own
void stream_end(MrpFrame& f, uint32_t rec, uint32_t work) {
    stream_give();
    rac1_wiiu_given_all();
    if (lw(OV(0x0015f5c4)) != 0) advanced_pose_hook(rec);  // (outside play it only drops the turn, at any record)
    for (const uint32_t i : g_jobs_own) {
        PoseJob& j = g_jobs[i];
        MrpMoby& m = f.mobys[j.moby];
        MrpMobyShort& s = f.shorts[j.moby];
        mrp_moby_draw_fill(f, m, s);
        if (!mrp_moby_pose_place(f, m, j.place) || j.keep) j.joints = stream_joints(f, j.count);
        m.joint_first = s.joint_first = j.joints;
        s.joint_count = j.count;
        moby_joints_pose(j.rec, work);
        g_next_pose = j.moby;  // (where the hook's search begins: one not posed yet, mrp_scene_pose_slot)
        advanced_pose_hook(j.rec);
        m.joint_count = j.count;
        pose_to_scene(j, ee_ram_ptr_read(SPR));
        ++g_jobs_log.own;
    }
}
bool poses_aside(uint32_t rec, uint32_t work) {
    const int mode = aside_mode();
    MrpFrame& f = g_frame;
    const bool noting = g_noting;
    g_noting = false;
    if (!aside_can()) {
        if (noting) notes_here(f);
        return false;
    }
    size_t at = g_next_pose;
    uint32_t joints = 0;
    // (the draw loop's notes: each moby of the pass, one record after another, from this one to the ring's end)
    const bool noted = noting && g_notes_ok && g_jobs.front().rec == rec && g_jobs.front().moby == at && at + g_jobs.size() == f.mobys.size() &&
                       lw(moby_ring_next(g_notes_next)) == 0;
    if (noted) {
        at += g_jobs.size();
        joints = g_notes_joints;
        const MrpMoby& first = f.mobys[g_jobs.front().moby];
        g_last_pass = {joints, g_stream ? g_keep_next - g_spare_first : joints / 4, g_jobs.size(), f.records.size() - first.record_first, f.parts.size() - first.part_first};
        if (g_stream) {
            stream_end(f, rec, work);
            g_jobs_log.jobs += static_cast<uint32_t>(g_jobs.size());
            g_jobs_log.joints += joints;
            ++g_jobs_log.noted;
            g_next_pose = at;
            g_last_pose = at - 1;
            return true;
        }
        if (joints < 400) {
            notes_here(f);
            return false;
        }
    } else {
        if (noting) notes_here(f);
        moby_poses_wait();
        g_jobs.clear();
    }
    // the ring's records beside the scene's mobys, both in the draw loop's order (skip_next's walk); any other order: as before
    for (uint32_t r = rec; !noted && lw(r) != 0; ++at) {
        if (at >= f.mobys.size()) return false;
        const MrpMoby& m = f.mobys[at];
        const int32_t n = lh(r + 0x10);
        if (m.ring != r || m.joint_count != 0 || m.record_qwords == 0 || n < 0 || n > 0xff) return false;
        PoseJob& j = g_jobs.emplace_back();
        j.rec = r;
        j.moby = static_cast<uint32_t>(at);
        j.count = static_cast<uint16_t>(n == 0 ? 1 : n);  // (0: one identity matrix, 0x250fe0)
        j.own = n == 111 || m.deferred;
        joints += j.count;
        r = moby_ring_next(r + 16 * m.record_qwords);
    }
    if (joints < 400) return false;  // (sooner done than shared out)
    if (lw(OV(0x0015f5c4)) != 0) advanced_pose_hook(rec);  // (outside play it only drops the turn, at any record)
    size_t end = f.joints.size();
    for (PoseJob& j : g_jobs) {  // (on_pose's marks)
        if (j.make && !j.own) {  // (who poses it sets them; its joints' room alone is found here, for the shadows' with the marks they look for)
            if (!j.keep && mode != 2 && !mrpm::pose_checking()) continue;
            j.joints = static_cast<uint32_t>(end);
            end += j.count;
            f.mobys[j.moby].joint_first = j.joints;
            f.mobys[j.moby].joint_count = j.count;
            continue;
        }
        MrpMoby& m = f.mobys[j.moby];
        if (j.make) mrp_moby_draw_fill(f, m, f.shorts[j.moby]);
        if (!mrp_moby_pose_place(f, m, j.place) || m.deferred || (m.flags & 0xc00u) != 0 || mode == 2 || mrpm::pose_checking()) {
            j.joints = static_cast<uint32_t>(end);
            end += j.count;
        }
        m.joint_first = j.joints;
        if (!j.own) m.joint_count = j.count;  // (the hook looks for one not posed yet: mrp_scene_pose_slot)
        if (j.moby < f.shorts.size()) {
            f.shorts[j.moby].joint_first = j.joints;
            f.shorts[j.moby].joint_count = j.count;
        }
    }
    g_spare = noted;
    g_spare_first = static_cast<uint32_t>(end);
    g_spare_used = g_jobs_failed = 0;
    if (noted) end += kSpareJoints;
    vec_resize_raw(f.joints, end);  // (each written by who poses it)
    g_job_pieces.assign(1, 0u);
    uint32_t in_piece = 0;
    for (size_t i = 0; i < g_jobs.size(); ++i) {
        in_piece += g_jobs[i].own ? 0u : g_jobs[i].count + (g_jobs[i].make ? 8u : 0u);  // (what else is made of it: as long as so many joints)
        if (in_piece < 192 && i + 1 != g_jobs.size()) continue;
        g_job_pieces.push_back(static_cast<uint32_t>(i + 1));
        in_piece = 0;
    }
    __asm__ volatile("mffs %0" : "=f"(g_jobs_fpscr) : : "memory");
    g_jobs_out = true;
    if (aside_logs()) g_jobs_log.begun = now_ms();
    const int sides = pose_sides();
    g_jobs_log.second += sides == 2 ? 1u : 0u;
    rac1_wiiu_pieces_on(poses_piece, nullptr, static_cast<int>(g_job_pieces.size()) - 1, sides);
    g_jobs_check.clear();
    for (PoseJob& j : g_jobs) {
        if (!j.own && mode != 2) continue;
        moby_joints_pose(j.rec, work);
        const auto* const here = static_cast<const MrpMat4*>(ee_ram_ptr_read(SPR));
        if (j.own) {
            g_next_pose = j.moby;  // (where the hook's search begins)
            advanced_pose_hook(j.rec);
            f.mobys[j.moby].joint_count = j.count;
            pose_to_scene(j, here);
            ++g_jobs_log.own;
        }
        if (mode == 2) g_jobs_check.insert(g_jobs_check.end(), here, here + j.count);
    }
    g_jobs_log.jobs += static_cast<uint32_t>(g_jobs.size());
    g_jobs_log.joints += joints;
    g_jobs_log.noted += noted ? 1u : 0u;
    g_next_pose = at;
    g_last_pose = at - 1;
    return true;
}
// (testing, RAC1_WIIU_DRAW_ASIDE=2) the noted mobys' made again here, and what the drawing reads of them compared
void notes_check(MrpFrame& f, uint32_t& n, uint32_t& differ) {
    for (const PoseJob& j : g_jobs) {
        if (!j.make || j.own) continue;
        const MrpMobyShort& s = f.shorts[j.moby];
        MrpMobyShort t;
        t.moby = s.moby;
        t.class_id = s.class_id;
        mrp_moby_draw_fill(f, f.mobys[j.moby], t);
        const auto same_block = [](const void* a, const void* b) { return a == nullptr || b == nullptr ? a == b : std::memcmp(a, b, sizeof(mrpm::CtxBlock)) == 0; };
        const bool same = t.cg == s.cg && (t.cg == nullptr || (same_block(t.block, s.block) && same_block(t.block_sub, s.block_sub) && t.test == s.test && t.alpha == s.alpha &&
                                                                std::memcmp(t.a, s.a, sizeof t.a) == 0 && t.past == s.past && t.lod == s.lod && t.state == s.state && t.part == s.part));
        ++n;
        if (same) continue;
        if (++differ <= 8) std::printf("[mrp] a noted moby's DIFFERS: %08x class %d, class known %d %d, blocks %p %p, lod %u %u, state %u %u\n", s.moby, s.class_id, s.cg != nullptr, t.cg != nullptr, s.block, t.block, s.lod, t.lod, s.state, t.state);
    }
}
// (testing, RAC1_WIIU_POSE_STREAM=2) each pose given while the loop went, made again now that it is over
void stream_check(uint32_t& n, uint32_t& differ) {
    static float* const room = static_cast<float*>(std::aligned_alloc(256, 256 * 1024));
    for (const PoseJob& j : g_jobs) {
        if (j.own || j.failed || j.place.out == nullptr) continue;
        const uint32_t bytes = mrpm::pose_bytes(*j.place.mesh);
        const void* const p = bytes <= 256 * 1024 ? moby_joints_pose_aside(j.rec, 0) : nullptr;
        if (p == nullptr) continue;
        MrpPosePlace at = j.place;
        at.out = room;
        mrp_moby_pose_fill(at, static_cast<const MrpMat4*>(p), j.count);
        ++n;
        if (std::memcmp(room, j.place.out, bytes) == 0 && (j.joints == MrpMoby::kNoJoints || std::memcmp(&g_frame.joints[j.joints], p, j.count * sizeof(MrpMat4)) == 0)) continue;
        if (++differ <= 8) std::printf("[mrp] a pose given early DIFFERS: record %08x, moby %08x, %u joints\n", j.rec, g_frame.mobys[j.moby].moby, j.count);
    }
}
// a record moby_joints_pose_aside leaves: posed here after all, the scratchpad and the VU0's registers put back after it
void pose_left(const PoseJob& j) {
    alignas(32) static uint8_t kept[SPR_SIZE];
    void* const spr = ee_ram_ptr(SPR);
    const auto regs_kept = vu0::global().st;
    std::memcpy(kept, spr, sizeof kept);
    moby_joints_pose(j.rec, lwu(OV(0x0015f5fc)));
    pose_to_scene(j, spr);
    std::memcpy(spr, kept, sizeof kept);
    vu0::global().st = regs_kept;
    ++g_jobs_log.left;
}
#endif

// ---- chain decoding ------------------------------------------------------------------------

// orig: (host) the bytes of data a VIF code takes (the cycle setting cl / wl); -1 unknown
int64_t vif_bytes(uint32_t code, uint32_t cl, uint32_t wl) {
    const uint32_t cmd = (code >> 24) & 0x7f, num = (code >> 16) & 0xff;
    if (cmd == 0x20) return 4;
    if (cmd == 0x30 || cmd == 0x31) return 16;
    if (cmd == 0x4a) return static_cast<int64_t>(num == 0 ? 256 : num) * 8;
    if (cmd == 0x50 || cmd == 0x51) return static_cast<int64_t>((code & 0xffff) == 0 ? 65536 : (code & 0xffff)) * 16;
    if (cmd >= 0x60) {
        const uint32_t vn = (cmd >> 2) & 3, vl = cmd & 3;
        uint32_t cnt = num == 0 ? 256 : num;
        if (wl == 0) wl = 1;
        if (wl > cl) cnt = cl * (cnt / wl) + std::min(cnt % wl, cl);
        const uint32_t bits = (vn == 3 && vl == 3) ? 16 : (32u >> vl) * (vn + 1);
        return static_cast<int64_t>(((cnt * bits + 31) / 32) * 4);
    }
    return 0;
}

// the end of the EE memory a chain may be in: the game's 32 MB (a session's: its RAM, ee_game_ram_end), or the host's
// 64 MB while the moby shadow run's chain is decoded (its packets in the host region mrp_lod gives it; a session's: its RAM)
uint32_t g_ram_end = 0x02000000u;

struct DecodeStats {
    uint64_t chains = 0, tags = 0, overruns = 0, open_parts = 0, unusual_vif = 0, guard = 0, bad_tags = 0;
} g_dec;

// orig: (host) decodes one moby's chain parts [chain_begin, chain_end): DMA tags (CNT / NEXT / REF / REFS / END) and the VIF
// codes in their VIF words and payloads; its parts and unpacks appended to `parts` / `unpacks` (the moby's part_first and its
// parts' unpack_first index them: the frame's own, or a job's chunk's, merged into the frame after: decode_all)
void decode_chain_to(MrpMoby& m, uint32_t mi, std::vector<MrpPart>& parts, std::vector<MrpUnpack>& unpacks, DecodeStats& dec) {
    ++dec.chains;
    m.part_first = static_cast<uint32_t>(parts.size());
    MrpPart cur;
    cur.unpack_first = static_cast<uint32_t>(unpacks.size());
    cur.moby_index = mi;
    uint32_t cl = 1, wl = 1;
    bool have_matrix = false;
    MrpMat4 last_mat[2];  // the matrices uploaded to 0x129 / 0x28d so far
    bool have_last[2] = {false, false};
    uint16_t own_dest = 0;
    uint32_t a = m.chain_begin;
    for (int guard = 0; a < m.chain_end; ++guard) {
        if (guard > 4096) {
            ++dec.guard;
            break;
        }
        ++dec.tags;
        if (a > g_ram_end - 16 && (a < 0x70000000u || a > 0x70004000u - 16)) {  // (a NEXT's garbage address: see below)
            ++dec.bad_tags;
            break;
        }
        const uint32_t w0 = lwu(a), w1 = lwu(a + 4);
        const uint32_t id = (w0 >> 28) & 7, qwc = w0 & 0xffff;
        uint32_t payload = 0, next = 0;
        bool end = false;
        switch (id) {
        case 0: payload = w1; end = true; break;           // REFE
        case 1: payload = a + 16; next = a + 16 + qwc * 16; break;  // CNT
        case 2: payload = a + 16; next = w1; break;        // NEXT
        case 3: case 4: payload = w1; next = a + 16; break;  // REF / REFS
        default: payload = a + 16; end = true; break;      // END and the rest
        }
        // (the chain overwritten before the frame's end: the vendor screens' draw 0x2a02b0 kicks the frame
        // itself, then stores the frame's image (0x1f99c0) over the packet buffer, so a tag read here may be pixels)
        const uint64_t span = static_cast<uint64_t>(payload) + static_cast<uint64_t>(qwc) * 16;
        const bool ram = span <= g_ram_end, spr = payload >= 0x70000000u && span <= 0x70004000u;
        if (!ram && !spr) {
            ++dec.bad_tags;
            break;
        }
        int64_t left = static_cast<int64_t>(qwc) * 16;
        bool took = false;  // a UNPACK / DIRECT took its data from this tag's payload
        auto take = [&](int64_t bytes) -> uint32_t {
            const uint32_t at = payload;
            if (bytes > left) {
                ++dec.overruns;
                bytes = left;
            }
            payload += static_cast<uint32_t>(bytes);
            left -= bytes;
            took = true;
            return at;
        };
        auto vif = [&](uint32_t c) {
            const uint32_t cmd = (c >> 24) & 0x7f, imm = c & 0xffff, num = (c >> 16) & 0xff;
            if (cmd == 1) {
                cl = imm & 0xff;
                wl = (imm >> 8) & 0xff;
            } else if (cmd == 0x14 || cmd == 0x15 || cmd == 0x17) {  // MSCAL / MSCALF / MSCNT: the part ends
                cur.mscal = static_cast<uint16_t>(imm);
                {
                    const uint32_t pi = static_cast<uint32_t>(parts.size()) - m.part_first;  // the part's index in the moby
                    if (own_dest != 0) cur.matrix_dest = own_dest;
                    else if (pi >= 2) cur.matrix_dest = parts[parts.size() - 2].matrix_dest;
                    else if (pi == 1) cur.matrix_dest = parts[parts.size() - 1].matrix_dest == 0x129 ? 0x28d : 0x129;
                    else cur.matrix_dest = 0x129;
                    const int bi = cur.matrix_dest == 0x28d ? 1 : 0;
                    if (have_last[bi]) cur.model_to_view = last_mat[bi];
                    own_dest = 0;
                }
                cur.unpack_count = static_cast<uint32_t>(unpacks.size()) - cur.unpack_first;
                parts.push_back(cur);
                cur = MrpPart();
                cur.unpack_first = static_cast<uint32_t>(unpacks.size());
                cur.moby_index = mi;
            } else if (cmd == 0x50 || cmd == 0x51) {  // DIRECT / DIRECTHL: the GS state packet
                const int64_t b = vif_bytes(c, cl, wl);
                cur.has_gs_state = true;
                cur.direct_qwc = static_cast<uint32_t>(b / 16);
                cur.direct_data = take(b);
            } else if (cmd >= 0x60) {
                MrpUnpack u;
                u.cmd = static_cast<uint8_t>(cmd);
                u.tops = (imm & 0x8000) != 0;
                u.usn = (imm & 0x4000) != 0;
                u.dest = static_cast<uint16_t>(imm & 0x3ff);
                u.num = static_cast<uint16_t>(num == 0 ? 256 : num);
                u.cl = static_cast<uint8_t>(cl);
                u.wl = static_cast<uint8_t>(wl);
                u.data = take(vif_bytes(c, cl, wl));
                u.is_matrix = cmd == 0x6c && u.num == 4 && !u.tops && (u.dest == 0x129 || u.dest == 0x28d);
                if (u.is_matrix) {
                    if (!have_matrix) {
                        m.model_to_view = mat4_at(u.data);
                        have_matrix = true;
                    }
                    const int bi = u.dest == 0x28d ? 1 : 0;
                    last_mat[bi] = mat4_at(u.data);
                    have_last[bi] = true;
                    own_dest = u.dest;
                }
                unpacks.push_back(u);
            } else if (cmd == 0x20 || cmd == 0x30 || cmd == 0x31 || cmd == 0x4a || cmd == 5 || cmd == 2 || cmd == 3 || cmd == 4) {
                ++dec.unusual_vif;  // STMASK / STROW / STCOL / MPG / STMOD / OFFSET / BASE / ITOP: not in the moby chains
                take(vif_bytes(c, cl, wl));
            }
        };
        vif(lwu(a + 8));
        vif(lwu(a + 12));
        // VIF codes in the payload (the templates the loop copies carry some). What is left of the last quadword
        // after a UNPACK's data (< 16 bytes) is padding, not codes: whatever the skinning wrote there, or the
        // class data's (the skinning skipped leaves stale bytes in the chain's padding)
        while (left >= 4 && !(took && left < 16)) {
            const uint32_t c = lwu(payload);
            payload += 4;
            left -= 4;
            vif(c);
        }
        if (end) break;
        a = next;
    }
    if (cur.unpack_first != unpacks.size()) ++dec.open_parts;
    m.part_count = static_cast<uint32_t>(parts.size()) - m.part_first;
}

void decode_chain(MrpFrame& f, uint32_t mi) { decode_chain_to(f.mobys[mi], mi, f.parts, f.unpacks, g_dec); }

// orig: (host) RAC1_PERF_MOBY_PARTS (docs/performance.md): a moby's parts made from what the draw loop noted as it wrote them
// (MobyDrawParts) instead of decoded from its chain - a part per packet of the mesh, then of the shadow mesh: the program's
// start, the group's matrix (its first two parts upload it to VU1 0x129 / 0x28d by turns, the later ones use the buffer of
// the part two before), the GS state packet before the group's first start. Without the unpacks, which only the checks read
// (RAC1_MRP_CHECK, RAC1_MRP_SCENE_CHECK: the chains decoded as before). 0: decoded; 2: both, compared, the decoded ones used
const int g_parts_mode = perf::switch_value("RAC1_PERF_MOBY_PARTS", 1);
const bool g_parts_noted = g_parts_mode == 1 && !g_check && std::getenv("RAC1_MRP_CHECK") == nullptr;
perf::DualCheck g_parts_check;
uint64_t g_parts_decoded = 0;  // (mobys without the loop's notes: decoded)

// orig: (host) the parts of `m` from the loop's notes, appended to `parts` (their unpacks none: `unpacks_at` the list's size);
// false: no notes (the chain is decoded)
bool parts_noted(MrpMoby& m, uint32_t mi, std::vector<MrpPart>& parts, uint32_t unpacks_at) {
    const MobyDrawParts& n = m.noted;
    if (n.groups == 0 || n.groups > 2) return false;
    m.part_first = static_cast<uint32_t>(parts.size());
    for (uint32_t g = 0; g < n.groups; ++g) {
        const MobyDrawParts::Group& G = n.group[g];
        const MrpMat4 mat = mat4_at(G.matrix_tag + 0x10);
        if (g == 0) m.model_to_view = mat;
        for (uint32_t k = 0; k < G.count; ++k) {
            MrpPart p;
            p.mscal = static_cast<uint16_t>(G.mscal);
            p.moby_index = mi;
            p.model_to_view = mat;
            p.matrix_dest = static_cast<uint16_t>(k % 2 == 0 ? G.dest : (G.dest == 0x129 ? 0x28d : 0x129));
            p.unpack_first = unpacks_at;
            if (k == 0 && G.gs_tag != 0) {  // (the packet's DIRECT: one of the tag's two VIF codes, its data after the tag)
                const uint32_t c0 = lwu(G.gs_tag + 8), c1 = lwu(G.gs_tag + 12);
                const uint32_t c = ((c0 >> 24) & 0x7e) == 0x50 ? c0 : c1;
                p.has_gs_state = true;
                p.direct_qwc = static_cast<uint32_t>(vif_bytes(c, 1, 1) / 16);
                p.direct_data = G.gs_tag + 0x10;
            }
            parts.push_back(p);
        }
    }
    m.part_count = static_cast<uint32_t>(parts.size()) - m.part_first;
    return true;
}

// ---- the record's fields ---------------------------------------------------------------------

float rf(const MrpFrame& f, const MrpMoby& m, uint32_t off) {
    float v;
    std::memcpy(&v, &f.records[m.record_first + off], 4);
    return v;
}
uint32_t ru(const MrpFrame& f, const MrpMoby& m, uint32_t off) {
    uint32_t v;
    std::memcpy(&v, &f.records[m.record_first + off], 4);
    return v;
}

// orig: (host) the record's layout, written by the draw loop (0x255d18..0x256668): +0 the packet count, +0x10 low half
// the joint count, +0x14 the shadow-mesh flag (moby +0x73), +0x40.. the lights (directions in model space as columns:
// +0x40 / +0x50 / +0x60 the first, +0x44.. the second, +0x48.. the summed point lights; colours +0x70 / +0x80 / +0x90),
// +0xa0 / +0xa4 the colour rows' w lanes, +0xb0 the tint (four floats 65536 + byte), +0xc0.. the parts (word, chain address)
#if defined(__WIIU__)
void decode_record(MrpFrame& f, MrpMoby& m, bool lean) {
#else
void decode_record(MrpFrame& f, MrpMoby& m) {
#endif
    if (m.record_qwords < 0xc) return;
    m.packet_count = ru(f, m, 0);
    m.animated = (ru(f, m, 0x10) & 0xff) != 0;
    m.shadow_mesh = ru(f, m, 0x14) != 0;
#if defined(__WIIU__)
    if (!lean) {
#endif
    for (uint32_t c = 0; c < 3; ++c) {
        m.light_dir[c] = MrpVec4{rf(f, m, 0x40 + 4 * c), rf(f, m, 0x50 + 4 * c), rf(f, m, 0x60 + 4 * c), 0.0f};
        m.light_col[c] = MrpVec4{rf(f, m, 0x70 + 0x10 * c), rf(f, m, 0x74 + 0x10 * c), rf(f, m, 0x78 + 0x10 * c), rf(f, m, 0x7c + 0x10 * c)};
    }
    m.light_w[0] = rf(f, m, 0xa0);
    m.light_w[1] = rf(f, m, 0xa4);
#if defined(__WIIU__)
    }
#endif
    for (uint32_t i = 0; i < 4; ++i) m.tint[i] = static_cast<uint8_t>(ru(f, m, 0xb0 + 4 * i) & 0xff);
    if (m.tint[3] != static_cast<uint8_t>(((m.lod_key & 0xffu) * m.alpha_base) >> 7)) ++g_lod_key_bad;  // (the key's fade is the loop's own)
    m.first_packet = m.far_lod && m.class_ptr != 0 ? lbu(m.class_ptr + 4) : 0;
}

// The chunks of mobys decode_all gives a job: each chunk's parts and unpacks (its own indices) and its counts
struct DecodeChunk {
    std::vector<MrpPart> parts;
    std::vector<MrpUnpack> unpacks;
    DecodeStats st;
};
std::vector<DecodeChunk> g_decode_chunks;  // (kept: their vectors' room reused frame after frame)
constexpr size_t kDecodeGrain = 16;

// orig: (host) every moby's record and chain decoded into the frame (its parts and unpacks in the mobys' order). The chains
// are only read (the game's memory, or the shadow run's), so the mobys are decoded on the job pool (src/jobs), a chunk of
// them per job, each into its own vectors, then appended in the chunks' order: the same frame as one decode after another
// (RAC1_JOBS=1), on any number of threads.
void decode_all(MrpFrame& f) {
    const size_t n = f.mobys.size();
    if (g_parts_noted) {  // (the parts from the loop's notes: no chain read, nothing for a job)
        for (uint32_t i = 0; i < n; ++i) {
#if !defined(__WIIU__)  // (the Wii U: at the loop's observer, on_draw)
            decode_record(f, f.mobys[i]);
#endif
#if defined(__WIIU__)
            if (f.mobys[i].direct) continue;  // (the MRP-only pass's: its parts given already, no chain written for them)
#endif
            if (!parts_noted(f.mobys[i], i, f.parts, static_cast<uint32_t>(f.unpacks.size()))) {
                ++g_parts_decoded;
                decode_chain(f, i);
            }
        }
        return;
    }
    struct Compare {  // (=2: the decoded parts against the notes', moby by moby, once the frame is decoded)
        MrpFrame& f;
        ~Compare() {
            if (g_parts_mode != 2) return;
            static std::vector<MrpPart> noted;
            for (uint32_t i = 0; i < f.mobys.size(); ++i) {
                MrpMoby m = f.mobys[i];
                noted.clear();
                bool same = parts_noted(m, i, noted, 0) && m.part_count == f.mobys[i].part_count &&
                            std::memcmp(&m.model_to_view, &f.mobys[i].model_to_view, sizeof m.model_to_view) == 0;
                const char* what = same ? nullptr : "no notes, the part count or the moby's matrix";
                for (uint32_t k = 0; same && k < m.part_count; ++k) {
                    const MrpPart &a = noted[k], &b = f.parts[f.mobys[i].part_first + k];
                    if (a.mscal != b.mscal) what = "a part's program";
                    else if (std::memcmp(&a.model_to_view, &b.model_to_view, sizeof a.model_to_view) != 0 || a.matrix_dest != b.matrix_dest) what = "a part's matrix";
                    else if (a.has_gs_state != b.has_gs_state || a.direct_data != b.direct_data || a.direct_qwc != b.direct_qwc) what = "a part's GS state packet";
                    same = what == nullptr;
                }
                char t[160];
                if (!same) std::snprintf(t, sizeof t, "moby %08x class %d (%u parts decoded, groups %u): %s", f.mobys[i].moby, f.mobys[i].class_id, f.mobys[i].part_count, m.noted.groups, what);
                g_parts_check.check(same, same ? "" : t);
            }
        }
    } compare{f};
    const size_t nc = jobs::chunks(n, kDecodeGrain);
#if defined(__WIIU__)
    bool any_direct = false;  // (the MRP-only pass's mobys: their parts given, only their records decoded)
    for (const MrpMoby& m : f.mobys) any_direct = any_direct || m.direct;
    if (jobs::threads() <= 1 || nc <= 1 || any_direct) {
        for (uint32_t i = 0; i < n; ++i) {
            if (!f.mobys[i].direct) decode_chain(f, i);
#else
    if (jobs::threads() <= 1 || nc <= 1) {
        for (uint32_t i = 0; i < n; ++i) {
            decode_record(f, f.mobys[i]);
            decode_chain(f, i);
#endif
        }
        return;
    }
    if (g_decode_chunks.size() < nc) g_decode_chunks.resize(nc);
    jobs::parallel_for(n, kDecodeGrain, [&f](size_t b, size_t e) {
        DecodeChunk& c = g_decode_chunks[b / kDecodeGrain];
        c.parts.clear();
        c.unpacks.clear();
        c.st = DecodeStats{};
        for (size_t i = b; i < e; ++i) {
#if !defined(__WIIU__)
            decode_record(f, f.mobys[i]);
#endif
            decode_chain_to(f.mobys[i], static_cast<uint32_t>(i), c.parts, c.unpacks, c.st);
        }
    });
    for (size_t k = 0; k < nc; ++k) {
        DecodeChunk& c = g_decode_chunks[k];
        const uint32_t pbase = static_cast<uint32_t>(f.parts.size()), ubase = static_cast<uint32_t>(f.unpacks.size());
        for (size_t i = k * kDecodeGrain; i < std::min(n, (k + 1) * kDecodeGrain); ++i) f.mobys[i].part_first += pbase;
        for (MrpPart& p : c.parts) p.unpack_first += ubase;
        f.parts.insert(f.parts.end(), c.parts.begin(), c.parts.end());
        f.unpacks.insert(f.unpacks.end(), c.unpacks.begin(), c.unpacks.end());
        g_dec.chains += c.st.chains;
        g_dec.tags += c.st.tags;
        g_dec.overruns += c.st.overruns;
        g_dec.open_parts += c.st.open_parts;
        g_dec.unusual_vif += c.st.unusual_vif;
        g_dec.guard += c.st.guard;
        g_dec.bad_tags += c.st.bad_tags;
    }
#if defined(__WIIU__)
}

// orig: (host) testing, RAC1_MOBY_PASS_MRP=verify: the parts the draw loop gave (MrpFrame::check_parts) against the ones decoded
// from the chain it also wrote (the MSCAL, the matrix's buffer and rows, the GS state as the renderer reads it), the moby's first
// matrix; the totals every 200 frames, the first mismatches logged
struct DirectStats {
    uint64_t frames = 0, mobys = 0, parts = 0, bad_mobys = 0, bad_parts = 0, gs_parts = 0, shadow_mesh = 0;
} g_direct;
void direct_verify(const MrpFrame& f) {
    if (!g_moby_pass_mrp_verify) return;
    ++g_direct.frames;
    for (const MrpMoby& m : f.mobys) {
        ++g_direct.mobys;
        if (m.shadow_mesh) ++g_direct.shadow_mesh;
        const bool count_ok = m.check_count == m.part_count;
        const bool m2v_ok = std::memcmp(&m.check_model_to_view, &m.model_to_view, sizeof m.model_to_view) == 0;
        if (!count_ok || !m2v_ok) {
            if (++g_direct.bad_mobys <= 10)
                std::fprintf(stderr, "[moby-pass-mrp] verify: moby %08x class %d: %u parts given, %u decoded%s\n", m.moby, m.class_id, m.check_count, m.part_count,
                             m2v_ok ? "" : ", its matrix differs");
            if (!count_ok) continue;
        }
        for (uint32_t k = 0; k < m.part_count; ++k) {
            ++g_direct.parts;
            const MrpPart& g = f.check_parts[m.check_first + k];
            MrpPart d = f.parts[m.part_first + k];
            if (!d.gs_resolved && d.has_gs_state) gs_resolve_at(d, d.direct_data, d.direct_qwc);
            if (d.has_gs_state) ++g_direct.gs_parts;
            const bool ok = g.mscal == d.mscal && g.matrix_dest == d.matrix_dest && std::memcmp(&g.model_to_view, &d.model_to_view, sizeof g.model_to_view) == 0 &&
                            g.has_gs_state == d.has_gs_state && g.has_test == d.has_test && g.has_alpha == d.has_alpha && (!g.has_test || g.test == d.test) &&
                            (!g.has_alpha || g.alpha == d.alpha);
            if (!ok && ++g_direct.bad_parts <= 10)
                std::fprintf(stderr, "[moby-pass-mrp] verify: moby %08x class %d part %u: mscal %03x/%03x dest %03x/%03x gs %d/%d test %llx/%llx alpha %llx/%llx\n", m.moby,
                             m.class_id, k, g.mscal, d.mscal, g.matrix_dest, d.matrix_dest, g.has_gs_state, d.has_gs_state, static_cast<unsigned long long>(g.test),
                             static_cast<unsigned long long>(d.test), static_cast<unsigned long long>(g.alpha), static_cast<unsigned long long>(d.alpha));
        }
    }
    if (g_direct.frames % 200 == 0)
        std::printf("[moby-pass-mrp] verify: %llu frames, %llu mobys (%llu differ; %llu with the shadow mesh), %llu parts (%llu differ; %llu with a GS state)\n",
                    static_cast<unsigned long long>(g_direct.frames), static_cast<unsigned long long>(g_direct.mobys), static_cast<unsigned long long>(g_direct.bad_mobys),
                    static_cast<unsigned long long>(g_direct.shadow_mesh), static_cast<unsigned long long>(g_direct.parts), static_cast<unsigned long long>(g_direct.bad_parts),
                    static_cast<unsigned long long>(g_direct.gs_parts));
}

// orig: (host) testing, RAC1_MRP_SCENE_HASH=frame: one hash per game frame of what the scene's users read (not the unpacks, which
// only the debug checks read, nor where the GS state packet is: its values), to compare two runs frame for frame
uint64_t scene_frame_hash(const MrpFrame& d) {
    uint64_t h = 0xcbf29ce484222325ull;
    auto add = [&h](const void* p, size_t k) {
        const uint8_t* b = static_cast<const uint8_t*>(p);
        for (size_t i = 0; i < k; ++i) h = (h ^ b[i]) * 0x100000001b3ull;
    };
    auto add_u = [&add](uint64_t v) { add(&v, 8); };
    add(d.proj, sizeof d.proj);
    add(&d.cam_pos, sizeof d.cam_pos);
    add(d.view_rows, sizeof d.view_rows);
    add(&d.view_trans, sizeof d.view_trans);
    add_u(d.mobys.size());
    for (const MrpMoby& m : d.mobys) {
        add_u(m.moby);
        add_u(m.class_ptr);
        add_u(static_cast<uint64_t>(m.class_id) << 32 | static_cast<uint64_t>(m.flags) << 16 | m.state);
        add_u(static_cast<uint64_t>(m.far_lod) | m.deferred << 1 | m.shadow_mesh << 2 | m.animated << 3 | m.other_view << 4 | m.rt << 5);
        add_u(static_cast<uint64_t>(m.first_packet) << 32 | m.packet_count);
        add(m.pos, sizeof m.pos);
        add(&m.scale, 4);
        add(m.rot, sizeof m.rot);
        add(&m.model_to_view, sizeof m.model_to_view);
        add(m.light_dir, sizeof m.light_dir);
        add(m.light_col, sizeof m.light_col);
        add(m.light_w, sizeof m.light_w);
        add(m.tint, 4);
        add_u(static_cast<uint64_t>(m.alpha_base) | m.light_set_a << 8 | m.light_set_b << 16 | m.light_blend << 24);
        if (m.rt) {
            add(m.rt_proj, sizeof m.rt_proj);
            add_u(static_cast<uint64_t>(static_cast<uint32_t>(m.rt_w)) << 32 | static_cast<uint32_t>(m.rt_h));
        }
        add_u(m.joint_count);
        if (m.joint_count != 0) add(&d.joints[m.joint_first], sizeof(MrpMat4) * m.joint_count);
        add_u(static_cast<uint64_t>(m.chain_begin) << 32 | m.chain_end);
        add_u(static_cast<uint64_t>(m.ring) << 32 | m.record_qwords);
        if (m.record_qwords != 0) add(&d.records[m.record_first], 16u * m.record_qwords);
        add_u(m.part_count);
        for (uint32_t k = 0; k < m.part_count; ++k) {
            MrpPart p = d.parts[m.part_first + k];
            if (!p.gs_resolved && p.has_gs_state) gs_resolve_at(p, p.direct_data, p.direct_qwc);
            add_u(static_cast<uint64_t>(p.mscal) << 32 | static_cast<uint64_t>(p.matrix_dest) << 16 | p.has_gs_state);
            add_u(p.moby_index);
            add(&p.model_to_view, sizeof p.model_to_view);
            add_u(static_cast<uint64_t>(p.has_test) | p.has_alpha << 1);
            add_u(p.has_test ? p.test : 0);
            add_u(p.has_alpha ? p.alpha : 0);
        }
    }
    return h;
#endif
}

// ---- the differential check ------------------------------------------------------------------

struct CheckStats {
    uint64_t frames = 0, scene_mobys = 0, scene_parts = 0;
    uint64_t starts = 0, part_starts = 0, other_starts = 0;
    uint64_t matrix_cmp = 0, proj_cmp = 0, unpack_cmp = 0, unpack_qw = 0, mscal_cmp = 0;
    uint64_t record_cmp = 0, record_ring_diff = 0, chain_part_mismatch = 0, pose_missing = 0, pose_unmatched = 0;
    uint64_t drawn_flag_zero = 0, packet_count_cmp = 0, packet_count_diff = 0, list_cmp = 0, list_flag_not_drawn = 0, light_cmp = 0, light_odd = 0;
    uint64_t matrix_dup_cmp = 0, matrix_dup_diff = 0, matrix_dup_diff_shadow = 0;
    uint64_t frames_start_count_diff = 0, frames_no_chain = 0, frames_prev_chain = 0;
    std::map<int, uint64_t> flag_classes;      // info: moby class (+10000: drop shadow caster) -> flagged visible (+0x31) but not drawn
    std::map<std::string, uint64_t> classes;  // mismatch class -> count
    std::map<std::string, std::string> examples;
} g_cs;
bool g_chain_runs = true, g_chain_previous = false;
uint32_t g_k = 0;      // the part start counter of the chain
uint32_t g_frame_starts_other = 0;

void mismatch(const std::string& cls, const std::string& detail) {
    if (g_cs.classes[cls]++ == 0) g_cs.examples[cls] = detail;
    static int logged = 0;
    if (logged < 12) {
        ++logged;
        std::fprintf(stderr, "[mrp-check] %s: %s\n", cls.c_str(), detail.c_str());
    }
}

// testing (RAC1_MRP_SCENE_CHECK=selftest): the expectation of every 1000th vector perturbed: the check must report it
const bool g_selftest = g_check && std::strcmp(std::getenv("RAC1_MRP_SCENE_CHECK"), "selftest") == 0;
uint64_t g_selftest_n = 0;

bool qw_equal(const uint8_t* mem, uint32_t qw, const uint32_t* expect, int lanes = 4) {
    if (g_selftest && ++g_selftest_n % 1000 == 0) return false;
    return std::memcmp(&mem[(qw & 0x3ff) << 4], expect, 4 * static_cast<size_t>(lanes)) == 0;
}

// orig: (host) what a VIF UNPACK writes for vector `n` of the unpack `u` (lanes beyond the format's are set to 0xffffffff in
// `valid` = 0: not compared)
bool unpack_vector(const MrpUnpack& u, uint32_t n, uint32_t out[4], uint32_t& mask) {
    const uint32_t vn = (u.cmd >> 2) & 3, vl = u.cmd & 3;
    mask = 0xf;
    if (vn == 3 && vl == 3) {  // V4-5
        const uint16_t h = ee_read<uint16_t>(u.data + 2 * n);
        out[0] = (h & 0x1fu) << 3;
        out[1] = ((h >> 5) & 0x1fu) << 3;
        out[2] = ((h >> 10) & 0x1fu) << 3;
        out[3] = (h >> 15) << 7;
        return true;
    }
    const uint32_t ebits = 32u >> vl, comps = vn + 1;
    uint32_t e[4] = {0, 0, 0, 0};
    for (uint32_t k = 0; k < comps; ++k) {
        const uint64_t bit = (static_cast<uint64_t>(n) * comps + k) * ebits;
        const uint32_t byte = u.data + static_cast<uint32_t>(bit >> 3);
        if (ebits == 32) e[k] = ee_read<uint32_t>(byte);
        else if (ebits == 16) {
            const uint16_t h = ee_read<uint16_t>(byte);
            e[k] = u.usn ? h : static_cast<uint32_t>(static_cast<int32_t>(static_cast<int16_t>(h)));
        } else {
            const uint8_t b = ee_read<uint8_t>(byte);
            e[k] = u.usn ? b : static_cast<uint32_t>(static_cast<int32_t>(static_cast<int8_t>(b)));
        }
    }
    for (uint32_t k = 0; k < 4; ++k) out[k] = e[k];
    if (vn == 0) mask = 0x1;       // S: x
    else if (vn == 1) mask = 0x3;  // V2: x, y
    else if (vn == 2) mask = 0x7;  // V3: w undefined
    return true;
}

}  // namespace

// ---- public ----------------------------------------------------------------------------------

void mrp_scene_install() {
    g_moby_draw_observer = on_draw;
    g_moby_pose_observer = on_pose;
    g_moby_skip_next = skip_next;
#if defined(__WIIU__)
    g_moby_poses_aside = poses_aside;
#endif
    mrp_pose_memo_install();  // (the second pass's pose memo: mrp_pose_memo.h)
}

#if defined(__WIIU__)
// orig: (host) see moby_skin.h
void moby_poses_wait() {
    if (!g_jobs_out) return;
    const double from = aside_logs() ? now_ms() : 0.0;
    rac1_wiiu_aside_wait();
    g_jobs_out = false;
    if (g_spare) g_frame.joints.resize(g_spare_first + std::min(g_spare_used, kSpareJoints));
    const bool stream = g_stream;
    g_spare = g_stream = false;
    if (stream) g_frame.joints.resize(g_keep_next);
    if (g_jobs_failed != 0)
        for (PoseJob& j : g_jobs) {
            if (!j.failed) continue;
            if (j.place.out == nullptr && j.joints == MrpMoby::kNoJoints) {  // (no room for them there: here)
                MrpFrame& f = g_frame;
                j.joints = static_cast<uint32_t>(f.joints.size());
                f.joints.resize(f.joints.size() + j.count);
                f.mobys[j.moby].joint_first = f.shorts[j.moby].joint_first = j.joints;
            }
            pose_left(j);
        }
    if (!aside_logs()) return;
    auto& L = g_jobs_log;
    if (draw_aside_mode() == 2) notes_check(g_frame, L.made, L.made_differ);
    if (stream && stream_mode() == 2) stream_check(L.again, L.again_differ);
    L.wait += now_ms() - from;
    size_t k = 0;
    for (const PoseJob& j : g_jobs) {
        if (k + j.count > g_jobs_check.size()) break;  // (none, but for =2)
        ++L.compared;
        L.differ += std::memcmp(&g_jobs_check[k], &g_frame.joints[j.joints], j.count * sizeof(MrpMat4)) != 0 ? 1u : 0u;
        k += j.count;
    }
    if (++L.passes < 600) return;
    std::printf("[mrp] the poses beside the game, %u passes: %.1f mobys and %.0f joints each, %.2f of them its own; %u left for it; %u passes without the first core; waited for %.3f ms a pass", L.passes, L.jobs / 600.0, L.joints / 600.0,
                L.own / 600.0, L.left, L.second, L.wait / 600.0);
    if (L.noted != 0) std::printf("; %u passes noted by the draw loop, what is drawn of their mobys made there too", L.noted);
    if (L.made != 0) std::printf(" (%u made again, %u differ)", L.made, L.made_differ);
    if (L.streams != 0) std::printf("; %u given while the loop went (%u waits for more room, %u taken back)", L.streams, L.grown, L.undone);
    if (L.again != 0) std::printf(" (%u posed again, %u differ)", L.again, L.again_differ);
    if (L.compared != 0) std::printf("; %u compared, %u differ", L.compared, L.differ);
    std::printf("\n");
    L = {};
}

namespace {
// ((2026-12-26) RAC1_WIIU_MOBY_PREP_LATE) the scene the renderer took (mrp_scene_take), whose parts it makes beside the game's next update;
// until that update begins (mrp_scene_begin_frame) it is still the frame's: g_taken_real mrp_scene()'s, g_taken_draw mrp_scene_draw()'s
MrpFrame g_taken_frame;
bool g_taken_real = false, g_taken_draw = false;
}  // namespace
const MrpFrame& mrp_scene() { return g_taken_real ? g_taken_frame : g_frame; }
const MrpFrame& mrp_scene_draw() { return g_taken_draw ? g_taken_frame : g_shadow_valid ? g_shadow_frame : g_frame; }
// orig: (host) see mrp_moby_backend.inc
MrpFrame& mrp_scene_take(bool keep) {
    if (!keep) return const_cast<MrpFrame&>(mrp_scene_draw());
    if (g_taken_draw) return g_taken_frame;  // (no update since: the same scene again)
    if (g_shadow_valid) {
        std::swap(g_taken_frame, g_shadow_frame);
    } else {
        std::swap(g_taken_frame, g_frame);
        // (what the frame's first moby sets, kept for a frame that draws none, as mrp_scene_begin_frame keeps it)
        std::copy(std::begin(g_taken_frame.proj), std::end(g_taken_frame.proj), std::begin(g_frame.proj));
        g_frame.cam_pos = g_taken_frame.cam_pos;
        std::copy(std::begin(g_taken_frame.view_rows), std::end(g_taken_frame.view_rows), std::begin(g_frame.view_rows));
        g_frame.view_trans = g_taken_frame.view_trans;
        g_taken_real = true;
    }
    g_taken_draw = true;
    return g_taken_frame;
}
#else
const MrpFrame& mrp_scene() { return g_frame; }
const MrpFrame& mrp_scene_draw() { return g_shadow_valid ? g_shadow_frame : g_frame; }
#endif

namespace {
// orig: (host) RAC1_PERF_SCENE_KEEP (docs/performance.md): the shadow run's scene, the real pass's and the one kept aside take
// turns in three MrpFrames whose vectors keep their storage (the shadow run's scene, the larger one, grew again from nothing
// every frame). 0: a new MrpFrame at every shadow run, as before
const bool g_scene_keep = perf::switch_value("RAC1_PERF_SCENE_KEEP", 1) != 0;
// orig: (host) `f` as a new MrpFrame is, its vectors' storage kept
void frame_reset(MrpFrame& f) {
    for (MrpVec4& v : f.proj) v = MrpVec4{};
    f.cam_pos = MrpVec4{};
    for (MrpVec4& v : f.view_rows) v = MrpVec4{};
    f.view_trans = MrpVec4{};
    f.mobys.clear();
#if defined(__WIIU__)
    f.shorts.clear();
    f.short_cam = f.short_used = f.view_ok = false;
    f.chain_runs.clear();
    f.chain_run_mobys = 0;
#endif
    f.parts.clear();
    f.unpacks.clear();
    f.joints.clear();
    f.records.clear();
}
}  // namespace

// orig: (host) see mrp_scene.h
void mrp_scene_shadow_begin() {
#if defined(__WIIU__)
    mrp_moby_pose_shadow(g_frame);  // (a second run: what puts the two scenes together compares their joints)
#endif
    if (g_scene_keep) {  // (the frame observed so far aside; the one put aside last, emptied, takes the shadow run's scene)
        std::swap(g_kept_frame, g_frame);
        frame_reset(g_frame);
    } else {
        g_kept_frame = std::move(g_frame);
        g_frame = MrpFrame();
    }
    g_next_pose = 0;
    g_last_pose = ~size_t(0);
    g_have_camera = false;
}

// orig: (host) see mrp_scene.h: the moby on_pose will take for `rec` (the same search), when skip_next will then skip its skinning
bool mrp_scene_pose_slot(uint32_t rec, uint32_t& moby, bool& far) {
    const MrpFrame& f = g_frame;
    size_t idx = f.mobys.size();
    if (g_next_pose < f.mobys.size() && f.mobys[g_next_pose].ring == rec && f.mobys[g_next_pose].joint_count == 0) idx = g_next_pose;
    else
        for (size_t i = f.mobys.size(); i-- > 0;)
            if (f.mobys[i].ring == rec && f.mobys[i].joint_count == 0) {
                idx = i;
                break;
            }
    if (idx == f.mobys.size() || f.mobys[idx].record_qwords == 0) return false;
    moby = f.mobys[idx].moby;
    far = f.mobys[idx].far_lod;
    return true;
}

namespace {
// orig: (host) a part's GS state packet read now (A+D, PACKED: the frame's TEST_1 0x47 / ALPHA_1 0x42), while its chain is in memory
void resolve_gs(MrpPart& p) {
    p.gs_resolved = true;
    if (!p.has_gs_state) return;
    const uint32_t a = p.direct_data;  // (as mrp_moby_renderer.cpp's gif_ad reads it at the draw)
    uint32_t off = 0;
    while (off < p.direct_qwc) {
        const uint64_t lo = static_cast<uint64_t>(lwu(a + off * 16)) | (static_cast<uint64_t>(lwu(a + off * 16 + 4)) << 32);
        const uint64_t hi = static_cast<uint64_t>(lwu(a + off * 16 + 8)) | (static_cast<uint64_t>(lwu(a + off * 16 + 12)) << 32);
        const uint32_t nloop = lo & 0x7fff, flg = (lo >> 58) & 3, nreg0 = (lo >> 60) & 0xf;
        const uint32_t nreg = nreg0 == 0 ? 16 : nreg0;
        if (flg != 0) break;
        for (uint32_t i = 0; i < nloop; ++i)
            for (uint32_t r = 0; r < nreg; ++r) {
                const uint32_t q = a + (off + 1 + i * nreg + r) * 16;
                if (((hi >> (4 * r)) & 0xf) != 0xe) continue;
                const uint64_t v = static_cast<uint64_t>(lwu(q)) | (static_cast<uint64_t>(lwu(q + 4)) << 32);
                const uint32_t reg = lbu(q + 8);
                if (reg == 0x47) p.test = v, p.has_test = true;
                if (reg == 0x42) p.alpha = v, p.has_alpha = true;
            }
        off += 1 + nloop * nreg;
        if ((lo >> 15) & 1) break;
    }
}

// orig: (host) the extras' shadow run (RAC1_PERF_MOBY_EXTRAS, mrp_lod.h): this update's shadow scene has only what the real
// pass did not draw the same (`left_out`: the real pass's mobys the run left out, sorted); `whole`: the whole run's scene,
// kept to compare the merged one with (=2)
struct Extras {
    bool on = false, cmp = false;
    std::vector<uint32_t> left_out;
} g_extras;
MrpFrame g_whole_frame, g_merge_frame;
struct ExtrasStats {
    uint64_t frames = 0, kept = 0, extras = 0, other = 0, twice = 0;
    perf::DualCheck check;
} g_xs;
}  // namespace

// orig: (host) see mrp_scene.h
size_t mrp_scene_moby_count() { return g_frame.mobys.size(); }

// orig: (host) see mrp_scene.h
void mrp_scene_real_same(size_t first, size_t count, std::vector<MrpSame>& out) {
    out.clear();
    const MrpFrame& f = g_frame;
    for (size_t i = first; i < first + count && i < f.mobys.size(); ++i) {
        const MrpMoby& m = f.mobys[i];
        if (m.mscal == 0 || m.rt || m.other_view || m.record_qwords == 0 || m.joint_count == 0) continue;
        out.push_back(MrpSame{m.moby, m.mscal, m.lod_key, m.deferred, m.chain_end - m.chain_begin, m.record_qwords * 16, (m.flags & 0x10u) != 0 ? 0x10u : 0u});
    }
    std::sort(out.begin(), out.end(), [](const MrpSame& a, const MrpSame& b) { return a.moby < b.moby; });
    for (size_t i = 1; i < out.size(); ++i)
        if (out[i].moby == out[i - 1].moby) {  // (a moby drawn twice by the pass: never seen; none left out)
            out.clear();
            break;
        }
}

// orig: (host) see mrp_scene.h
void mrp_scene_shadow_keep_whole() {
    std::swap(g_whole_frame, g_shadow_frame);
    g_extras.cmp = true;
}

// orig: (host) see mrp_scene.h
void mrp_scene_shadow_end(const std::vector<uint32_t>* left_out) {
    MrpFrame& f = g_frame;
    g_ram_end = ee_ram_size();
    decode_all(f);
    g_ram_end = ee_game_ram_end();
#if defined(__WIIU__)
    direct_verify(f);
    for (MrpPart& p : f.parts)  // (the MRP-only pass's parts: their GS state resolved already)
        if (!p.gs_resolved) resolve_gs(p);
#else
    for (MrpPart& p : f.parts) resolve_gs(p);
#endif
    g_extras.on = left_out != nullptr;
    if (left_out != nullptr) {
        g_extras.left_out = *left_out;
        if (!g_have_camera) {  // (the run drew no moby: the frame's view as its first moby's observer would have read it, on_draw)
            for (uint32_t i = 0; i < 6; ++i) f.proj[i] = vec4_at(OV(0x0016ca40) + 16 * i);
            f.cam_pos = std::bit_cast<MrpVec4>(camera_view().position.value());
            for (uint32_t i = 0; i < 3; ++i) f.view_rows[i] = vec4_at(OV(0x00166cc0) + 16 * i);
            f.view_trans = vec4_at(OV(0x00166cf0));
        }
    }
    if (g_scene_keep) {  // (the shadow's scene kept, the frame observed before it back; the last shadow's scene emptied, aside)
        std::swap(g_shadow_frame, g_frame);
        std::swap(g_frame, g_kept_frame);
        frame_reset(g_kept_frame);
    } else {
        g_shadow_frame = std::move(f);
        g_frame = std::move(g_kept_frame);
        g_kept_frame = MrpFrame();
    }
    g_shadow_valid = true;
    g_next_pose = 0;
    g_last_pose = ~size_t(0);
    g_have_camera = !g_frame.mobys.empty();
}

namespace {
// the mobys the real pass drew that the shadow run's scene (the LOD slider / the widened view) has not: counted always,
// logged with RAC1_MRP_LOD_DROPS=1 (the first 40, then one line per 600 frames)
struct DropStats {
    uint64_t frames = 0, real = 0, shadow = 0, dropped = 0, frames_dropping = 0, incomplete = 0, compared = 0, differing = 0, kept = 0, after_missing = 0, other_model = 0, other_model_same_pose = 0;
} g_drops;
void lod_drop_check(const MrpFrame& real, const MrpFrame& shadow) {
    static const bool log = std::getenv("RAC1_MRP_LOD_DROPS") != nullptr;
    ++g_drops.frames;
    g_drops.real += real.mobys.size();
    g_drops.shadow += shadow.mobys.size();
    static std::vector<std::pair<uint32_t, uint32_t>> at;
    at.clear();
    at.reserve(shadow.mobys.size());
    size_t shadow_deferred = 0;
    for (uint32_t i = 0; i < shadow.mobys.size(); ++i) {
        const MrpMoby& m = shadow.mobys[i];
        at.emplace_back(m.moby, i);
        shadow_deferred += m.deferred ? 1 : 0;
        if (m.joint_count == 0 || m.part_count == 0) {
            ++g_drops.incomplete;
            if (log && g_drops.incomplete <= 40)
                std::fprintf(stderr, "[lod-drop] frame %d: LOD scene moby %08x class %d with %u joints, %u parts\n", g_frame_no, m.moby, m.class_id, m.joint_count, m.part_count);
        }
    }
    std::sort(at.begin(), at.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    uint64_t n = 0;
    for (const MrpMoby& r : real.mobys) {
        const auto it = std::lower_bound(at.begin(), at.end(), r.moby, [](const auto& a, uint32_t k) { return a.first < k; });
        if (it == at.end() || it->first != r.moby) {
            ++n;
            if (log && g_drops.dropped + n <= 40) {
                const float dx = r.pos[0] - real.cam_pos.x, dy = r.pos[1] - real.cam_pos.y, dz = r.pos[2] - real.cam_pos.z;
                std::fprintf(stderr, "[lod-drop] frame %d: moby %08x class %d state %d flags %04x far %d deferred %d +0x32 %d +0x72 %d dist %.1f (real %zu, shadow %zu, of them deferred %zu)\n",
                             g_frame_no, r.moby, r.class_id, r.state, r.flags, r.far_lod ? 1 : 0, r.deferred ? 1 : 0, lh(r.moby + 0x32), lbu(r.moby + 0x72),
                             std::sqrt(dx * dx + dy * dy + dz * dz), real.mobys.size(), shadow.mobys.size(), shadow_deferred);
            }
            continue;
        }
        const MrpMoby& s = shadow.mobys[it->second];
        if (r.far_lod != s.far_lod) {  // (info: the pose of the other model)
            ++g_drops.other_model;
            if (r.joint_count == s.joint_count &&
                (r.joint_count == 0 || std::memcmp(&real.joints[r.joint_first], &shadow.joints[s.joint_first], sizeof(MrpMat4) * r.joint_count) == 0))
                ++g_drops.other_model_same_pose;
            continue;
        }
        ++g_drops.compared;
        const bool pose = r.joint_count == s.joint_count &&
                          (r.joint_count == 0 || std::memcmp(&real.joints[r.joint_first], &shadow.joints[s.joint_first], sizeof(MrpMat4) * r.joint_count) == 0);
        const bool mtv = std::memcmp(&r.model_to_view, &s.model_to_view, sizeof(MrpMat4)) == 0;
        const bool parts = r.part_count == s.part_count;
        if (!pose || !mtv || !parts) {
            ++g_drops.differing;
            if (log && g_drops.differing <= 40)
                std::fprintf(stderr, "[lod-drop] frame %d: moby %08x class %d differs: pose %s (%u / %u joints), model-to-view %s, parts %u / %u\n", g_frame_no, r.moby, r.class_id,
                             pose ? "same" : "DIFFERS", r.joint_count, s.joint_count, mtv ? "same" : "DIFFERS", r.part_count, s.part_count);
        }
    }
    g_drops.dropped += n;
    g_drops.frames_dropping += n != 0 ? 1 : 0;
    if (log && g_drops.frames % 600 == 0)
        std::fprintf(stderr, "[lod-drop] %llu frames: %llu mobys of the real pass missing from the LOD scene (%llu frames), %.1f real / %.1f LOD mobys a frame\n",
                     static_cast<unsigned long long>(g_drops.frames), static_cast<unsigned long long>(g_drops.dropped), static_cast<unsigned long long>(g_drops.frames_dropping),
                     static_cast<double>(g_drops.real) / static_cast<double>(g_drops.frames), static_cast<double>(g_drops.shadow) / static_cast<double>(g_drops.frames));
}
// The shadow run is the same pass with more to draw, and the pass has fixed capacities: 48 deferred mobys (those with a
// drop shadow, SPR 0x3000..0x3300: "the deferred list full", 0x2568f0 -> not drawn), 64 sub-mesh records (SPR 0x3400..0x3800), the
// packet buffer (0x1611c8). Once the widened / scaled view fills one, the mobys after it in the list are not drawn by the shadow -
// mobys near the camera (Ratchet) included, which the real pass draws. Every moby the real pass drew and the shadow did not is
// appended to the drawn scene as the real pass drew it (its pose, matrix, record, parts; the parts' GS state read from the real
// chain at the draw, as for the real scene). RAC1_MRP_LOD_KEEP_REAL=0: off (testing: the drops seen).
void lod_keep_real(const MrpFrame& real, MrpFrame& draw) {
    static const bool off = [] {
        const char* v = std::getenv("RAC1_MRP_LOD_KEEP_REAL");
        return v != nullptr && std::atoi(v) == 0;
    }();
    if (off) return;
    static std::vector<uint32_t> have;
    have.clear();
    have.reserve(draw.mobys.size());
    for (const MrpMoby& m : draw.mobys) have.push_back(m.moby);
    std::sort(have.begin(), have.end());
    for (const MrpMoby& r : real.mobys) {
        if (std::binary_search(have.begin(), have.end(), r.moby)) continue;
        MrpMoby m = r;
        const uint32_t mi = static_cast<uint32_t>(draw.mobys.size());
        m.joint_first = static_cast<uint32_t>(draw.joints.size());
        draw.joints.insert(draw.joints.end(), real.joints.begin() + r.joint_first, real.joints.begin() + r.joint_first + r.joint_count);
        m.record_first = static_cast<uint32_t>(draw.records.size());
        draw.records.insert(draw.records.end(), real.records.begin() + r.record_first, real.records.begin() + r.record_first + static_cast<size_t>(r.record_qwords) * 16);
        m.part_first = static_cast<uint32_t>(draw.parts.size());
#if defined(__WIIU__)
        for (uint32_t k = 0; k < r.parts_kept(); ++k) {
#else
        for (uint32_t k = 0; k < r.part_count; ++k) {
#endif
            MrpPart p = real.parts[r.part_first + k];
            const uint32_t u0 = p.unpack_first;
            p.unpack_first = static_cast<uint32_t>(draw.unpacks.size());
            draw.unpacks.insert(draw.unpacks.end(), real.unpacks.begin() + u0, real.unpacks.begin() + u0 + p.unpack_count);
            p.moby_index = mi;
            draw.parts.push_back(p);
        }
        draw.mobys.push_back(m);
        ++g_drops.kept;
    }
}
// orig: (host) `m` of the frame `from` appended to `to`: its pose, record and parts (their unpacks) with it. `resolve`: its
// parts' GS state read now (the real pass's chain is in memory at the frame's end), as a shadow scene's are at its capture
void moby_append(const MrpFrame& from, const MrpMoby& src, MrpFrame& to, bool resolve) {
    MrpMoby m = src;
    const uint32_t mi = static_cast<uint32_t>(to.mobys.size());
    m.joint_first = static_cast<uint32_t>(to.joints.size());
    to.joints.insert(to.joints.end(), from.joints.begin() + src.joint_first, from.joints.begin() + src.joint_first + src.joint_count);
    m.record_first = static_cast<uint32_t>(to.records.size());
    to.records.insert(to.records.end(), from.records.begin() + src.record_first, from.records.begin() + src.record_first + static_cast<size_t>(src.record_qwords) * 16);
    m.part_first = static_cast<uint32_t>(to.parts.size());
#if defined(__WIIU__)
    for (uint32_t k = 0; k < src.parts_kept(); ++k) {
#else
    for (uint32_t k = 0; k < src.part_count; ++k) {
#endif
        MrpPart p = from.parts[src.part_first + k];
        const uint32_t u0 = p.unpack_first;
        p.unpack_first = static_cast<uint32_t>(to.unpacks.size());
        to.unpacks.insert(to.unpacks.end(), from.unpacks.begin() + u0, from.unpacks.begin() + u0 + p.unpack_count);
        p.moby_index = mi;
        if (resolve && !p.gs_resolved) resolve_gs(p);
        to.parts.push_back(p);
    }
    to.mobys.push_back(m);
}

// orig: (host) the scenes `a` and `b` as the renderer reads them: the view, the mobys in order, each one's fields, pose, the
// record's lights and tint, the parts' program, matrix and GS state. Empty when the same; else what differs first
std::string scene_differs(const MrpFrame& a, const MrpFrame& b) {
    char t[160];
    if (std::memcmp(a.proj, b.proj, sizeof a.proj) != 0 || std::memcmp(&a.cam_pos, &b.cam_pos, sizeof a.cam_pos) != 0 ||
        std::memcmp(a.view_rows, b.view_rows, sizeof a.view_rows) != 0 || std::memcmp(&a.view_trans, &b.view_trans, sizeof a.view_trans) != 0)
        return "the frame's view";
    if (a.mobys.size() != b.mobys.size()) {
        std::snprintf(t, sizeof t, "%zu mobys / %zu", a.mobys.size(), b.mobys.size());
        return t;
    }
    for (size_t i = 0; i < a.mobys.size(); ++i) {
        const MrpMoby &x = a.mobys[i], &y = b.mobys[i];
        const char* what = nullptr;
        if (x.moby != y.moby) what = "another moby (the order)";
        else if (x.class_ptr != y.class_ptr || x.class_id != y.class_id || x.flags != y.flags || x.state != y.state) what = "class / flags / state";
        else if (x.far_lod != y.far_lod || x.first_packet != y.first_packet || x.packet_count != y.packet_count) what = "model / packets";
        else if (x.deferred != y.deferred || x.shadow_mesh != y.shadow_mesh || x.animated != y.animated || x.other_view != y.other_view || x.rt != y.rt) what = "deferred / shadow mesh / animated / view";
        else if (x.mscal != y.mscal) what = "the program chosen";
        else if (std::memcmp(x.pos, y.pos, sizeof x.pos) != 0 || x.scale != y.scale || std::memcmp(x.rot, y.rot, sizeof x.rot) != 0) what = "position / scale / rotation";
        else if (std::memcmp(&x.model_to_view, &y.model_to_view, sizeof x.model_to_view) != 0) what = "model-to-view matrix";
        else if (std::memcmp(x.light_dir, y.light_dir, sizeof x.light_dir) != 0 || std::memcmp(x.light_col, y.light_col, sizeof x.light_col) != 0 ||
                 std::memcmp(x.light_w, y.light_w, sizeof x.light_w) != 0)
            what = "lights";
        else if (std::memcmp(x.tint, y.tint, 4) != 0 || x.alpha_base != y.alpha_base) what = "tint / alpha";
        else if (x.light_set_a != y.light_set_a || x.light_set_b != y.light_set_b || x.light_blend != y.light_blend) what = "light sets";
        else if (x.joint_count != y.joint_count || (x.joint_count != 0 && std::memcmp(&a.joints[x.joint_first], &b.joints[y.joint_first], sizeof(MrpMat4) * x.joint_count) != 0)) what = "pose";
        else if (x.record_qwords != y.record_qwords || (x.record_qwords >= 0xc && std::memcmp(&a.records[x.record_first + 0x40], &b.records[y.record_first + 0x40], 0x80) != 0))
            what = "the record's lights / tint";
        else if (x.part_count != y.part_count) what = "part count";
        else
#if defined(__WIIU__)
            for (uint32_t k = 0; k < x.part_count && what == nullptr; ++k) {
                const MrpPart &p = a.parts[x.part_at(k)], &q = b.parts[y.part_at(k)];
#else
            for (uint32_t k = 0; k < x.part_count && what == nullptr; ++k) {
                const MrpPart &p = a.parts[x.part_first + k], &q = b.parts[y.part_first + k];
#endif
                if (p.mscal != q.mscal) what = "a part's program";
                // (not its place in VU1, matrix_dest: the two buffers take turns part by part along the pass's chain)
                else if (std::memcmp(&p.model_to_view, &q.model_to_view, sizeof p.model_to_view) != 0) what = "a part's matrix";
                else if (p.gs_resolved != q.gs_resolved || p.has_test != q.has_test || p.has_alpha != q.has_alpha || p.test != q.test || p.alpha != q.alpha) what = "a part's GS state";
                else if (p.unpack_count != q.unpack_count) what = "a part's unpacks";
            }
        if (what != nullptr) {
            std::snprintf(t, sizeof t, "moby %zu of %zu (%08x class %d, deferred %d): %s", i, a.mobys.size(), x.moby, x.class_id, x.deferred ? 1 : 0, what);
            return t;
        }
    }
    return {};
}

// orig: (host) the extras' shadow run's scene `sh` (RAC1_PERF_MOBY_EXTRAS) made the draw scene: the real pass's mobys the run left
// out put in their places - the loop draws the list's mobys in the address order, those of the deferred pass after the others in
// the same order -, each as the real pass drew it (the run would have drawn it the same: mrp_scene_real_same), its parts' GS state
// read now; then, as lod_keep_real, the real frame's other mobys the scene has not. (=2) compared with the whole run's scene
void extras_merge(const MrpFrame& real, MrpFrame& sh) {
    ++g_xs.frames;
    MrpFrame& out = g_merge_frame;
    frame_reset(out);
    std::memcpy(out.proj, sh.proj, sizeof out.proj);
    out.cam_pos = sh.cam_pos;
    std::memcpy(out.view_rows, sh.view_rows, sizeof out.view_rows);
    out.view_trans = sh.view_trans;
    static std::vector<uint32_t> have;
    have.clear();
    for (const MrpMoby& m : sh.mobys) have.push_back(m.moby);
    std::sort(have.begin(), have.end());
    static std::vector<const MrpMoby*> kept, other;
    kept.clear();
    other.clear();
    for (const MrpMoby& r : real.mobys) {
        if (std::binary_search(have.begin(), have.end(), r.moby)) {
            if (std::binary_search(g_extras.left_out.begin(), g_extras.left_out.end(), r.moby)) ++g_xs.twice;  // (left out, drawn all the same: never seen)
            continue;
        }
        if (std::binary_search(g_extras.left_out.begin(), g_extras.left_out.end(), r.moby) && !r.rt && !r.other_view) {
            kept.push_back(&r);
        } else {
            other.push_back(&r);
        }
    }
    auto before = [](const MrpMoby& a, const MrpMoby& b) { return a.deferred != b.deferred ? !a.deferred : a.moby < b.moby; };
    size_t i = 0, k = 0;
    while (i < sh.mobys.size() || k < kept.size()) {
        if (k == kept.size() || (i < sh.mobys.size() && before(sh.mobys[i], *kept[k]))) moby_append(sh, sh.mobys[i++], out, false);
        else moby_append(real, *kept[k++], out, true);
    }
    for (const MrpMoby* r : other) moby_append(real, *r, out, false);
    g_xs.kept += kept.size();
    g_xs.extras += sh.mobys.size();
    g_xs.other += other.size();
    std::swap(sh, out);
    if (g_extras.cmp) {
        lod_keep_real(real, g_whole_frame);  // (the whole run's scene as the frame would have drawn it)
        const std::string d = scene_differs(g_whole_frame, sh);
        g_xs.check.check(d.empty(), "frame " + std::to_string(g_frame_no) + ": " + d);
    }
}
}  // namespace

// orig: (host) see mrp_scene.h
void mrp_scene_extras_report() {
    if (g_parts_mode == 2) g_parts_check.report("moby parts (RAC1_PERF_MOBY_PARTS=2)", "mobys");
    if (g_parts_decoded != 0) std::printf("[perf] moby parts: %llu mobys without the draw loop's notes, their chains decoded\n", static_cast<unsigned long long>(g_parts_decoded));
    if (g_lod_key_bad != 0)
        std::printf("[lod] moby extras: the draw loop's key of a moby's distance decisions differed from its model or its tint's alpha %llu times\n",
                    static_cast<unsigned long long>(g_lod_key_bad));
    if (g_xs.frames == 0) return;
    const double n = static_cast<double>(g_xs.frames);
    std::printf("[lod] moby extras (RAC1_PERF_MOBY_EXTRAS): %llu shadow runs for the extras alone: %.1f mobys a frame kept from the real pass, %.1f drawn by the run, "
                "%.1f others of the real frame; left out and drawn all the same %llu\n",
                static_cast<unsigned long long>(g_xs.frames), static_cast<double>(g_xs.kept) / n, static_cast<double>(g_xs.extras) / n, static_cast<double>(g_xs.other) / n,
                static_cast<unsigned long long>(g_xs.twice));
    if (g_xs.check.compared != 0) g_xs.check.report("moby extras", "frames");
}

// orig: (host) the drop check's totals (mobys of the real pass the LOD scene missed)
void mrp_scene_lod_drop_report() {
    if (g_reads == 2)
        std::printf("[lod] scene reads (RAC1_PERF_SCENE_READS=2): %llu ranges compared, %llu differing\n", static_cast<unsigned long long>(g_reads_checked),
                    static_cast<unsigned long long>(g_reads_differing));
    if (g_drops.frames == 0) return;
    std::printf("[lod] moby scenes compared %llu: real-pass mobys missing from the LOD scene %llu (in %llu frames); %.1f real / %.1f LOD mobys a frame; LOD mobys "
                "without a pose or parts %llu; same-model mobys compared %llu, pose / matrix / parts differing %llu; kept from the real pass %llu, missing after that %llu\n",
                static_cast<unsigned long long>(g_drops.frames), static_cast<unsigned long long>(g_drops.dropped), static_cast<unsigned long long>(g_drops.frames_dropping),
                static_cast<double>(g_drops.real) / static_cast<double>(g_drops.frames), static_cast<double>(g_drops.shadow) / static_cast<double>(g_drops.frames),
                static_cast<unsigned long long>(g_drops.incomplete), static_cast<unsigned long long>(g_drops.compared), static_cast<unsigned long long>(g_drops.differing),
                static_cast<unsigned long long>(g_drops.kept), static_cast<unsigned long long>(g_drops.after_missing));
    std::printf("[lod] mobys both drew with the other model (near / far) %llu, of them with the same pose %llu\n", static_cast<unsigned long long>(g_drops.other_model),
                static_cast<unsigned long long>(g_drops.other_model_same_pose));
}

void mrp_scene_begin_frame() {
#if defined(__WIIU__)
    moby_poses_wait();  // (none out: a step's drawing waits for its own)
    g_taken_real = g_taken_draw = false;
    g_noting = false;
    mrpm::pose_frame();
#endif
    g_shadow_valid = false;
    g_extras.on = g_extras.cmp = false;
    MrpFrame& f = g_frame;
    f.mobys.clear();
#if defined(__WIIU__)
    f.shorts.clear();
    f.short_cam = f.short_used = f.view_ok = false;
    f.chain_runs.clear();
    f.chain_run_mobys = 0;
#endif
    f.parts.clear();
    f.unpacks.clear();
    f.joints.clear();
    f.records.clear();
    g_next_pose = 0;
    g_last_pose = ~size_t(0);
    g_have_camera = false;
}

void mrp_scene_end_frame() {
    const double t0 = g_prof ? now_ms() : 0.0;
#if defined(__WIIU__)
    moby_poses_wait();  // (a pass run without render_frame, which waits at its end)
    if (g_noting) notes_here(g_frame);  // (... or whose poses were never asked for)
    g_noting = false;
#endif
    MrpFrame& f = g_frame;
    ++g_frame_no;
    g_ram_end = ee_game_ram_end();  // (a session's RAM while its memory is on: its classes' packets above 64 MB)
    decode_all(f);
#if defined(__WIIU__)
    mrpm::pose_frame_end();
    direct_verify(f);
    {  // (testing: RAC1_MRP_SCENE_HASH=frame)
        static const bool per_frame = std::getenv("RAC1_MRP_SCENE_HASH") != nullptr && std::strcmp(std::getenv("RAC1_MRP_SCENE_HASH"), "frame") == 0;
        if (per_frame) {
            std::fprintf(stderr, "[scene-hash] frame %d: %016llx (%zu mobys, %zu parts)", g_frame_no, static_cast<unsigned long long>(scene_frame_hash(f)), f.mobys.size(),
                         f.parts.size());
            if (g_shadow_valid) std::fprintf(stderr, " draw %016llx", static_cast<unsigned long long>(scene_frame_hash(g_shadow_frame)));
            std::fprintf(stderr, "\n");
        }
    }
#endif
    if (g_check) {
        ++g_cs.frames;
        g_cs.scene_mobys += f.mobys.size();
        g_cs.scene_parts += f.parts.size();
        for (const MrpMoby& m : f.mobys) {
            // the record as the skinning reads it (the ring in RAM, filled by the fromSPR) against what the observer saw
            ++g_cs.record_cmp;
            bool same = true;
            for (uint32_t i = 0; i < m.record_qwords * 16 && same; i += 4)
                if (lwu(m.ring + i) != ru(f, m, i)) same = false;
            if (!same) {
                ++g_cs.record_ring_diff;
                mismatch("record: ring in RAM differs from the record sent", "moby " + std::to_string(m.moby));
            }
            if (m.joint_count == 0) {
                ++g_cs.pose_missing;
                mismatch("pose: no joint pass seen for a moby drawn", "moby " + std::to_string(m.moby));
            }
            if (m.class_ptr != 0) {
                ++g_cs.packet_count_cmp;
                const uint32_t want = lbu(m.class_ptr + (m.far_lod ? 5 : 4));
                if (m.packet_count != want && !m.shadow_mesh) {
                    ++g_cs.packet_count_diff;
                    mismatch("record: packet count != class byte", "moby " + std::to_string(m.moby));
                }
            }
            if (!m.shadow_mesh) {  // the lights: unit directions (or zero), colours in range
                ++g_cs.light_cmp;
                bool odd = false;
                for (int c = 0; c < 3; ++c) {
                    const MrpVec4& d = m.light_dir[c];
                    const float l2 = d.x * d.x + d.y * d.y + d.z * d.z;
                    if (!(l2 == 0.0f || (l2 > 0.99f && l2 < 1.01f))) odd = true;
                    const MrpVec4& k = m.light_col[c];
                    if (!(k.x >= 0.0f && k.x <= 4.0f && k.y >= 0.0f && k.y <= 4.0f && k.z >= 0.0f && k.z <= 4.0f)) odd = true;
                }
                if (odd) {
                    ++g_cs.light_odd;
                    mismatch("light: direction not unit / colour out of range", "moby " + std::to_string(m.moby) + " class " + std::to_string(m.class_id));
                }
            }
            if (lbu(m.moby + 0x31) == 0) ++g_cs.drawn_flag_zero;
            // the matrix is sent twice (the double buffer): both must be the same
            const MrpMat4* first = nullptr;
            for (uint32_t p = 0; p < m.part_count; ++p) {
                const MrpPart& pt = f.parts[m.part_first + p];
                for (uint32_t u = 0; u < pt.unpack_count; ++u) {
                    const MrpUnpack& up = f.unpacks[pt.unpack_first + u];
                    if (!up.is_matrix) continue;
                    const MrpMat4 mm = mat4_at(up.data);
                    if (first == nullptr) first = &m.model_to_view;
                    ++g_cs.matrix_dup_cmp;
                    if (std::memcmp(&mm, first, sizeof mm) != 0) {  // (info: shadow-mesh mobys, rewritten by a later pass; the parts carry their own matrix)
                        ++g_cs.matrix_dup_diff;
                        if (m.shadow_mesh) ++g_cs.matrix_dup_diff_shadow;
                    }
                }
            }
            if (m.part_count == 0) mismatch("chain: moby with no part decoded", "moby " + std::to_string(m.moby));
        }
        // the moby list's own view: the mobys the draw loop left flagged visible (+0x31, set at 0x255e38, cleared at 0x2566c0) are
        // the mobys the scene has (both ways)
        std::map<uint32_t, bool> in_scene;
        for (const MrpMoby& m : f.mobys) in_scene[m.moby] = true;
        for (uint32_t mb = lwu(OV(0x0015ffd8)); mb < lwu(OV(0x0015ffdc)) && lbu(mb + 0x20) != 0xff; mb += 0x100) {
            const bool flagged = static_cast<int8_t>(lbu(mb + 0x20)) >= 0 && lbu(mb + 0x31) != 0;
            const bool drawn = in_scene.count(mb) != 0;
            ++g_cs.list_cmp;
            if (flagged && !drawn) {
                ++g_cs.list_flag_not_drawn;
                ++g_cs.flag_classes[(lhu(mb + 0x34) & 0xc00) != 0 ? 10000 + lh(mb + 0xa6) : lh(mb + 0xa6)];  // (info, not a mismatch)
            }
        }
    }
    if (g_shadow_valid && g_extras.on) {
        extras_merge(f, g_shadow_frame);
    } else if (g_shadow_valid) {
        lod_drop_check(f, g_shadow_frame);
        lod_keep_real(f, g_shadow_frame);
    }
#if defined(__WIIU__)
    if (std::getenv("RAC1_MRP_SCENE_HASH") != nullptr && std::strcmp(std::getenv("RAC1_MRP_SCENE_HASH"), "frame") != 0) {  // (testing: a hash of every drawn scene, to compare two runs draw for draw)
#else
    if (std::getenv("RAC1_MRP_SCENE_HASH") != nullptr) {  // (testing: a hash of every drawn scene, to compare two runs draw for draw)
#endif
        // (the whole scene in h; its kinds of data apart in hk - the mobys and their matrices, the joints, the records, the parts,
        // the unpacks' shape, the unpacks' data addresses, and of the records the lights and tint the renderer reads, +0x40..+0xbf
        // (not in h) - to tell what differs between two runs)
        static uint64_t h = 0xcbf29ce484222325ull, n = 0;
        static uint64_t hk[7] = {0xcbf29ce484222325ull, 0xcbf29ce484222325ull, 0xcbf29ce484222325ull, 0xcbf29ce484222325ull, 0xcbf29ce484222325ull, 0xcbf29ce484222325ull,
                                 0xcbf29ce484222325ull};
        auto add = [](int kind, const void* p, size_t k) {
            const uint8_t* b = static_cast<const uint8_t*>(p);
            for (size_t i = 0; i < k; ++i) {
                h = (h ^ b[i]) * 0x100000001b3ull;
                hk[kind] = (hk[kind] ^ b[i]) * 0x100000001b3ull;
            }
        };
        const MrpFrame& d = mrp_scene_draw();
        for (const MrpMoby& m : d.mobys) {
            add(0, &m.moby, 4);
            add(0, &m.far_lod, 1);
            add(0, &m.model_to_view, sizeof m.model_to_view);
            add(0, &m.tint, 4);
            if (m.joint_count != 0) add(1, &d.joints[m.joint_first], sizeof(MrpMat4) * m.joint_count);
            if (m.record_qwords != 0) add(2, &d.records[m.record_first], 16u * m.record_qwords);
            if (m.record_qwords >= 0xc) {
                const uint64_t keep = h;
                add(6, &d.records[m.record_first + 0x40], 0x80);
                h = keep;
            }
            for (uint32_t k = 0; k < m.part_count; ++k) {
                const MrpPart& p = d.parts[m.part_first + k];
                add(3, &p.mscal, 2);
                add(3, &p.model_to_view, sizeof p.model_to_view);
                add(3, &p.test, 8);
                add(3, &p.alpha, 8);
                for (uint32_t u = 0; u < p.unpack_count; ++u) {
                    const MrpUnpack& up = d.unpacks[p.unpack_first + u];
                    add(4, &up.cmd, 1);
                    add(4, &up.dest, 2);
                    add(4, &up.num, 2);
                    add(5, &up.data, 4);
                }
            }
        }
        if (++n % 100 == 0)
            std::fprintf(stderr, "[scene-hash] %llu frames: %016llx (mobys %08x joints %08x records %08x parts %08x unpacks %08x data %08x lights %08x)\n",
                         static_cast<unsigned long long>(n), static_cast<unsigned long long>(h), static_cast<uint32_t>(hk[0]), static_cast<uint32_t>(hk[1]), static_cast<uint32_t>(hk[2]),
                         static_cast<uint32_t>(hk[3]), static_cast<uint32_t>(hk[4]), static_cast<uint32_t>(hk[5]), static_cast<uint32_t>(hk[6]));
    }
    if (g_prof) {
        g_prof_decode_ms += now_ms() - t0;
        if (++g_prof_frames == 120) {
            std::printf("[prof] mrp_scene ms/frame: observers %.3f decode %.3f | %zu mobys %zu parts %zu unpacks %zu joints\n", g_prof_obs_ms / 120, g_prof_decode_ms / 120, f.mobys.size(),
                        f.parts.size(), f.unpacks.size(), f.joints.size());
            g_prof_obs_ms = g_prof_decode_ms = 0;
            g_prof_frames = 0;
        }
    }
}

bool mrp_scene_check_enabled() { return g_check; }

void mrp_scene_check_begin_chain(bool runs, bool previous) {
    g_chain_runs = runs;
    g_chain_previous = previous;
    if (!runs) ++g_cs.frames_no_chain;
    else if (previous) ++g_cs.frames_prev_chain;
    g_k = 0;
    g_frame_starts_other = 0;
}

void mrp_scene_check_start(const VUState& st, uint32_t start) {
    const MrpFrame& f = g_frame;
    ++g_cs.starts;
    if (g_chain_previous) return;  // (an older frame's chain: no scene to compare)
    if (start != 0xa && start != 0xe && start != 0x8 && start != 0xc) {
        ++g_cs.other_starts;
        ++g_frame_starts_other;
        return;
    }
    ++g_cs.part_starts;
    const uint32_t k = g_k++;
    if (k >= f.parts.size()) {
        mismatch("start: a VU1 moby start with no scene part", "k " + std::to_string(k));
        return;
    }
    const MrpPart& pt = f.parts[k];
    const MrpMoby& m = f.mobys[pt.moby_index];
    char buf[256];
    ++g_cs.mscal_cmp;
    if (pt.mscal != start) {
        std::snprintf(buf, sizeof buf, "part %u of moby %08x: chain MSCAL %x, VU1 start %x", k, m.moby, pt.mscal, start);
        mismatch("start: program address differs from the chain's MSCAL", buf);
    }
    // the buffer the program reads (moby_vu1.cpp 0x009 / 0x00b / 0x01a: vi13 = 0 for the starts 8 / c, xtop - 356 otherwise)
    const int32_t vi13 = (start == 0x8 || start == 0xc) ? 0 : static_cast<int32_t>(st.xtop & 0x3ff) - 356;
    const uint8_t* mem = st.mem.data();
    // projection block (6 vectors at 647 + vi13) and the model-to-view matrix (653 + vi13)
    ++g_cs.proj_cmp;
    for (uint32_t i = 0; i < 6; ++i) {
        uint32_t e[4];
        std::memcpy(e, &f.proj[i], 16);
        if (!qw_equal(mem, static_cast<uint32_t>(647 + vi13) + i, e)) {
            std::snprintf(buf, sizeof buf, "part %u moby %08x class %d: vector %u of the projection block", k, m.moby, m.class_id, i);
            mismatch("projection block: VU1 memory differs from the scene", buf);
            break;
        }
    }
    ++g_cs.matrix_cmp;
    if (static_cast<int32_t>(pt.matrix_dest) != 653 + vi13) {
        std::snprintf(buf, sizeof buf, "part %u moby %08x: buffer parity %x vs the program's %x (start %x xtop %x)", k, m.moby, pt.matrix_dest, 653 + vi13, start, st.xtop);
        mismatch("matrix buffer: the part's matrix address differs from the one the program reads", buf);
    }
    for (uint32_t i = 0; i < 4; ++i) {
        uint32_t e[4];
        std::memcpy(e, &pt.model_to_view.r[i], 16);
        if (!qw_equal(mem, static_cast<uint32_t>(653 + vi13) + i, e)) {
            std::snprintf(buf, sizeof buf, "part %u moby %08x class %d row %u (start %x xtop %x)", k, m.moby, m.class_id, i, start, st.xtop);
            mismatch("model-to-view matrix: VU1 memory differs from the scene", buf);
            break;
        }
    }
    // every UNPACK of the part: re-unpacked here from the EE data, compared with VU1 memory
    for (uint32_t u = 0; u < pt.unpack_count; ++u) {
        const MrpUnpack& up = f.unpacks[pt.unpack_first + u];
        ++g_cs.unpack_cmp;
        if (up.cl != up.wl) {
            mismatch("unpack: cycle setting cl != wl (not checked)", "cmd " + std::to_string(up.cmd));
            continue;
        }
        const uint32_t base = static_cast<uint32_t>(up.dest) + (up.tops ? (st.xtop & 0x3ff) : 0u);
        for (uint32_t n = 0; n < up.num; ++n) {
            uint32_t e[4], mask;
            unpack_vector(up, n, e, mask);
            ++g_cs.unpack_qw;
            const uint32_t* got = reinterpret_cast<const uint32_t*>(&mem[((base + n) & 0x3ff) << 4]);
            bool ok = true;
            for (int c = 0; c < 4; ++c)
                if (((mask >> c) & 1) != 0 && got[c] != e[c]) ok = false;
            if (!ok) {
                std::snprintf(buf, sizeof buf, "part %u moby %08x class %d unpack cmd %02x dest %03x%s vector %u/%u: %08x %08x %08x %08x vs %08x %08x %08x %08x", k, m.moby, m.class_id, up.cmd, up.dest,
                              up.tops ? "+TOPS" : "", n, up.num, got[0], got[1], got[2], got[3], e[0], e[1], e[2], e[3]);
                mismatch(std::string("unpack: VU1 memory differs from the chain's data (cmd ") + std::to_string(up.cmd) + (up.is_matrix ? ", matrix)" : ")"), buf);
                break;
            }
        }
    }
}

void mrp_scene_check_end_chain() {
    const MrpFrame& f = g_frame;
    if (g_chain_previous || !g_chain_runs) return;
    if (g_k != f.parts.size()) {
        ++g_cs.frames_start_count_diff;
        char buf[128];
        std::snprintf(buf, sizeof buf, "VU1 moby part starts %u, scene parts %zu (%zu mobys)", g_k, f.parts.size(), f.mobys.size());
        mismatch("frame: VU1 start count differs from the scene's part count", buf);
    }
}

void mrp_scene_report() {
    if (!g_check) return;
    const CheckStats& s = g_cs;
    std::printf("[mrp-check] frames %llu: scene mobys %llu parts %llu | VU1 starts %llu (moby part starts %llu, other programs %llu)\n", (unsigned long long)s.frames, (unsigned long long)s.scene_mobys,
                (unsigned long long)s.scene_parts, (unsigned long long)s.starts, (unsigned long long)s.part_starts, (unsigned long long)s.other_starts);
    std::printf("[mrp-check] compared: mscal %llu, projection blocks %llu, matrices %llu, unpacks %llu (%llu vectors), records vs ring %llu (diff %llu), matrix uploads twice %llu (info: differ %llu, of them shadow-mesh mobys %llu), packet counts %llu (diff %llu), moby list entries %llu (flagged visible, not in scene %llu), lights checked %llu (not unit / out of range %llu)\n",
                (unsigned long long)s.mscal_cmp, (unsigned long long)s.proj_cmp, (unsigned long long)s.matrix_cmp, (unsigned long long)s.unpack_cmp, (unsigned long long)s.unpack_qw,
                (unsigned long long)s.record_cmp, (unsigned long long)s.record_ring_diff, (unsigned long long)s.matrix_dup_cmp, (unsigned long long)s.matrix_dup_diff, (unsigned long long)s.matrix_dup_diff_shadow,
                (unsigned long long)s.packet_count_cmp, (unsigned long long)s.packet_count_diff, (unsigned long long)s.list_cmp, (unsigned long long)s.list_flag_not_drawn,
                (unsigned long long)s.light_cmp, (unsigned long long)s.light_odd);
    std::printf("[mrp-check] decode: chains %llu tags %llu overruns %llu open parts %llu unusual VIF %llu guard %llu tags outside RAM %llu | drawn moby with +0x31 == 0: %llu\n", (unsigned long long)g_dec.chains,
                (unsigned long long)g_dec.tags, (unsigned long long)g_dec.overruns, (unsigned long long)g_dec.open_parts, (unsigned long long)g_dec.unusual_vif, (unsigned long long)g_dec.guard, (unsigned long long)g_dec.bad_tags,
                (unsigned long long)s.drawn_flag_zero);
    for (const auto& kv : s.flag_classes)
        std::printf("[mrp-check] info: class %d%s: %llu moby-frames with +0x31 set but not drawn (stale flag: the loop ended early / the shadow-only entry)\n", kv.first % 10000, kv.first >= 10000 ? " (shadow caster)" : "",
                    (unsigned long long)kv.second);
    std::printf("[mrp-check] frames whose chain was not kicked (scene not run: %llu) or was the previous frame's (%llu): not compared\n", (unsigned long long)s.frames_no_chain, (unsigned long long)s.frames_prev_chain);
    if (s.classes.empty()) std::printf("[mrp-check] mismatch classes: none\n");
    for (const auto& kv : s.classes) std::printf("[mrp-check] MISMATCH CLASS x%llu: %s (first: %s)\n", (unsigned long long)kv.second, kv.first.c_str(), s.examples.at(kv.first).c_str());
}

}  // namespace rac1
