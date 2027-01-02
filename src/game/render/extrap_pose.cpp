// The same pose as moby_joints.cpp, with addresses relative to a private
// copy. Only take() and its helpers may read EE memory, before the next step.
#include <game/render/extrap_pose.h>
#include <rac/motion/poses.h>
#include <game/render/mrp_scene.h>
#include <game/render/frame_extrap.inc>
#include <runtime/kernel/ee_memory.h>
#include <game/hero/hero.h>
#include <game/ovl/ovl_common.h>
#include <game/ovl/ovl_reloc.h>
#include <rac/anim/pose.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdio>
#include <chrono>
#include <cstring>
#include <vector>

namespace rac1::extrap_pose {
namespace {
using rac::motion::Poses;
Poses poses;
bool readable(uint32_t a, uint32_t n) {
    return a && a < ee_ram_size() && n <= ee_ram_size() - a;
}
const void* read(uint32_t a, uint32_t n) {
    return readable(a, n) ? ee_ram_ptr_read(a) : nullptr;
}

uint32_t capture(rac::motion::PoseInput& s, const MrpFrame& f, const MrpMoby& m, const char*& reason) {
    reason = m.animated ? "invalid-job" : "rigid";
    const auto a = m.moby;
    s.id = a;
    if (!m.animated || m.record_first > f.records.size() || f.records.size() - m.record_first < 64 || m.record_qwords < 4 || !readable(a, 256) ||
        m.joint_count > anim::kMaxJoints)
        return 0;
    const auto* job = f.records.data() + m.record_first;
    auto word = [&](unsigned offset) {
        uint32_t v;
        std::memcpy(&v, job + offset, sizeof v);
        return v;
    };
    const uint32_t count = word(16) & 0xffff;
    if (!count || count != m.joint_count) return 0;
    const uint32_t first = lbu(a + 0x50), second = lbu(a + 0x51), clip = lbu(a + 0x53);
    s.hero = a == hero_view().moby;
    s.observed = !s.hero && m.class_id == 0;
    s.first = first;
    s.second = second;
    s.clip = clip;
    s.blend = lbu(a + 0x52) != clip;
    s.pos = std::bit_cast<float>(word(4));
    s.speed = s.hero ? float(hero_view().anim_speed) : lwc1(a + 0x58);
    s.rate = s.hero ? float(hero_view().anim_rate) : lwc1(a + 0x5c);
    if (const auto* actor = recorded_actor(a)) s.recorded = actor->advance;
    s.overrides_only = !(s.rate > 0 && s.rate <= 1) || !std::isfinite(s.speed) || !s.speed;
    if (!s.encoded && s.recorded < 0 && s.overrides_only && !word(8) && !word(12)) {
        reason = !s.speed ? "zero-speed" : "invalid-rate";
        return 0;
    }
    reason = "key-mismatch";
    if (s.pos != lwc1(a + 0x54) || !(s.pos >= 0 && s.pos <= 1) ||
        word(32) != lwu(a + 0x68) + 16 || word(48) != lwu(a + 0x6c) + 16)
        return 0;
    if (s.hero && s.blend && hero_view().scripted_rate_row.as<int32_t>() >= 0) {
        const uint32_t row = hero_view().scripted_rate_row, k = hero_view().scripted_rate_step;
        if (row >= 256 || k >= 25) return 0;
        s.table = true;
        s.scripted = lwc1(OV(0x0017bdf0) + row * 100 + k * 4);
        if (!std::isfinite(s.scripted)) return 0;
    }
    reason = "invalid-copy";
    if (s.encoded || s.recorded >= 0 || s.overrides_only) return poses.take(s, job, count, nullptr, read);
    reason = "no-neighbour";
    // At most one boundary. Longer or ambiguous advances hold.
    const auto cls = m.class_ptr;
    if (clip == 255 || !readable(cls, 0x4c + clip * 4)) return 0;
    const uint32_t anim = lwu(cls + 0x48 + clip * 4);
    if (!readable(anim, 0x1c)) return 0;
    const uint32_t frames = lbu(anim + 0x10);
    if (second >= frames || !readable(anim, 0x1c + frames * 4)) return 0;
    s.reverse = !s.blend && s.speed < 0;
    uint32_t next = second + 1;
    if (s.reverse)
        next = first ? first - 1 : frames - 1;
    else if (s.hero && hero_view().word_ab8 != 0) {
        next = hero_view().anim_set.as<uint32_t>() & 255;
        s.reset = true;
    } else if (s.hero && hero_view().word_ab0 != -1 && hero_view().anim_set < static_cast<int>(next)) {
        next = hero_view().word_ab0.as<uint32_t>() & 255;
        s.reset = true;
    } else if (next >= frames)
        next = 0;
    if (next >= frames) return 0;
    const uint32_t key = lwu(anim + 0x1c + next * 4);
    const uint32_t rate_key = s.reverse ? key : lwu(a + 0x6c);
    if (!readable(key, 16) || !readable(rate_key, 4)) return 0;
    s.next_rate = (!s.hero && lwu(anim + 0x18)) ? lwc1(anim + 0x18) : lwc1(rate_key);
    s.flags = (s.reverse ? next + 1 == first : second + 1 == next) ? 0x400 : 0;
    Poses::Key neighbour;
    std::memcpy(neighbour.data(), ee_ram_ptr_read(key), 16);
    const uint32_t data = key + 16, words = lhu(key + 6) & 0xffffu;
    std::memcpy(neighbour.data(), &data, 4);
    std::memcpy(neighbour.data() + 4, &words, 4);
    return poses.take(s, job, count, &neighbour, read);
}
} // namespace

static double copy_us = 0;
static size_t peak = 0, frames = 0;
void reset() {
    if (g_extrap_check) {
        peak = std::max(peak, poses.size_bytes());
        if (++frames % 200 == 0) std::printf("[extrap-copy] peak=%zu bytes mean=%.3f us\n", peak, copy_us / frames);
    }
    poses.reset();
}
uint32_t take(const MrpFrame& f, const MrpMoby& m, bool encoded, const char*& reason) {
    rac::motion::PoseInput s;
    s.encoded = encoded;
    using Timer = std::chrono::steady_clock;
    const auto start = g_extrap_check ? Timer::now() : Timer::time_point{};
    const auto index = capture(s, f, m, reason);
    if (g_extrap_check) copy_us += std::chrono::duration<double, std::micro>(Timer::now() - start).count();
    if (!index) return 0;
    if (g_extrap_check) {
        math::Mat4 result[anim::kMaxJoints];
        int n = poses.evaluate(index, result);
        if (uint32_t(n) != m.joint_count || std::memcmp(result, f.joints.data() + m.joint_first, n * sizeof(MrpMat4))) {
            static unsigned misses = 0;
            if (++misses <= 10) std::printf("[extrap-check] copy mismatch class=%d moby=%08x\n", m.class_id, m.moby);
        }
    }
    return index;
}
const char* carry(uint32_t index, uint32_t last, bool stopped, float fraction, MrpMat4* out) {
    math::Mat4 result[anim::kMaxJoints];
    int count = 0;
    const auto* reason = poses.carry(index, last, stopped, fraction, result, count);
    for (int j = 0; j < count; ++j) out[j] = std::bit_cast<MrpMat4>(result[j]);
    return reason;
}
} // namespace rac1::extrap_pose
