// RAC1_WIIU_STEP_FAST (step_fast.h) in the draw loop, included by moby_draw.cpp inside its anonymous namespace (the Wii U only): the
// loop's own code stays as it is and runs wherever these leave off; each of them leaves the EE's memory, the VU0's registers and what
// the observer is given as the loop's code would have (=0: the loop's code alone; =2: moby_draw_loop_check below).
//  - MobyScan: the mobys the loop does not draw - most of a level's: hidden, past their draw distance, out of the view - looked at eight
//    at a time in plain floats and passed over. Each cost the loop a dozen called VU0 ops and two lines
//    read from memory one after the other.
//  - MobyBody: a drawn moby from 0x255e48 to its parts: its floats in one block of paired singles, its record's words in their places.
//  - record_out: a skinning record to the ring in whole cache lines, made there before they are written and not read from memory first.
// orig: (host)

// The registers are left right without working them out for a moby passed over: a moby the loop draws writes every lane the test of an
// earlier one wrote; where the list ends without one (or with a number whose sign or rounding is the loop's own business), the last
// moby that came as far as each step of the test goes through the loop's own code again, in the list's order: the last writers.
struct MobyScan {
    float cx, cy, cz;                          // vf24: the camera's place x 1024
    float ax, ay, az, bx, by, bz, gx, gy, gz;  // vf25..vf27: the view's turn
    float front, kx, ky, wx, wy;               // vf19.x; vf20.xy: the sides by the depth; vf22.xy: by the sphere's radius
    int32_t far_cap;                           // the draw distances' own limit (0x15fff0)
    const uint8_t* masks;                      // the visibility masks (0x3800)
    uint32_t end;                              // the list's end, for a list with a count
    uint32_t shadow;                           // the flags of a moby that waits for its drop shadow (0: this list has none)
    bool on = false;
    uint32_t last[6] = {};           // the last moby passed over that came past each step of the test
    uint32_t again[7], again_n = 0;  // the mobys the loop's code still goes through before the scan goes on, the last first

