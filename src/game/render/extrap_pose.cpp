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
    bool encoded = false, overrides_only = false;
    uint32_t moby = 0;
    bool other_hero = false;
    uint8_t first = 0, second = 0, clip = 0;
    uint32_t start = 0, extra = 0;
    uint16_t flags = 0;
};
std::vector<uint8_t> bytes, history;
std::vector<Saved> jobs, previous;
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

// Channels and layers are already evaluated overrides, independent of
// the base key clock. Advance only matching targets in consecutive jobs.
// Rebuild parent to child in pose_joints so a turn never pulls a limb
// away from its parent. The fourth scale/move words contain IDs or flags.
struct Edit {
    uint32_t at;
    float original;
};
std::vector<Edit> edits;
template <class T> T prior(uint32_t p) {
    T v;
    std::memcpy(&v, history.data() + p, sizeof v);
    return v;
}
void change(uint32_t at, float value) {
    const auto old = get<float>(at);
    if (value == old || !std::isfinite(value)) return;
    edits.push_back({at, old});
    put(at, value);
}
void overrides(uint32_t job, uint32_t old, float fraction) {
    auto weight = [&](uint32_t a, uint32_t b) {
        const float w = get<float>(a), v = prior<float>(b);
        if (std::abs(w - v) < .5f) change(a, std::clamp(w + fraction * (w - v), 0.f, 1.f));
    };
    auto joint = [&](uint32_t a, uint32_t b) {
        if (!std::memcmp(&bytes[a], &history[b], 48)) return;
        auto q = [](const uint8_t* p) {
            glm::vec4 v;
            std::memcpy(&v, p, sizeof v);
            return v;
        };
        auto u = q(&bytes[a]), v = q(&history[b]);
        if (u != v && std::abs(glm::dot(u, u) - 1) < .01f && std::abs(glm::dot(v, v) - 1) < .01f) {
            if (glm::dot(u, v) < 0) v = -v;
            if (glm::dot(u, v) > .92f) {
                const auto next = glm::normalize(u + fraction * (u - v));
                for (int k = 0; k < 4; ++k) change(a + k * 4, next[k]);
            }
        }
        for (auto off : {16, 20, 24, 32, 36, 40}) {
            const float x = get<float>(a + off), y = prior<float>(b + off);
            const float value = x + fraction * (x - y);
            if (off < 32 ? std::abs(x - y) < .2f && value > 0 : std::abs(x - y) < 128)
                change(a + off, value);
        }
    };
    uint32_t a = get<uint32_t>(job + 8), b = prior<uint32_t>(old + 8);
    while (a && b) {
        const auto n = get<uint16_t>(a + 2);
        if (n != prior<uint16_t>(b + 2)) break;
        weight(a + 8, b + 8);
        auto p = get<uint32_t>(a + 16), q = prior<uint32_t>(b + 16);
        for (unsigned j = 0; j < n; ++j, p += 48, q += 48)
            if (get<uint32_t>(p + 44) == prior<uint32_t>(q + 44)) joint(p, q);
        a = get<uint32_t>(a + 28);
        b = prior<uint32_t>(b + 28);
    }
    a = get<uint32_t>(job + 12);
    b = prior<uint32_t>(old + 12);
    while (a && b) {
        if (get<uint32_t>(a + 4) == prior<uint32_t>(b + 4) && get<uint8_t>(a + 3) == prior<uint8_t>(b + 3)) {
            if (get<uint8_t>(a + 3)) weight(a + 12, b + 12);
            joint(a + 16, b + 16);
        }
        a = get<uint32_t>(a + 8);
        b = prior<uint32_t>(b + 8);
    }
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

bool capture(Saved& s, const MrpFrame& f, const MrpMoby& m, const char*& reason) {
    reason = m.animated ? "invalid-job" : "rigid";
    const auto a = m.moby;
    s.moby = a;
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
    s.other_hero = !s.hero && m.class_id == 0;
    s.first = first;
    s.second = second;
    s.clip = clip;
    s.blend = lbu(a + 0x52) != clip;
    s.pos = get<float>(job + 4);
    s.speed = s.hero ? float(hero_view().anim_speed) : lwc1(a + 0x58);
    s.rate = s.hero ? float(hero_view().anim_rate) : lwc1(a + 0x5c);
    if (const auto* actor = recorded_actor(a)) s.recorded = actor->advance;
    s.overrides_only = !(s.rate > 0 && s.rate <= 1) || !std::isfinite(s.speed) || !s.speed;
    if (!s.encoded && s.recorded < 0 && s.overrides_only && !get<uint32_t>(job + 8) && !get<uint32_t>(job + 12)) {
        reason = !s.speed ? "zero-speed" : "invalid-rate";
        return false;
    }
    reason = "key-mismatch";
    if (s.pos != lwc1(a + 0x54) || !(s.pos >= 0 && s.pos <= 1) ||
        get<uint32_t>(job + 32) != lwu(a + 0x68) + 16 || get<uint32_t>(job + 48) != lwu(a + 0x6c) + 16)
        return false;
    if (s.hero && s.blend && hero_view().scripted_rate_row.as<int32_t>() >= 0) {
        const uint32_t row = hero_view().scripted_rate_row, k = hero_view().scripted_rate_step;
        if (row >= 256 || k >= 25) return false;
        s.table = true;
        s.scripted = lwc1(OV(0x0017bdf0) + row * 100 + k * 4);
        if (!std::isfinite(s.scripted)) return false;
    }
    reason = "invalid-copy";
    Builder b{job};
    if (!b.link(job + 24, count * 16) || !b.link(job + 28, count * 64) || !b.key(job + 32, count) || !b.key(job + 48, count) || !b.lists(job)) return false;
    if (s.encoded || s.recorded >= 0 || s.overrides_only) return true;
    reason = "no-neighbour";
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
        peak = std::max(peak, bytes.size() + history.size() + (jobs.size() + previous.size()) * sizeof(Saved));
        if (++frames % 200 == 0) std::printf("[extrap-copy] peak=%zu bytes mean=%.3f us\n", peak, copy_us / frames);
    }
    bytes.swap(history);
    jobs.swap(previous);
    bytes.resize(16);
    jobs.clear();
}
uint32_t take(const MrpFrame& f, const MrpMoby& m, bool encoded, const char*& reason) {
    Saved s;
    s.encoded = encoded;
    s.start = static_cast<uint32_t>(bytes.size());
    using Timer = std::chrono::steady_clock;
    const auto start = g_extrap_check ? Timer::now() : Timer::time_point{};
    const bool ok = capture(s, f, m, reason);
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
const char* carry(uint32_t index, uint32_t last, bool stopped, float fraction, MrpMat4* out) {
    if (!index || fraction <= 0 || !ps2fpu::thread_chops()) return "held";
    const auto& s = jobs[index - 1];
    const auto job = s.start;
    const auto* prev = last && last <= previous.size() ? &previous[last - 1] : nullptr;
    if (prev && (s.moby != prev->moby || get<uint16_t>(job + 16) != prior<uint16_t>(prev->start + 16))) prev = nullptr;
    stopped |= s.overrides_only;
    float pos = s.pos;
    bool crossing = false;
    const auto end = bytes.size();
    if (s.encoded) {
        if (!prev || !prev->encoded) return "encoded-new";
        // moby_pose_encode writes a single key. Use its previous local
        // rotations as key two with a negative weight, on the short arc.
        // Never extrapolate a large turn on equipping a different item.
        const auto src = prior<uint32_t>(prev->start + 32);
        const auto size = prior<uint16_t>(prev->start + 36) * 16u;
        if (end + size > limit) return "encoded-limit";
        for (unsigned j = 0; j < get<uint16_t>(job + 16); ++j) {
            double dot = 0;
            for (int k = 0; k < 8; k += 2)
                dot += double(get<int16_t>(get<uint32_t>(job + 32) + j * 8 + k)) * prior<int16_t>(src + j * 8 + k);
            if (std::abs(dot) < .92 * 32768 * 32768) return "encoded-turn";
        }
        bytes.insert(bytes.end(), history.begin() + src, history.begin() + src + size);
        pos = -fraction;
    } else if (s.recorded >= 0) {
        if (s.recorded == 0) return "record-hold";
        pos += fraction * s.recorded;
    } else if (!stopped && s.other_hero) {
        // A second player has a separate hero block. His moby speed
        // does not drive the keys. Use the observed phase of this clip
        // without swapping player contexts or reading network state.
        if (!prev || prev->clip != s.clip) return "clip-change";
        const bool same = s.first == prev->first && s.second == prev->second;
        if (!same && s.first != prev->second) return "redirect";
        const float delta = s.pos - prev->pos + (same ? 0.f : 1.f);
        if (std::abs(delta) > 1) return "redirect";
        pos += delta * fraction;
        if (pos < 0) return "reverse";
        if (pos >= 1) {
            if (!s.extra || s.reverse) return "no-neighbour";
            crossing = true;
            pos -= 1;
        }
    } else if (!stopped && !s.advance(fraction, pos, crossing)) return "clock-hold";
    edits.clear();
    if (prev && s.recorded < 0 && !s.encoded) overrides(job, prev->start, fraction);
    if (stopped && !s.encoded && s.recorded < 0 && edits.empty()) return "stationary-clock";
    // Each sample starts from the same private header and override lists.
    std::array<uint8_t, 64> original;
    auto* p = bytes.data() + job;
    std::memcpy(original.data(), p, 64);
    put(job + 4, pos);
    if (s.encoded) {
        put<uint16_t>(job + 18, 0);
        put<uint32_t>(job + 48, static_cast<uint32_t>(end));
        std::memcpy(p + 52, history.data() + prev->start + 36, 12);
    } else if (crossing) {
        put(job + 18, s.flags);
        std::memcpy(p + (s.reverse ? 48 : 32), original.data() + (s.reverse ? 32 : 48), 16);
        std::memcpy(p + (s.reverse ? 32 : 48), bytes.data() + s.extra, 16);
    }
    math::Mat4 result[anim::kMaxJoints];
    snapshot_anim::base = bytes.data();
    const int n = snapshot_anim::pose_joints(job, result);
    snapshot_anim::base = nullptr;
    std::memcpy(p, original.data(), 64);
    bytes.resize(end);
    for (const auto& edit : edits) put(edit.at, edit.original);
    static_assert(sizeof(MrpMat4) == sizeof(math::Mat4));
    for (int j = 0; j < n; ++j)
        out[j] = std::bit_cast<MrpMat4>(result[j]);
    if (s.encoded) return "encoded";
    if (!edits.empty()) return "overrides";
    if (s.recorded >= 0) return "record";
    return crossing ? "boundary" : s.table ? "script" : s.blend ? "blend" : "key";
}
} // namespace rac1::extrap_pose
