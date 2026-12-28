// Common operations for the world and moby drawing pipelines. The two halves of
// each cycle share the old operands. Read any inputs a parallel write would
// destroy before issuing the write. Only integer ALU writes have a branch hazard.
#pragma once

#include <runtime/vu/vu_native_fast.h>
#include <game/ovl/vu1_parameters.h>

#include <array>
#include <cstdint>
#include <cstring>
#include <utility>

namespace rac1::draw {

using vun::I4;

struct Pipeline {
    VUState& s;
    VuPipe& p;
    std::array<int16_t, 16>& i = s.vi;
    std::array<VUVector, 32>& v = s.vf;
    static constexpr int acc = 32;
    static constexpr int all = 15, xyz = 7, xy = 3, w = 8;
    uint64_t time = p.issued;
    vun::FlagRegs flags{s.macflag, s.statusflag, s.clipflag, s.mac_visible, s.status_visible, s.clip_visible};
    int hazard = p.vi_hz_reg;
    int16_t hazard_value = p.vi_hz_old;
    int changed = -1;
    int16_t old = 0;
    bool taken = false;
    unsigned target = 0;

    VUN_INLINE void jump(unsigned to) {
        taken = true;
        target = to;
    }
    VUN_INLINE void stop() { vun::ebit(p); }
    // A block starts with an empty kick queue. Keep it local so cycles
    // without packet output compile to no work here.
    int kick_delay = 0;
    bool batching = false;
    static constexpr bool status_history(int) { return false; }
    static constexpr bool clip_history(int) { return false; }
    static constexpr bool hazards = true;
    static constexpr unsigned interlock = ~0u;
    VUN_INLINE void kick(int address) {
        if (!batching) return vun::xgkick(s, p, static_cast<uint16_t>(address));
        if (kick_delay) vun::kick_now(s, p.kick_addr);
        p.kick_addr = static_cast<uint16_t>(address);
        kick_delay = 2;
    }
    VUN_INLINE int test(int r) const { return hazard == r ? hazard_value : i[r]; }
    VUN_INLINE void set(int r, int value) {
        changed = r;
        old = i[r];
        i[r] = static_cast<int16_t>(value);
    }
    VUN_INLINE void index(int r, int src, int lane = 3) { set(r, static_cast<int16_t>(v[src].u[lane])); }
    VUN_INLINE void read(int r, int address, int lane = 0) { i[r] = static_cast<int16_t>(vun::qw(s, address)[lane]); }
    VUN_INLINE void word(int address, int lane, int value) { vun::qw(s, address)[lane] = static_cast<uint16_t>(value); }
    VUN_INLINE void load(int r, int address, int mask = all) {
        const auto* src = vun::qw(s, address);
        if (mask == all) std::memcpy(v[r].u, src, 16);
        else
            for (int l = 0; l < 4; ++l)
                if (mask & (1 << l)) v[r].u[l] = src[l];
    }
    VUN_INLINE void store(int address, int r, int mask = all) {
        auto* dst = vun::qw(s, address);
        if (mask == all) std::memcpy(dst, v[r].u, 16);
        else
            for (int l = 0; l < 4; ++l)
                if (mask & (1 << l)) dst[l] = v[r].u[l];
    }
    VUN_INLINE void next(int r, int base, int mask = all) { load(r, i[base]++, mask); }
    VUN_INLINE void append(int base, int r, int mask = all) { store(i[base]++, r, mask); }
    VUN_INLINE void rotate(int dst, int src) {
        const VUVector before = v[src];
        for (int l = 0; l < 4; ++l) v[dst].u[l] = before.u[(l + 1) & 3];
    }
    VUN_INLINE void unpack(int dst, int src, float scale = 1, int mask = all) {
        for (int l = 0; l < 4; ++l)
            if (mask & (1 << l)) v[dst].f[l] = static_cast<float>(v[src].s[l]) * scale;
    }
    VUN_INLINE void pack(int dst, int src, float scale = 16, int mask = all) {
        for (int l = 0; l < 4; ++l)
            if (mask & (1 << l)) v[dst].u[l] = vun::ftoi(v[src].u[l], scale);
    }

