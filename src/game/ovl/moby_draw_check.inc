// RAC1_WIIU_STEP_FAST=2 (testing; step_fast.h), included by moby_draw.cpp after the draw loop (the Wii U only): the loop run twice over
// the same state in the MRP-only pass, by its own code and with moby_draw_step.inc's forms, and everything it leaves compared bit for bit:
// the scratchpad, the frame's packets, the skinning ring, the mobys' drawn bytes, the lists after them, the VU0's registers, the place
// returned, the loop's own notes and every call of the observer (its arguments, the record, the parts). The game goes on with the
// second's; the real observer hears the second run alone.
// orig: (host)
struct LoopSeen {
    uint32_t a[8], mscal, lod;
    MobyDrawParts noted;
    std::vector<uint32_t> record;
    std::vector<MobyDrawPart> parts;
    bool operator==(const LoopSeen& o) const {
        if (std::memcmp(a, o.a, sizeof a) != 0 || mscal != o.mscal || lod != o.lod || std::memcmp(&noted, &o.noted, sizeof noted) != 0 || record != o.record || parts.size() != o.parts.size()) return false;
        for (size_t i = 0; i < parts.size(); ++i) {
            const MobyDrawPart &x = parts[i], &y = o.parts[i];
            if (x.mscal != y.mscal || x.matrix_dest != y.matrix_dest || x.gs_qwc != y.gs_qwc) return false;
            if (x.matrix_dest != 0 && std::memcmp(x.matrix, y.matrix, sizeof x.matrix) != 0) return false;
            if (x.gs_qwc != 0 && std::memcmp(x.gs, y.gs, sizeof x.gs) != 0) return false;
        }
        return true;
    }
};
std::vector<LoopSeen> g_seen[2];
int g_seeing = 0;
MobyDrawObserver g_seen_by = nullptr;
void loop_seen(uint32_t moby, uint32_t cb, uint32_t ce, uint32_t ring, uint32_t spr_rec, uint32_t qwords, uint32_t far_lod, uint32_t deferred, const MobyDrawPart* parts, uint32_t nparts) {
    LoopSeen& s = g_seen[g_seeing].emplace_back();
    const uint32_t a[8] = {moby, cb, ce, ring, spr_rec, qwords, far_lod, deferred};
    std::memcpy(s.a, a, sizeof a);
    s.mscal = g_moby_draw_mscal, s.lod = g_moby_draw_lod, s.noted = g_moby_draw_parts;
    for (uint32_t i = 0; i < qwords * 4; ++i) s.record.push_back(lwu(spr_rec + 4 * i));
    if (parts != nullptr) s.parts.assign(parts, parts + nparts);
    if (g_seeing == 1 && g_seen_by != nullptr) g_seen_by(moby, cb, ce, ring, spr_rec, qwords, far_lod, deferred, parts, nparts);
}
[[gnu::noinline]] uint32_t moby_draw_loop_check(uint32_t a0_in, uint32_t a1_in, int32_t a2_in, uint32_t a3_in) {
    static stepfast::Check check("the moby draw loop");
    static stepfast::State state;
    NoFlags fl;
    const uint32_t packets = lwu(OV(0x001611c0)), limit = lwu(OV(0x001611c8)), ring_end = moby_ring_end(a1_in);
    state.ranges.clear();
    state.add(SPR, 0x4000);
    state.add(packets, limit > packets && limit - packets < 0x8000u ? limit - packets : 0x8000u);
    if (ring_end > a1_in) state.add(a1_in, ring_end - a1_in);
    state.add(OV(0x0015fff8), 8), state.add(OV(0x001611c0), 4), state.add(OV(0x00160000), 4), state.add(OV(0x001ac200), 0x400), state.add(OV(0x001ac600), 0x200);
    std::vector<uint32_t> drawn[3];  // (the mobys' words +0x30: before, after the first run, after the second)
    const uint32_t stop = (static_cast<uint32_t>(a2_in) << 8) + a0_in;
    const auto words = [&](std::vector<uint32_t>& w) {
        for (uint32_t m = a0_in; m != stop && lbu(m + 0x20) != 0xffu; m += 0x100) w.push_back(lwu(m + 0x30));
    };
    words(drawn[0]);
    const MobyDrawObserver real = g_moby_draw_observer;
    const MobyDrawUse use0 = g_moby_draw_use;
    const uint32_t from0 = g_ring_from;
    g_seen[0].clear(), g_seen[1].clear();
    g_seen_by = real, g_moby_draw_observer = &loop_seen;
    state.begin();
    g_seeing = 0, g_loop_step = false;
    const uint32_t r0 = draw_loop(fl, a0_in, a1_in, a2_in, a3_in);
    const MobyDrawUse use1 = g_moby_draw_use;
    const uint32_t from1 = g_ring_from;
    words(drawn[1]);
    state.swap();
    for (size_t i = 0; i < drawn[0].size(); ++i) sw(a0_in + static_cast<uint32_t>(i) * 0x100 + 0x30, drawn[0][i]);
    g_moby_draw_use = use0, g_ring_from = from0;
    g_seeing = 1, g_loop_step = true;
    const uint32_t left = g_loop_left, r1 = draw_loop(fl, a0_in, a1_in, a2_in, a3_in);
    words(drawn[2]);
    g_moby_draw_observer = real;
    bool same = state.same(check);
    const auto also = [&](bool ok, const char* what) {
        if (!ok && same && check.shown < 4) std::printf("[step-check] the moby draw loop: %s\n", what);
        same = same && ok;
    };
    also(r0 == r1, "the place returned"), also(drawn[1] == drawn[2], "the mobys' drawn bytes");
    also(std::memcmp(&use1, &g_moby_draw_use, sizeof use1) == 0 && from1 == g_ring_from, "the capacities' account");
    also(g_seen[0].size() == g_seen[1].size(), "how many mobys");
    for (size_t i = 0; same && i < g_seen[0].size(); ++i) also(g_seen[0][i] == g_seen[1][i], "what the observer was given");
    check.other += g_loop_left - left;
    check.note(same);
    return r1;
}
