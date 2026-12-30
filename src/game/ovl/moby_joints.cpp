// The engine computes the matrices. The game retains the scratchpad layout
// and work records of the original transfers for the next drawing pass.
// Scratchpad while the pose is built: per joint 0x40 bytes at 0 (+0 the rotation quaternion, +0x10
// the scale (+0x1c set: scaled), +0x20 the translation (+0x2c the parent's record or 0), +0x30
// the second key's translation, +0x3c a list link), the keyframes from 0x2000, the bind matrices
// at 0x1c00. The RAM buffer `work`: +0 the lists' heads, +0x10 per joint 0x20 bytes (the scale
// keys); +0x1fc0 the transfer's DMA chain.
#include <game/ovl/moby_joints.h>
#include <rac/anim/pose.h>

#include <cstring>

#include <game/ovl/pose_lanes.h>

namespace rac1 {
namespace {
using namespace pose_detail;
using namespace vu0m;
// orig: (helper) two weighted quaternions summed (or, of opposite sense, subtracted) and
// normalised: vf16 the sum, vf17.x its squared length, vf18.y the dot
void blend_quats(LocalFlags& fl, int a, int b) {
    Vf* const v = vf();
    add(fl, v[16], v[a], v[b], XYZW);
    mul(fl, v[18], v[a], v[b], XYZW);
}
// orig: (helper) (the second half: the length, the shorter arc, Q = 1 / length)
void blend_quats_norm(LocalFlags& fl, int a, int b) {
    Vf* const v = vf();
    mul(fl, v[17], v[16], v[16], XYZW);
    dot_y(fl, v[18]);
    sum_x(fl, v[17]);
    if (neg(qlo(v[18]))) {
        sub(fl, v[16], v[a], v[b], XYZW);
        mul(fl, v[17], v[16], v[16], XYZW);
        sum_x(fl, v[17]);
    }
    q() = vrsqrt(v[0].v[3], v[17].v[0]);
}


void pose(uint32_t a0, uint32_t a1);
}  // namespace

MobyPoseMemo g_moby_pose_memo;

// orig: 0x00250fe0
void moby_joints_pose(uint32_t a0, uint32_t a1) {
    // orig: (host) the second moby pass's memo (mrp_pose_memo.h)
    if (g_moby_pose_memo.lookup != nullptr) {
        if (g_moby_pose_memo.lookup(a0)) return;
        pose(a0, a1);
        g_moby_pose_memo.store(a0);
        return;
    }
    pose(a0, a1);
}

namespace {
// orig: (helper) the pose itself (0x00250fe0)
void pose(uint32_t a0, uint32_t a1) {
    LocalFlags fl(regs());  // (host: the ops' flags in locals, the VU0's written back at the return: the same values)
    Vf* const v = vf();
    qset_xy(v[28], sx(a1));  // (the caller's s0..s2 parked in vf29..vf31: no such registers here)
    const int32_t n = lh(a0 + 0x10);
    auto* out = static_cast<math::Mat4*>(ee_ram_ptr(SPR));
    if (n == 0) {
        anim::pose_joints(a0, out);
        return;
    }
    // The second key may see old links beyond the declared joint count.
    // Read them before staging the DMA, then publish the matrices last.
    math::Mat4 result[anim::kMaxJoints];
    const int32_t matrices = anim::pose_joints(a0, result, a1);
    const uint32_t t7 = a0;
    const uint32_t un = static_cast<uint32_t>(n);
    // the transfer's chain at work + 0x1fc0: the joints' rest data, the first keyframe, the second
    // (the chain ended after the first when there is none)
    const uint32_t chain = a1 + 0x1fc0;
    sw(chain, 0x30000000u | un);
    sw(chain + 4, lwu(t7 + 0x18));
    const uint32_t key2 = lwu(t7 + 4);
    sw(chain + 0x10, (0x30000000u | lwu(t7 + 0x24)) & (key2 == 0 ? 0xffffu : 0xffffffffu));
    sw(chain + 0x14, lwu(t7 + 0x20));
    const int32_t flags = lh(t7 + 0x12);
    mulbc(fl, v[1], v[0], v[0].v[0], XYZW);
    mulbc(fl, v[2], v[0], v[0].v[0], XYZW);
    mr32(v[3], v[0]);
    addbc(fl, v[4], v[0], v[0].v[3], XYZ);
    sub(fl, v[4], v[0], v[0], W);
    sw(chain + 0x20, lwu(t7 + 0x34));
    sw(chain + 0x24, lwu(t7 + 0x30));
    addbc(fl, v[1], v[1], v[0].v[3], X);
    addbc(fl, v[2], v[2], v[0].v[3], Y);
    v[7] = lqc2(t7);
    uint32_t at = (un << 4) + SPR + 0x2000;  // the first key: quaternions, then its lists
    uint32_t k2 = (lwu(t7 + 0x24) << 4) + at;  // the second key
    uint32_t v0 = lhu(t7 + 0x28) + at, v1 = lhu(t7 + 0x2c) + at;
    uint32_t l1 = lhu(t7 + 0x38) + k2, l2 = lhu(t7 + 0x3c) + k2;
    subbc(fl, v[6], v[4], v[7].v[1], X);  // 1 - t
    mr32(v[7], v[7]);                 // t
    sw(at - 4, 0xffffffffu);
    sw(k2 - 4, 0xffffffffu);
    const uint32_t s1 = (lwu(t7 + 0x34) << 4) + k2;
    sw(s1 - 4, 0xffffffffu);
    const uint32_t t5 = static_cast<uint32_t>(qlo(v[28])) + 0x10;
    subbc(fl, v[5], v[0], v[0].v[3], X);
    sd(t5 - 0x10, 0);
    sd(t5 - 8, 0);
    spr_dma_to_chain(0x2000, chain, 0x104);

    // pose_joints owns the matrices. Preserve the DMA destinations, the work
    // lists and the tail of the unrolled loops outside those matrices.
    for (uint32_t i = 0; i < un; ++i) {
        const uint32_t r = t5 + i * 0x20;
        sqc2(r, v[4]);
        if (key2) sqc2(r + 0x10, v[4]);
    }
    for (uint32_t i = un; i % 4 != 0; ++i) {
        const Vf rest = lqc2(SPR + 0x2000 + i * 16);
        const uint32_t r = SPR + i * 0x40;
        sqc2(r + 0x20, rest);
        if (key2) {
            sqc2(r + 0x30, rest);
            sw(r + 0x3c, 0);
        }
    }

    // A key can name joints beyond this skeleton. The list links of these
    // extra slots survive, as do the values written through them. In particular
    // the second key tests the OLD +0x1c before replacing the work scale.
    const uint32_t last = SPR + un * 0x40;
    // Only the records of this skeleton are pose_joints'. A joint elsewhere is written as the original does: past the skeleton, or
    // at address 0, which an override not yet given its joint names (two heroes on level 10).
    const auto posed = [&](uint32_t j) { return j - SPR < un * 0x40; };
    uint32_t scale = a1, move = a1 + 4, own = a1 + 0xc;
    const auto record = [&](uint32_t first, uint32_t moves, uint32_t count, bool second) {
        for (uint32_t p = first; p != moves; p += 8) {
            const uint64_t bits = ld(p);
            const uint32_t j = lbu(p + 6);
            const bool local = !neg(bits);
            const uint32_t r = local ? t5 + j * 0x20 : SPR + j * 0x40;
            const uint32_t slot = r + (second || (!key2 && !local) ? 0x10 : 0);
            if (local || key2) {
                uint32_t& tail = local ? own : scale;
                if (!second || !lwu(r + (local ? 0x1cu : 0xcu))) {
                    sw(tail, r);
                    tail = r + 0xc;
                }
            }
            if (local || j >= un || (key2 && !second)) {
                unpack_u3(v[8], bits);
                itof_lanes(v[8], v[8], XYZ, 1.0f / 32768.0f);
                sqc2(slot, v[8]);
            }
        }
        for (uint32_t p = moves; count; --count, p += 8) {
            const uint32_t r = SPR + static_cast<uint32_t>(static_cast<int8_t>(lbu(p + 6))) * 0x40;
            if (key2 && (!second || !lwu(r + 0x3c))) {
                sw(move, r);
                move = r + 0x3c;
                sw(move, 0);
            }
            if (!posed(r)) {
                const uint32_t dst = r + (second ? 0x30 : 0x20);
                const uint32_t keep = lwu(dst + 0xc);
                unpack_s16(v[8], ld(p));
                itof_lanes(v[8], v[8], XYZ, 1.0f);
                sqc2(dst, v[8]);
                sw(dst + 0xc, keep);
            }
        }
    };
    if (key2) {
        for (uint32_t r = SPR; r < last; r += 0x40) {
            sw(r + 0xc, 0);
            sw(r + 0x3c, 0);
        }
    }
    record(v0, v1, lhu(t7 + 0x2e), false);
    if (key2) {
        record(l1, l2, lhu(t7 + 0x3e), true);
        sw(scale, 0);
        v[10].v[3] = v[0].v[3];
        lerp_lists_ref(fl, t5, last);
        if (un & 1u) {
            const uint32_t i = un - 1;
            lerp_rotations_ref(fl, 1, at + i * 8, k2 + i * 8, (flags & 0x400) != 0, SPR + i * 0x40);
        }
    }
    sw(own, 0);
    // the blend channels: per channel (+8 its weight, +0x10 its keys, 3 quadwords per joint,
    // +0x2c the joint's record) blended into the joints by weight
    for (uint32_t t9 = lwu(t7 + 8); t9 != 0;) {
        const uint32_t qwc = static_cast<uint32_t>(lhu(t9 + 2)) * 3;
        spr_dma_to(0x2000, lwu(t9 + 0x10), qwc);
        const uint32_t end = (qwc << 4) + SPR + 0x2000;
        qset_xy(v[21], sx(lwu(t9 + 8)));
        t9 = lwu(t9 + 0x1c);
        sub(fl, v[20], v[4], v[21], X);
        uint32_t r = SPR + 0x2000;
        do {
            const uint32_t j = lwu(r + 0x2c);
            r += 0x30;
            if (posed(j)) continue;
            v[13] = lqc2(r - 0x30);
            v[14] = lqc2(r - 0x20);
            v[15] = lqc2(r - 0x10);
            v[10] = lqc2(j);
            v[11] = lqc2(j + 0x10);
            v[12] = lqc2(j + 0x20);
            mulbc(fl, v[10], v[10], v[20].v[0], XYZW);
            mulbc(fl, v[13], v[13], v[21].v[0], XYZW);
            mulbc(fl, v[11], v[11], v[20].v[0], XYZ);
            mulbc(fl, v[14], v[14], v[21].v[0], XYZ);
            mulbc(fl, v[12], v[12], v[20].v[0], XYZ);
            mulbc(fl, v[15], v[15], v[21].v[0], XYZ);
            blend_quats(fl, 10, 13);
            add(fl, v[11], v[11], v[14], XYZ);
            add(fl, v[12], v[12], v[15], XYZ);
            blend_quats_norm(fl, 10, 13);
            sqc2(j + 0x10, v[11]);
            sqc2(j + 0x20, v[12]);
            if (lwu(j + 0x1c) == 0) sw(j + 0x1c, lwu(r - 0x14));
            mulbc(fl, v[10], v[16], q(), XYZW);
            sqc2(j, v[10]);
        } while (r != end);
    }
    // the additive layers (+3: 0 composed on the pose, else blended by +0xc)
    v[19] = v[0];
    for (uint32_t t8 = lwu(t7 + 0xc); t8 != 0;) {
        const uint32_t r = t8;
        const uint32_t j = lwu(r + 4);
        t8 = lwu(r + 8);
        if (posed(j)) continue;
        const uint32_t mode = lbu(r + 3);
        v[8] = lqc2(j);
        v[10] = lqc2(j + 0x10);
        v[12] = lqc2(j + 0x20);
        v[9] = lqc2(r + 0x10);
        v[11] = lqc2(r + 0x20);
        v[13] = lqc2(r + 0x30);
        if (mode == 0) {
            mul(fl, v[14], v[9], v[8], W);
            mul(fl, v[15], v[9], v[8], XYZ);
            mulbc(fl, v[16], v[9], v[8].v[3], XYZ);
            mulbc(fl, v[17], v[8], v[9].v[3], XYZ);
            opmula(fl, v[8], v[9]);  // the cross product
            opmsub(fl, v[18], v[9], v[8]);
            addabc(fl, v[15], v[15].v[1], X);
            maddbc(fl, v[15], v[4], v[15].v[2], X);
            add(fl, v[8], v[16], v[17], XYZ);
            add(fl, v[8], v[8], v[18], XYZ);
            subbc(fl, v[8], v[14], v[15].v[0], W);
            mul(fl, v[19], v[10], v[11], XYZ);
            add(fl, v[12], v[12], v[13], XYZ);
        } else {
            qset_xy(v[20], sx(lwu(r + 0xc)));
            subbc(fl, v[20], v[0], v[20].v[0], W);
            mulbc(fl, v[8], v[8], v[20].v[3], XYZW);
            mulbc(fl, v[9], v[9], v[20].v[0], XYZW);
            mulbc(fl, v[10], v[10], v[20].v[3], XYZ);
            mulbc(fl, v[11], v[11], v[20].v[0], XYZ);
            mulbc(fl, v[12], v[12], v[20].v[3], XYZ);
            mulbc(fl, v[13], v[13], v[20].v[0], XYZ);
            blend_quats(fl, 8, 9);
            add(fl, v[19], v[10], v[11], XYZ);
            add(fl, v[12], v[12], v[13], XYZ);
            blend_quats_norm(fl, 8, 9);
            mulbc(fl, v[8], v[16], q(), XYZW);
        }
        sqc2(j, v[8]);
        sqc2(j + 0x10, v[19]);
        sqc2(j + 0x20, v[12]);
    }
    sw((un << 6) + SPR + 0x1bfc, 0xffffffffu);
    spr_dma_to(0x1c00, lwu(t7 + 0x1c), un << 2);
    // the record scales (lerped by t with a second key) on the joints' rows
    for (uint32_t r = lwu(t5 - 4); r != 0;) {
        const uint32_t m = ((r - t5) << 1) + SPR;
        if (m < last) {
            r = lwu(r + 0xc);
            continue;
        }
        v[1] = lqc2(r);
        if (key2 != 0) {
            v[8] = lqc2(r + 0x10);
            mulabc(fl, v[1], v[6].v[0], XYZ);
            maddbc(fl, v[1], v[8], v[7].v[0], XYZ);
        }
        v[2] = lqc2(m);
        v[3] = lqc2(m + 0x10);
        v[4] = lqc2(m + 0x20);
        mulbc(fl, v[2], v[2], v[1].v[0], XYZ);
        r = lwu(r + 0xc);
        mulbc(fl, v[3], v[3], v[1].v[1], XYZ);
        mulbc(fl, v[4], v[4], v[1].v[2], XYZ);
        sqc2(m, v[2]);
        sqc2(m + 0x10, v[3]);
        sqc2(m + 0x20, v[4]);
    }
    std::memcpy(out, result, static_cast<size_t>(matrices) * sizeof(*result));
}

}  // namespace

}  // namespace rac1