    void begin(const Vf* v, uint32_t list_end, uint32_t cap, int32_t wait) {
        using stepfast::daz;
        cx = daz(v[24].v[0]), cy = daz(v[24].v[1]), cz = daz(v[24].v[2]);
        ax = daz(v[25].v[0]), ay = daz(v[25].v[1]), az = daz(v[25].v[2]);
        bx = daz(v[26].v[0]), by = daz(v[26].v[1]), bz = daz(v[26].v[2]);
        gx = daz(v[27].v[0]), gy = daz(v[27].v[1]), gz = daz(v[27].v[2]);
        front = daz(v[19].v[0]);
        kx = daz(v[20].v[0]), ky = daz(v[20].v[1]), wx = daz(v[22].v[0]), wy = daz(v[22].v[1]);
        far_cap = static_cast<int32_t>(cap);
        masks = stepfast::rd<uint8_t>(SPR + 0x3800);
        end = list_end;
        shadow = wait > 0 ? static_cast<uint32_t>(wait) : 0u;
        // (a constant with exponent 255: the loop's code alone)
        const float odd = (cx - cx) + (cy - cy) + (cz - cz) + (ax - ax) + (ay - ay) + (az - az) + (bx - bx) + (by - by) + (bz - bz) + (gx - gx) + (gy - gy) + (gz - gz) + (front - front) +
                          (kx - kx) + (ky - ky) + (wx - wx) + (wy - wy);
        on = stepfast::plain(odd) && v[11].v[0] == 1.0f && v[11].v[1] == -1.0f;
    }
    // the next moby the loop's code goes on with, from `m` on
    [[gnu::always_inline]] inline uint32_t next(uint32_t m) { return again_n != 0 ? again[--again_n] : scan(m); }

private:
    [[gnu::noinline]] uint32_t scan(uint32_t m) {
        using stepfast::daz;
        const bool lead = stepfast::asks(1), plain_lod = g_moby_lod_read_scale == 1.0f;
        for (const uint32_t* p = stepfast::rd<uint32_t>(m);; p += 8 * 0x40, m += 8 * 0x100) {
            // how far each of the next eight comes by its second line alone (its state, flags, masks; its place comes with it, the line
            // before)
            uint32_t come[8], n = 0;
            bool over = false;
            for (; n < 8; ++n) {
                const uint32_t* const q = p + n * 0x40;
                over = m + n * 0x100 == end;
                if (over) break;
                if (lead) stepfast::ahead(q + 0x120 / 4);
                const uint32_t s = q[0x20 / 4], t = q[0x34 / 4];
                if ((s & 0x80u) != 0) {
                    over = (s & 0xffu) == 0xffu;
                    if (over) break;
                    come[n] = 0;  // (dead)
                } else if (((t >> 16) & 0xffu & masks[(t >> 24) ^ 3u]) == 0) {
                    come[n] = 1;  // (its part of the level not in sight)
                } else if ((t & 0x81u) != 0) {
                    come[n] = 2;  // (hidden)
                } else {
                    come[n] = 3;
                    if (lead) stepfast::ahead(q);
                }
            }
            for (uint32_t k = 0; k < n; ++k) {
                const uint32_t* const q = p + k * 0x40;
                const uint32_t at = m + k * 0x100;
                uint32_t r = come[k];
                if (r == 3) {
                    // the loop's own ops (0x255d18..0x255e38), each lane where it was
                    const float* const f = reinterpret_cast<const float*>(q);
                    const float x = daz(f[0]), y = daz(f[1]), z = daz(f[2]), w = daz(f[3]);
                    int32_t d = static_cast<int16_t>(q[0x30 / 4] >> 16);
                    if (d > 0 && !plain_lod) d = lod_read(at, d, lod_reach(d));
                    const float dx = x - cx, dy = y - cy, dz = z - cz;
                    const float reach = static_cast<float>(static_cast<int32_t>(static_cast<uint32_t>(min32(d, far_cap)) << 10)) - w;
                    float vz = az * dx, vx = ax * dx, vy = ay * dx;
                    vz = vz + bz * dy, vx = vx + bx * dy, vy = vy + by * dy;
                    vz = vz + gz * dz, vx = vx + gx * dz, vy = vy + gy * dz;
                    const float beyond = reach - (vz - w);  // (negative: past its draw distance)
                    const float behind = front - (w + vz);  // (not negative: behind the camera)
                    const float side = kx * vz - (__builtin_fabsf(vx) - wx * w), over_ = ky * vz - (__builtin_fabsf(vy) - wy * w);  // (negative: past a side, the top or the bottom)
                    const float odd = beyond - beyond;
                    if (!(odd == 0.0f)) r = 6;  // (a number of the moby's with exponent 255: x, y, z and w are all in `beyond`)
                    else if (beyond < 0.0f) r = 3;
                    else if (!(beyond > 0.0f)) r = 6;  // (a zero: its sign the loop's business, here and below)
                    else if (behind > 0.0f) r = 4;
                    else if (!(behind < 0.0f)) r = 6;
                    else if ((q[0x34 / 4] & shadow) != 0) r = 7;
                    else if (over_ < 0.0f) r = 4;
                    else if (!(over_ > 0.0f)) r = 6;
                    else if (side < 0.0f) r = 5;
                    else r = side > 0.0f ? 7 : 6;
                    if (r == 7) {  // (drawn: every lane of an earlier one's is written by the loop's test of this one)
                        for (uint32_t& l : last) l = 0;
                        return at;
                    }
                    if (r == 6) return stop(at);
                }
                switch (r) {
                case 5: last[5] = at; [[fallthrough]];
                case 4: last[4] = at; [[fallthrough]];
                case 3: last[3] = at; [[fallthrough]];
                case 2: last[2] = at; [[fallthrough]];
                case 1:
                    last[1] = at;
                    if ((q[0x30 / 4] & 0xff00u) != 0) sb(at + 0x31, 0);
                    [[fallthrough]];
                default: last[0] = at;
                }
            }
            if (over) return stop(m + n * 0x100);
        }
    }
    // `m` the loop's, after the last writers
    uint32_t stop(uint32_t m) {
        again[again_n++] = m;
        for (uint32_t j = 0; j < 6; ++j)
            if (last[j] != 0 && (j == 0 || last[j] != last[j - 1])) again[again_n++] = last[j];
        for (uint32_t& l : last) l = 0;
        return again[--again_n];
    }
};