    VUN_INLINE I4 vec(int r) const { return vun::cop4(vun::ld4(r == acc ? s.acc : v[r])); }
    VUN_INLINE I4 lane(int r, int l) const { return vun::vq(v[r].f[l]); }
    VUN_INLINE I4 one() const { return lane(0, 3); }
    // Between observations only the last MAC result survives. The sticky
    // bits, in contrast, see every active lane. Combine those lanes before
    // reducing to one status bit per condition. A divide observes the flags
    // and can replace the invalid and divide-by-zero bits.
    uint64_t fmac_time = ~uint64_t{0};
    bool collect = false, pending = false;
    uint32_t last = 0, sticky = 0;
    VUN_INLINE I4 finish_lanes(I4 result, int mask) {
        if (!collect) return vun::fin_m(flags, result, mask);
        vun::FinAcc lanes;
        const auto value = vun::fin_acc0<all>(lanes, result);
        last = vun::fin_nibbles(lanes.z, lanes.s, lanes.u, lanes.o) & (mask * 0x1111u);
        sticky |= last;
        pending = true;
        return value;
    }
    VUN_INLINE void flush_flags() {
        if (!pending) return;
        // The VU numbers lanes in each nibble from W to X.
        flags.macflag = ((last & 0x1111u) << 3) | ((last & 0x2222u) << 1) | ((last & 0x4444u) >> 1) | ((last & 0x8888u) >> 3);
        flags.statusflag = (flags.statusflag & 0xfc0) | vun::fin_status4(last) | (vun::fin_status4(sticky) << 6);
        pending = false;
        sticky = 0;
    }
    VUN_INLINE void write(int dst, I4 result, int mask = all) {
        fmac_time = time;
        const I4 value = finish_lanes(result, mask);
        if (!dst) return;
        auto& out = dst == acc ? s.acc : v[dst];
        if (mask == all) return vun::st4(out, value);
        VUVector lanes;
        vun::st4(lanes, value);
        for (int l = 0; l < 4; ++l)
            if (mask & (1 << l)) out.u[l] = lanes.u[l];
    }
    VUN_INLINE void add(int dst, int a, I4 b, int mask = all) { write(dst, vun::vadd(vec(a), b), mask); }
    VUN_INLINE void sub(int dst, int a, I4 b, int mask = all) { write(dst, vun::vsub(vec(a), b), mask); }
    VUN_INLINE void mul(int dst, int a, I4 b, int mask = all) { write(dst, vun::vmul(vec(a), b), mask); }
    VUN_INLINE void madd(int dst, int a, I4 b, int mask = all) { write(dst, vun::vadd(vec(acc), vun::vmul(vec(a), b)), mask); }
    VUN_INLINE float quotient() {
        if (p.q_pending && time >= p.q_ready) {
            s.q = p.q_next;
            p.q_pending = false;
        }
        return s.q;
    }
    VUN_INLINE void divide(int numerator, int x, int denominator, int y) {
        // A second divide waits for its predecessor. The new quotient becomes
        // visible only after the engine's divide latency.
        if (p.q_pending) s.q = p.q_next;
        const float previous = s.q;
        flush_flags();
        vun::vdiv(flags, v[numerator].u[x], v[denominator].u[y]);
        // Parallel upper arithmetic replaces the low status bits after DIV,
        // even in stages which compute the upper result first. Keep sticky bits.
        if (fmac_time == time) flags.statusflag &= ~0x30u;
        s.q = flags.q;
        vun::efu_issued(s, p, previous, 0x38);
        p.q_ready = time + 7;
    }
    VUN_INLINE void wait_q() {
        if (p.q_pending) s.q = p.q_next;
        vun::efu_issued(s, p, s.q, 0x3b);
    }
    VUN_INLINE void reciprocal(int r) { divide(0, 3, r, 3); }
    VUN_INLINE void project(int dst, int src, int mask = xyz) { mul(dst, src, vun::vq(quotient()), mask); }
    VUN_INLINE void clip(int src) {
        auto& a = v[src];
        vun::clip(flags, a.u[0], a.u[1], a.u[2], a.u[3]);
    }

