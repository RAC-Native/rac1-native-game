// The same pose as moby_joints.cpp, with addresses relative to a private
// copy. Only take() and its helpers may read EE memory, before the next step.
#include <game/render/extrap_pose.h>
#include <game/render/extrap_clock.h>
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

// Instantiate the pinned engine implementation with local address readers.
// Keep the overloads and all its helpers in a separate namespace. No changes
// to the game's readers or to their shared state, even temporarily.
namespace rac1::snapshot_anim {
namespace job = anim::job;
using anim::kMaxJoints;
int32_t pose_joints(uint32_t, math::Mat4*, uint32_t);
static thread_local const uint8_t* base;
static const void* ee_ram_ptr_read(uint32_t a) {
    return base + a;
}
template <class T> static T ee_read(uint32_t a) {
    T value;
    std::memcpy(&value, base + a, sizeof value);
    return value;
}
} // namespace rac1::snapshot_anim
#define anim snapshot_anim
#include <rac/anim/pose.cpp>
#undef anim

namespace rac1::extrap_pose {
namespace {
constexpr uint32_t limit = 16u << 20, per_pose = 64u << 10;
struct Saved : Clock {
    float recorded = -1;
    uint32_t start = 0, extra = 0;
    uint16_t flags = 0;
};
std::vector<uint8_t> bytes;
std::vector<Saved> jobs;
bool readable(uint32_t a, uint32_t n) {
    return a && a < ee_ram_size() && n <= ee_ram_size() - a;
}
template <class T> T get(uint32_t p) {
    T v;
    std::memcpy(&v, bytes.data() + p, sizeof v);
    return v;
}
template <class T> void put(uint32_t p, T v) {
    std::memcpy(bytes.data() + p, &v, sizeof v);
}

// All links are rebased, including links inside the variable-size lists.
// Preserve 16-byte alignment for the engine's quadword reads.
struct Builder {
    uint32_t start;
    uint32_t copy(uint32_t a, uint32_t n) {
        const auto at = static_cast<uint32_t>(bytes.size());
        if (!n || n > per_pose || at - start > per_pose - n || at > limit - n || !readable(a, n)) return 0;
        const auto* src = ee_ram_ptr_read(a);
        if (!src) return 0;
        bytes.resize(at + n);
        std::memcpy(bytes.data() + at, src, n);
        return at;
    }
    bool link(uint32_t field, uint32_t size) {
        const auto addr = get<uint32_t>(field);
        if (addr & 15) return false;
        const auto local = copy(addr, size);
        if (!local) return false;
        put(field, local);
        return true;
    }
    bool key(uint32_t d, uint32_t count) {
        const uint32_t n = get<uint16_t>(d + 4) * 16u;
        const uint32_t scales = get<uint16_t>(d + 8), moves = get<uint16_t>(d + 12), nm = get<uint16_t>(d + 14);
        if (n > 0x2000 || n < count * 8 || scales > moves || ((moves - scales) & 7) || moves + nm * 8 > n) return false;
        return link(d, n);
    }
    bool lists(uint32_t job) {
        uint32_t p = job + 8;
        for (int i = 0; get<uint32_t>(p); ++i) {
            if (i >= 64 || !link(p, 32)) return false;
            const auto c = get<uint32_t>(p);
            if (!link(c + 16, get<uint16_t>(c + 2) * 48u)) return false;
            p = c + 28;
        }
        p = job + 12;
        for (int i = 0; get<uint32_t>(p); ++i) {
            if (i >= 256 || !link(p, 64)) return false;
            p = get<uint32_t>(p) + 8;
        }
        return true;
    }
};

bool capture(Saved& s, const MrpFrame& f, const MrpMoby& m) {
    const auto a = m.moby;
    if (!m.animated || m.record_first > f.records.size() || f.records.size() - m.record_first < 64 || m.record_qwords < 4 || !readable(a, 256) ||
        m.joint_count > anim::kMaxJoints || s.start > limit - 80)
        return false;
    const auto job = s.start;
    bytes.resize(job + 64);
    std::memcpy(bytes.data() + job, f.records.data() + m.record_first, 64);
    const uint32_t count = get<uint16_t>(job + 16);
    if (!count || count != m.joint_count) return false;
    const uint32_t first = lbu(a + 0x50), second = lbu(a + 0x51), clip = lbu(a + 0x53);
    s.hero = a == hero_view().moby;
    s.blend = lbu(a + 0x52) != clip;
    s.pos = get<float>(job + 4);
    s.speed = s.hero ? float(hero_view().anim_speed) : lwc1(a + 0x58);
    s.rate = s.hero ? float(hero_view().anim_rate) : lwc1(a + 0x5c);
    if (const auto* actor = recorded_actor(a)) s.recorded = actor->advance;
    if (s.pos != lwc1(a + 0x54) || !(s.pos >= 0 && s.pos <= 1) ||
        (s.recorded < 0 && (!(s.rate > 0 && s.rate <= 1) || !std::isfinite(s.speed) || !s.speed)) ||
        get<uint32_t>(job + 32) != lwu(a + 0x68) + 16 || get<uint32_t>(job + 48) != lwu(a + 0x6c) + 16)
        return false;
    if (s.hero && s.blend && hero_view().scripted_rate_row.as<int32_t>() >= 0) {
        const uint32_t row = hero_view().scripted_rate_row, k = hero_view().scripted_rate_step;
        if (row >= 256 || k >= 25) return false;
        s.table = true;
        s.scripted = lwc1(OV(0x0017bdf0) + row * 100 + k * 4);
        if (!std::isfinite(s.scripted)) return false;
    }
    Builder b{job};
    if (!b.link(job + 24, count * 16) || !b.link(job + 28, count * 64) || !b.key(job + 32, count) || !b.key(job + 48, count) || !b.lists(job)) return false;
    if (s.recorded >= 0) return true;
    // At most one boundary. Longer or ambiguous advances hold.
    const auto cls = m.class_ptr;
    if (clip == 255 || !readable(cls, 0x4c + clip * 4)) return false;
    const uint32_t anim = lwu(cls + 0x48 + clip * 4);
    if (!readable(anim, 0x1c)) return false;
    const uint32_t frames = lbu(anim + 0x10);
    if (second >= frames || !readable(anim, 0x1c + frames * 4)) return false;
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
    if (next >= frames) return false;
    const uint32_t key = lwu(anim + 0x1c + next * 4);
    const uint32_t rate_key = s.reverse ? key : lwu(a + 0x6c);
    if (!readable(key, 16) || !readable(rate_key, 4)) return false;
    s.next_rate = (!s.hero && lwu(anim + 0x18)) ? lwc1(anim + 0x18) : lwc1(rate_key);
    s.flags = (s.reverse ? next + 1 == first : second + 1 == next) ? 0x400 : 0;
    s.extra = b.copy(key, 16);
    if (!s.extra) return false;
    put(s.extra, key + 16);
    put(s.extra + 4, lhu(key + 6) & 0xffffu);
    return b.key(s.extra, count);
}
} // namespace

static double copy_us = 0;
static size_t peak = 0, frames = 0;
void reset() {
    if (g_extrap_check) {
        peak = std::max(peak, bytes.size() + jobs.size() * sizeof(Saved));
        if (++frames % 200 == 0) std::printf("[extrap-copy] peak=%zu bytes mean=%.3f us\n", peak, copy_us / frames);
    }
    bytes.resize(16);
    jobs.clear();
}
uint32_t take(const MrpFrame& f, const MrpMoby& m) {
    Saved s;
    s.start = static_cast<uint32_t>(bytes.size());
    using Timer = std::chrono::steady_clock;
    const auto start = g_extrap_check ? Timer::now() : Timer::time_point{};
    const bool ok = capture(s, f, m);
    if (g_extrap_check) copy_us += std::chrono::duration<double, std::micro>(Timer::now() - start).count();
    if (!ok) {
        bytes.resize(s.start);
        return 0;
    }
    if (g_extrap_check) {
        math::Mat4 result[anim::kMaxJoints];
        snapshot_anim::base = bytes.data();
        int n = snapshot_anim::pose_joints(s.start, result);
        snapshot_anim::base = nullptr;
        if (uint32_t(n) != m.joint_count || std::memcmp(result, f.joints.data() + m.joint_first, n * sizeof(MrpMat4))) {
            static unsigned misses = 0;
            if (++misses <= 10) std::printf("[extrap-check] copy mismatch class=%d moby=%08x\n", m.class_id, m.moby);
        }
    }
    jobs.push_back(s);
    return static_cast<uint32_t>(jobs.size());
}
const char* carry(uint32_t index, float fraction, MrpMat4* out) {
    if (!index || fraction <= 0 || !ps2fpu::thread_chops()) return "held";
    const auto& s = jobs[index - 1];
    float pos;
    bool crossing = false;
    if (s.recorded >= 0) {
        if (s.recorded == 0) return "record-hold";
        pos = s.pos + fraction * s.recorded;
    } else if (!s.advance(fraction, pos, crossing)) return "clock-hold";
    const auto job = s.start;
    // Only the private job header changes. Restore it for every k and for
    // the whole-step test so the order of samples cannot affect the pose.
    std::array<uint8_t, 64> original;
    auto* p = bytes.data() + job;
    std::memcpy(original.data(), p, 64);
    put(job + 4, pos);
    if (crossing) {
        put(job + 18, s.flags);
        std::memcpy(p + (s.reverse ? 48 : 32), original.data() + (s.reverse ? 32 : 48), 16);
        std::memcpy(p + (s.reverse ? 32 : 48), bytes.data() + s.extra, 16);
    }
    math::Mat4 result[anim::kMaxJoints];
    snapshot_anim::base = bytes.data();
    const int n = snapshot_anim::pose_joints(job, result);
    snapshot_anim::base = nullptr;
    std::memcpy(p, original.data(), 64);
    static_assert(sizeof(MrpMat4) == sizeof(math::Mat4));
    for (int j = 0; j < n; ++j)
        out[j] = std::bit_cast<MrpMat4>(result[j]);
    if (s.recorded >= 0) return "record";
    return crossing ? "boundary" : s.table ? "script" : s.blend ? "blend" : "key";
}
} // namespace rac1::extrap_pose