struct MobyBody {
    // what the block of floats takes at every moby, clean (a denormal the signed zero)
    struct alignas(8) {
        float one, zero, cam[3], k, w12, w13, w14, none, view[16];
    } k;
    bool on = false;
    // what the loop's code goes on with
    uint32_t s0, s1, t5, t6, t6_hi, t7, at, blend;

    void begin(const Vf* v) {
        using stepfast::daz;
        k.one = 1.0f, k.zero = 0.0f, k.none = 0.0f;
        for (int i = 0; i < 3; ++i) k.cam[i] = daz(v[24].v[i]);
        k.k = daz(v[24].v[3]);
        k.w12 = daz(v[12].v[3]), k.w13 = daz(v[13].v[3]), k.w14 = daz(v[14].v[3]);
        float odd = 0.0f;
        for (int i = 0; i < 16; ++i) k.view[i] = daz(v[28 + (i >> 2)].v[i & 3]);
        for (const float x : k.view) odd = odd + (x - x);
        for (const float x : k.cam) odd = odd + (x - x);
        odd = odd + (k.k - k.k) + (k.w12 - k.w12) + (k.w13 - k.w13) + (k.w14 - k.w14);
        on = stepfast::plain(odd) && v[0].v[0] == 0.0f && v[0].v[1] == 0.0f && v[0].v[2] == 0.0f && v[0].v[3] == 1.0f && g_parts.size() >= 2;
    }
    // 0x255e48..0x2562f8 for the moby `m`: `rec` its record, `near` its group's nearest depth (a3 + 0x3a00), `count` its class's
    // counters (t1). With two light sets the lights are left to the loop's code (`blend`). False: nothing done but words the loop's
    // code writes again (a number with exponent 255)
    [[gnu::noinline]] bool run(uint32_t m, Vf* v, uint32_t rec, uint32_t near_at, uint32_t count_at) {
        const uint32_t* const q = stepfast::rd<uint32_t>(m);
        const uint32_t depth = f2u(v[1].v[0]), left = f2u(v[3].v[1]), lights = q[0x38 / 4];
        uint32_t set = lights & 0xffu;
        if (set >= 0x7fu) set = 0;
        if (set >= 0x10u) return false;  // (past the light block: whatever the loop keeps there, at the moment its own code reads it)
        at = (set << 6) + SPR;
        uint32_t* const r = stepfast::wr<uint32_t>(rec, 0xc0);
        const float x3 = v[3].v[0], y3 = v[3].v[1];
        float odd;
        static_assert(sizeof(MobyDrawPart) == 104 && offsetof(MobyDrawPart, matrix) == 4 && sizeof(k) == 104 && offsetof(decltype(k), view) == 40);
        __asm__ volatile(
            "psq_l 0,16(%[m]),0,0\n\tlfs 1,0(%[k])\n\tpsq_l 2,192(%[m]),0,0\n\tlfs 3,44(%[m])\n\tps_mul 4,0,1\n\tlfs 5,24(%[m])\n\tps_mul 6,2,1\n\t"
            "lfs 7,20(%[k])\n\tpsq_l 8,40(%[k]),0,0\n\tps_mul 9,3,1\n\tpsq_l 10,200(%[m]),0,0\n\tps_mul 11,5,1\n\tpsq_l 12,8(%[k]),0,0\n\tps_muls0 13,4,7\n\t"
            "ps_muls0 14,6,9\n\tpsq_l 15,56(%[k]),0,0\n\tps_muls0 16,11,7\n\tpsq_l 17,48(%[k]),0,0\n\tpsq_l 18,64(%[k]),0,0\n\tps_sub 19,13,12\n\t"
            "ps_mul 20,10,1\n\tlfs 21,16(%[k])\n\tps_muls0 22,17,14\n\tps_muls0 0,8,19\n\tps_muls0 2,8,14\n\tpsq_l 3,80(%[k]),0,0\n\tps_muls0 5,20,9\n\t"
            "lwz 0,44(%[m])\n\tpsq_l 4,72(%[k]),0,0\n\tps_sub 11,16,21\n\tps_muls1 7,15,19\n\tpsq_l 12,216(%[m]),0,0\n\tpsq_l 13,96(%[k]),0,0\n\t"
            "ps_muls0 10,17,19\n\tps_muls1 16,18,19\n\tps_muls0 21,4,11\n\tps_mul 19,12,1\n\tps_add 12,10,16\n\tps_muls0 10,3,11\n\tsrawi 9,0,31\n\tli 10,0\n\t"
            "ps_muls1 16,18,14\n\tps_muls1 11,15,14\n\tpsq_l 14,208(%[m]),0,0\n\tps_add 0,0,7\n\tpsq_l 7,224(%[m]),0,0\n\tps_add 12,12,10\n\tps_muls1 10,13,20\n\t"
            "ps_add 21,0,21\n\tps_muls0 0,3,5\n\tps_add 12,12,13\n\tps_add 16,22,16\n\tps_mul 22,14,1\n\tps_mul 14,7,1\n\tps_muls0 7,4,5\n\tstw 0,160(%[v])\n\t"
            "stw 9,164(%[v])\n\tps_muls0 5,22,9\n\tpsq_st 12,296(%[v]),0,0\n\tps_add 0,16,0\n\tps_add 16,2,11\n\tpsq_l 2,88(%[k]),0,0\n\tps_muls0 11,17,5\n\t"
            "lwz 11,44(%[l])\n\tstw 10,140(%[r])\n\tps_add 10,0,10\n\tps_muls1 0,18,5\n\tpsq_st 10,248(%[v]),0,0\n\tpsq_st 10,12(%[g]),0,0\n\tps_add 7,16,7\n\t"
            "ps_muls1 16,2,20\n\tpsq_st 10,116(%[g]),0,0\n\tps_muls1 10,15,5\n\tps_muls0 5,8,5\n\tps_add 16,7,16\n\tps_add 7,21,2\n\tps_merge00 21,20,19\n\t"
            "ps_muls0 20,19,9\n\tpsq_st 12,164(%[g]),0,0\n\tps_add 11,11,0\n\tps_add 0,5,10\n\tps_muls0 5,4,20\n\tpsq_st 16,240(%[v]),0,0\n\t"
            "psq_st 12,60(%[g]),0,0\n\tps_muls0 10,3,20\n\tpsq_st 16,108(%[g]),0,0\n\tps_muls0 12,14,9\n\tlfs 20,4(%[k])\n\tps_add 0,0,5\n\tlfs 5,28(%[k])\n\t"
            "ps_add 10,11,10\n\tps_muls1 11,15,12\n\tpsq_l 15,232(%[m]),0,0\n\tpsq_st 7,288(%[v]),0,0\n\tps_muls0 17,17,12\n\tpsq_st 7,156(%[g]),0,0\n\t"
            "ps_muls0 8,8,12\n\tps_muls1 12,18,12\n\tlwz 12,12(%[l])\n\tpsq_st 16,4(%[g]),0,0\n\tps_muls1 18,13,19\n\tps_mul 15,15,1\n\tps_sub 14,20,14\n\t"
            "ps_add 18,10,18\n\tpsq_st 20,144(%[r]),0,0\n\tpsq_st 18,264(%[v]),0,0\n\tps_muls0 10,15,9\n\tps_muls1 9,2,15\n\tps_add 11,8,11\n\t"
            "psq_st 18,28(%[g]),0,0\n\tps_muls0 8,4,10\n\tps_muls0 4,3,10\n\tps_muls1 3,2,19\n\tpsq_st 20,152(%[r]),0,0\n\tpsq_st 7,52(%[g]),0,0\n\t"
            "psq_l 10,16(%[l]),0,0\n\tps_add 2,11,8\n\tps_add 19,17,12\n\tps_add 8,0,3\n\tlfs 11,56(%[l])\n\tps_sub 17,20,15\n\tpsq_l 12,48(%[l]),0,0\n\t"
            "ps_add 3,2,9\n\tlfs 0,32(%[k])\n\tps_merge00 9,6,22\n\tpsq_st 8,20(%[g]),0,0\n\tps_merge11 2,6,22\n\tlfs 6,24(%[k])\n\tps_merge00 22,17,0\n\t"
            "psq_st 20,88(%[r]),0,0\n\tps_sub 17,20,21\n\tpsq_st 8,124(%[g]),0,0\n\tpsq_st 3,272(%[v]),0,0\n\tps_mul 0,12,1\n\tlfd 21,0(%[l])\n\tps_sub 12,20,9\n\t"
            "ps_add 9,19,4\n\tstw 12,160(%[r])\n\tpsq_st 22,232(%[v]),1,0\n\tps_mul 19,11,1\n\tps_muls1 4,13,15\n\tlfd 11,32(%[l])\n\tpsq_st 20,104(%[r]),0,0\n\t"
            "ps_merge00 15,14,6\n\tlfs 13,24(%[l])\n\tps_sub 6,20,2\n\tps_merge10 2,14,5\n\tpsq_st 17,224(%[v]),0,0\n\tps_mul 5,16,20\n\t"
            "psq_st 12,192(%[v]),0,0\n\tlwz 0,8(%[l])\n\tps_muls0 14,12,0\n\tps_mul 16,10,1\n\tpsq_st 8,256(%[v]),0,0\n\tps_add 10,9,4\n\tstfd 21,48(%[v])\n\t"
            "ps_mul 4,7,20\n\tpsq_st 6,208(%[v]),0,0\n\tps_mul 9,13,1\n\tpsq_st 15,200(%[v]),1,0\n\tps_muls0 7,15,0\n\tpsq_st 10,148(%[g]),0,0\n\t"
            "ps_muls0 13,12,16\n\tpsq_st 18,132(%[g]),0,0\n\tpsq_st 10,44(%[g]),0,0\n\tps_muls1 1,2,0\n\tps_muls1 12,6,0\n\tstw 10,124(%[r])\n\t"
            "stfd 11,128(%[r])\n\tps_muls1 18,6,16\n\tlwz 9,40(%[l])\n\tps_muls0 0,22,19\n\tpsq_st 20,168(%[r]),0,0\n\tps_add 6,14,12\n\tps_muls0 14,17,19\n\t"
            "lfd 12,8(%[l])\n\tpsq_st 2,216(%[v]),1,0\n\tps_add 19,7,1\n\tlfd 1,40(%[l])\n\tps_muls0 7,22,9\n\tstw 11,164(%[r])\n\tps_muls1 22,2,16\n\t"
            "psq_st 6,0(%[a]),0,0\n\tps_add 2,6,14\n\tps_muls0 6,17,9\n\tpsq_st 19,8(%[a]),0,0\n\tstfd 21,112(%[r])\n\tps_add 14,13,18\n\tps_madd 9,8,20,5\n\t"
            "stfd 11,64(%[v])\n\tps_muls0 17,15,16\n\tpsq_st 20,72(%[r]),0,0\n\tpsq_st 10,280(%[v]),0,0\n\tps_add 21,14,6\n\tpsq_st 2,32(%[v]),0,0\n\t"
            "ps_add 13,19,0\n\tps_add 18,17,22\n\tps_madd 8,21,20,4\n\tstw 0,120(%[r])\n\tstw 9,136(%[r])\n\tps_madd 5,3,20,9\n\tps_add 11,18,7\n\t"
            "psq_st 13,40(%[v]),0,0\n\tps_merge00 16,21,2\n\tstfd 12,56(%[v])\n\tps_madd 15,2,20,8\n\tpsq_st 3,140(%[g]),0,0\n\tpsq_st 3,36(%[g]),0,0\n\t"
            "ps_merge11 10,21,2\n\tps_merge00 6,11,13\n\tstfd 1,72(%[v])\n\tpsq_st 16,64(%[r]),0,0\n\tpsq_st 10,80(%[r]),0,0\n\tps_add 14,5,15\n\t"
            "psq_st 6,96(%[r]),0,0\n\tps_sum0 %[odd],14,14,14\n\t"
            : [odd] "=&f"(odd)
            : [k] "b"(&k), [m] "b"(q), [l] "b"(stepfast::rd<uint32_t>(at + 0x2000)), [v] "b"(v), [a] "b"(&acc()), [r] "b"(r), [g] "b"(g_parts.data())
            : "fr0", "fr1", "fr2", "fr3", "fr4", "fr5", "fr6", "fr7", "fr8", "fr9", "fr10", "fr11", "fr12", "fr13", "fr14", "fr15", "fr16", "fr17", "fr18", "fr19", "fr20", "fr21", "fr22", "r0", "r9", "r10", "r11", "r12", "cr0", "xer", "memory");
        if (!stepfast::plain(odd)) {
            v[3].v[0] = x3, v[3].v[1] = y3;
            return false;
        }
        const bool plain_lod = g_moby_lod_read_scale == 1.0f;
        int32_t* const near_ = stepfast::wr<int32_t>(near_at, 4);
        *near_ = min32(static_cast<int32_t>(depth), *near_);
        const uint32_t flags = q[0x34 / 4], cls = q[0x24 / 4], w70 = q[0x70 / 4];
        const uint32_t* const c = stepfast::rd<uint32_t>(cls);
        // the fade near its draw distance, the colour with its alpha by it, as floats 65536 + byte
        const uint32_t fade = static_cast<uint32_t>(min32(static_cast<int32_t>(left >> 7), 0x80));
        const uint32_t rgba = q[0x3c / 4] | ((fade * (q[0x20 / 4] >> 24)) >> 7) << 24;
        t6 = (flags & 0x208u) | (fade < 0x80u ? 8u : 0u);
        for (uint32_t i = 0; i < 4; ++i) r[0xb0 / 4 + i] = ((rgba >> (8 * i)) & 0xffu) | 0x47800000u;
        // the shadow mesh's fade with the depth, the model by the distance
        t7 = w70 >> 24;
        if (t7 != 0) {
            const int32_t d = static_cast<int32_t>((t7 << 10) - depth);
            t7 = d <= 0 ? 0u : static_cast<uint32_t>(min32(static_cast<int32_t>(static_cast<uint32_t>(d) >> 7), 0x80));
        }
        uint32_t lod = (w70 >> 16) & 0xffu;
        if (!plain_lod) lod = static_cast<uint32_t>(lod_read(m, static_cast<int32_t>(lod), 0xff));
        int32_t near_depth = min32(static_cast<int32_t>(depth), 0x30000);
        if (near_depth < 0) near_depth = 0;
        const bool low = static_cast<int32_t>(static_cast<uint32_t>(near_depth) - (lod << 10)) > 0;
        const uint32_t meshes = c[1], joints_ = c[2];
        t6_hi = low ? 1u : 0u;
        uint8_t* const counts = stepfast::wr<uint8_t>(count_at & ~3u, 4);  // (the class's pair of counters: a halfword's two bytes)
        ++counts[((count_at & 3u) + t6_hi) ^ 3u];
        const uint32_t first = low ? meshes & 0xffu : 0u, parts = low ? (meshes >> 8) & 0xffu : meshes & 0xffu, joints = low ? (joints_ >> 8) & 0xffu : joints_ & 0xffu;
        r[0] = parts, r[1] = q[0x54 / 4], r[2] = q[0x60 / 4], r[3] = q[0x64 / 4];
        r[4] = joints, r[5] = t7, r[6] = c[6], r[7] = c[5];
        s1 = c[0] + (first << 4), s0 = s1 + (parts << 4);
        if (joints != 0) {  // animated: its two animation records
            const uint32_t pose = q[0x50 / 4], a = q[0x68 / 4], b = q[0x6c / 4];
            if (((pose >> 16) & 0xffu) == pose >> 24 && (pose & 0xffu) + 1u == ((pose >> 8) & 0xffu)) r[4] = joints | 0x0400u << 16;
            const uint32_t* const x = stepfast::rd<uint32_t>(a);
            r[8] = a + 0x10u, r[9] = x[1] >> 16, r[10] = x[2], r[11] = x[3];
            const uint32_t* const y = stepfast::rd<uint32_t>(b);
            r[12] = b + 0x10u, r[13] = y[1] >> 16, r[14] = y[2], r[15] = y[3];
        }
        t5 = flags & 0x10u, blend = (lights >> 16) & 0xffu;
        return true;
    }
    // the parts of a moby neither faded nor alpha-tested, in the MRP-only pass (0x2564c8..): their places walked, their words in the
    // record from `t8` on, the observer's list. `placed`: the first two's matrices are there already
    [[gnu::noinline]] void parts(uint32_t s1_, uint32_t n, uint32_t& t8, uint32_t& sp, int32_t& s4, uint32_t mscal, const Vf* rows, bool placed) {
        if (g_parts.size() < n + 1) g_parts.resize(2 * g_parts.size() > n + 1 ? 2 * g_parts.size() : n + 1);
        const uint32_t* s = stepfast::rd<uint32_t>(s1_);
        uint32_t* r = stepfast::wr<uint32_t>(t8, n * 8);
        MobyDrawPart* g = g_parts.data();
        uint32_t at_ = sp;
        for (uint32_t i = 0; i < n; ++i, ++g, s += 4, r += 2) {
            s4 = -s4;
            g->mscal = static_cast<uint16_t>(mscal), g->gs_qwc = 0;
            if (i < 2) {
                g->matrix_dest = s4 > 0 ? 0x28d : 0x129;
                if (!placed) std::memcpy(g->matrix, rows, 64);
                at_ += 0x50;
            } else {
                g->matrix_dest = 0;
            }
            const uint32_t d = s[3];
            r[0] = (s[2] << 4) | (d & 0xffu), r[1] = at_ + 0x20;
            at_ += 0x40 + ((((d >> 16) & 0xffu) + ((d >> 8) & 0xffu)) << 4);
        }
        sp = at_, t8 += n * 8;
        part_begin(n);
    }
};

// orig: (host) the skinning record's quadwords from the scratchpad's `from` to the ring's `to`
void record_out(uint32_t to, uint32_t from, uint32_t qwc) {
    if (qwc == 0) return;
    const double* s = stepfast::rd<double>(from);
    double* d = stepfast::wr<double>(to, qwc * 16);
    stepfast::lines_new(d, qwc * 16);
    for (; qwc >= 2; qwc -= 2, s += 4, d += 4) {
        const double a = s[0], b = s[1], c = s[2], e = s[3];  // (words moved as they are)
        d[0] = a, d[1] = b, d[2] = c, d[3] = e;
    }
    if (qwc != 0) {
        const double a = s[0], b = s[1];
        d[0] = a, d[1] = b;
    }
}