    VUN_INLINE void commit() {
        s.macflag = flags.macflag;
        s.statusflag = flags.statusflag;
        s.clipflag = flags.clipflag;
    }
    VUN_INLINE bool finish() {
        commit();
        p.vi_hz_reg = changed;
        if (changed >= 0) p.vi_hz_old = old;
        return vun::end(s, p, taken, target);
    }
};

template <class Program, size_t Pc> void issue(Program& op) {
    op.template stage<Pc>();
}

template <class Program, size_t... Pc> constexpr auto stages(std::index_sequence<Pc...>) {
    return std::array<void (*)(Program&), sizeof...(Pc)>{&issue<Program, Pc>...};
}

template <class Program> bool step(VUState& s, VuPipe& p) {
    if (p.pc >= Program::end) return false;
    if (p.pc == Program::interlock) vun::bubble(s, p, 2);
    vun::begin(s, p, false);
    Program op{{s, p}};
    static constexpr auto table = stages<Program>(std::make_index_sequence<Program::end>{});
    table[p.pc](op);
    if constexpr (!Program::hazards) {
        op.changed = p.vi_hz_reg;
        op.old = p.vi_hz_old;
    }
    return op.finish();
}

// A straight run ends after the delay slot of its first branch or stop.
// Specializing the stage offset here lets a release build fold the bank,
// lane and address arithmetic. Only the single-step path can enter with
// a branch, stop or kick already in flight.
template <class Program, unsigned First, size_t... Offset> void span(VUState& s, VuPipe& p, std::index_sequence<Offset...>) {
    Program op{{s, p}};
    op.batching = true;
    // Only the passes with delayed flag reads need their four-cycle
    // history across straight runs. Otherwise finish once at the exit.
    constexpr bool clip_history = Program::clip_history(First);
    constexpr bool status_history = Program::status_history(First);
    op.collect = !status_history;
    const auto start = p.issued;
    uint32_t clips[4]{}, status[4]{};
    auto cycle = [&]<size_t offset>() __attribute__((always_inline)) {
        op.changed = -1;
        op.time = start + offset;
        constexpr int slot = offset & 3;
        if constexpr (clip_history) op.flags.clip_visible = offset < 4 ? p.clip_ring[op.time & 3] : clips[slot];
        if constexpr (status_history) op.flags.status_visible = offset < 4 ? p.status_ring[op.time & 3] : status[slot];
        op.template stage<First + offset>();
        op.hazard = op.changed;
        if (op.changed >= 0) op.hazard_value = op.old;
        if constexpr (clip_history) clips[slot] = op.flags.clipflag;
        if constexpr (status_history) status[slot] = op.flags.statusflag;
        if (op.kick_delay && !--op.kick_delay) vun::kick_now(s, p.kick_addr);
    };
    (cycle.template operator()<Offset>(), ...);
    for (unsigned j = 0; j < 4 && j < sizeof...(Offset); ++j) {
        if constexpr (clip_history) p.clip_ring[(start + j) & 3] = clips[j];
        if constexpr (status_history) p.status_ring[(start + j) & 3] = status[j];
    }
    p.kick_delay = op.kick_delay;
    op.flush_flags();
    op.commit();
    if constexpr (Program::hazards) p.vi_hz_reg = op.hazard;
    if (Program::hazards && op.hazard >= 0) p.vi_hz_old = op.hazard_value;
    op.quotient();
    p.issued += sizeof...(Offset);
    p.pc = op.taken ? op.target : First + sizeof...(Offset);
    if (p.halt_pending) {
        p.halt_delay = 0;
        p.halted = true;
    }
}

template <class Program, unsigned First, unsigned Past> void block(VUState& s, VuPipe& p) {
    span<Program, First>(s, p, std::make_index_sequence<Past - First>{});
}

// Sorted start addresses, including a sentinel just past the last stage.
template <size_t End> struct Boundaries {
    std::array<unsigned, End + 1> entries{};
    size_t count = 0;
    constexpr void add(std::initializer_list<int> values, int base = 0) {
        for (int value : values) {
            const unsigned pc = base + value;
            size_t j = 0;
            while (j < count && entries[j] < pc) ++j;
            if (j < count && entries[j] == pc) continue;
            for (size_t t = count; t > j; --t) entries[t] = entries[t - 1];
            entries[j] = pc;
            ++count;
        }
    }
    constexpr size_t size() const { return count; }
    constexpr unsigned operator[](size_t k) const { return entries[k]; }
};
struct Range {
    void (*run)(VUState&, VuPipe&) = nullptr;
    unsigned count = 0;
};

template <class Program, size_t... K> constexpr auto ranges(std::index_sequence<K...>) {
    constexpr auto starts = Program::boundaries();
    std::array<Range, Program::end> table{};
    constexpr std::array<Range, sizeof...(K)> entries = {
        Range{&block<Program, starts[K], starts[K + 1]>, starts[K + 1] - starts[K]}...};
    for (size_t j = 0; j < entries.size(); ++j) table[starts[j]] = entries[j];
    return table;
}

template <class Program> bool batch(VUState& s, VuPipe& p) {
    static constexpr auto table = ranges<Program>(std::make_index_sequence<Program::boundaries().size() - 1>{});
    p.back_jump = false;
    while (p.pc < p.size && !p.halted) {
        if (p.issued >= p.issue_limit) return true;
        if (p.pc >= Program::end) return false;
        const auto range = table[p.pc];
        if (!range.run || p.pc == Program::interlock || p.kick_delay || p.branch_pending || p.halt_pending ||
            range.count > p.issue_limit - p.issued)
            return step<Program>(s, p);
        if constexpr (requires { Program::strip(s, p); }) {
            if (Program::strip(s, p)) continue;
        }
        range.run(s, p);
        if (p.kick_delay) return p.pc < p.size && !p.halted;
    }
    return false;
}

} // namespace rac1::draw
