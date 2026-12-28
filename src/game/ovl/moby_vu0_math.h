// Vector arithmetic shared by the moby VU0 passes. Use the engine's floating point and flag
// rules. In particular a masked lane loses its arithmetic flags without changing its value.
#pragma once

#include <runtime/vu/vu0.h>
#include <runtime/vu/vu_native.h>
#include <runtime/vu/vu_native_fast.h>

#include <array>
#include <utility>

namespace rac1::moby_vu {

struct Math {
    VUState& s;
    VuPipe& pipe;
    bool branch = false;
    uint32_t target = 0;

    VUN_INLINE VUVector& reg(int n) { return s.vf[n]; }
    VUN_INLINE float lane(int n, int i) { return vun::cop(reg(n).u[i]); }
    VUN_INLINE float one() { return lane(0, 3); }
    VUN_INLINE void jump(uint32_t address) { branch = true; target = address; }
    VUN_INLINE void immediate() { s.i = vun::f_of(static_cast<uint32_t>(vu0::global().micro[pipe.pc])); }
    VUN_INLINE bool finish() { return vun::end(s, pipe, branch, target); }

    // The four lanes at once, with the engine's vector form of the same clamps and flags.
    VUN_INLINE vun::I4 lanes(int n) { return vun::cop4(vun::ld4(reg(n))); }
    VUN_INLINE void write(VUVector& out, int mask, vun::I4 value) {
        const vun::I4 result = vun::fin_m(s, value, static_cast<uint32_t>(mask));
        if (mask == 15) return vun::st4(out, result);
        alignas(16) uint32_t u[4];
        _mm_store_si128(reinterpret_cast<__m128i*>(u), result);
        for (int i = 0; i < 4; ++i)
            if (mask & (1 << i)) out.u[i] = u[i];
    }

    VUN_INLINE void offset(int dst, int src, float delta, int mask) {
        write(reg(dst), mask, vun::vadd(lanes(src), vun::bits4(vun::u_of(delta))));
    }

    // One column of a weighted sum. A destination of zero keeps the partial sum in ACC.
    VUN_INLINE void product(int dst, int src, float weight, bool add, int mask = 15) {
        vun::I4 term = vun::vmul(lanes(src), vun::bits4(vun::u_of(weight)));
        if (add) term = vun::vadd(vun::cop4(vun::ld4(s.acc)), term);
        write(dst ? reg(dst) : s.acc, mask, term);
    }

    VUN_INLINE void rotate(int dst, int matrix, int vector, int axis, int mask = 15) {
        product(axis == 2 ? dst : 0, matrix + axis, lane(vector, axis), axis != 0, mask);
    }
};

// A call can run to the end of a block, but must yield at a backwards edge so the EE
// gets a chance to supply the next vertex. The caller can also cap the instruction count.
// `block` runs the `count` instructions of the block at the pipe's address.
template<class BlockSize, class Step, class Block>
bool run_blocks(VUState& s, VuPipe& pipe, BlockSize size, Step step, Block block) {
    pipe.back_jump = false;
    if (pipe.halt_pending || pipe.branch_pending || pipe.kick_delay) return step(s, pipe);
    for (;;) {
        const unsigned count = size(pipe.pc);
        if (!count) return step(s, pipe);
        if (pipe.issued >= pipe.issue_limit) return pipe.pc < pipe.size;
        if (pipe.issue_limit - pipe.issued < count) return step(s, pipe);
        const uint32_t start = pipe.pc;
        if (!block(s, pipe, count)) return false;
        if (pipe.pc < start + count) {
            pipe.back_jump = true;
            return true;
        }
    }
}

template<class BlockSize, class Step>
bool run_blocks(VUState& s, VuPipe& pipe, BlockSize size, Step step) {
    return run_blocks(s, pipe, size, step, [step](VUState& state, VuPipe& at, unsigned count) {
        for (unsigned i = 0; i < count; ++i)
            if (!step(state, at)) return false;
        return true;
    });
}

// One function per address: a stage works out its registers from its place in the program, and with the
// address a constant the compiler does that work, not each vertex.
template<class Program, uint32_t... Pc>
constexpr std::array<VuNativeStep, sizeof...(Pc)> step_table(std::integer_sequence<uint32_t, Pc...>) {
    return {&Program::template at<Pc>...};
}

// The same for whole blocks (only a block's last two instructions branch, so its addresses are known too).
template<class Program, uint32_t Pc, uint32_t... I>
bool block_at(VUState& s, VuPipe& pipe, std::integer_sequence<uint32_t, I...>) {
    return (Program::template at<Pc + I>(s, pipe) && ...);
}
template<class Program, uint32_t Pc>
bool block_from(VUState& s, VuPipe& pipe) {
    return block_at<Program, Pc>(s, pipe, std::make_integer_sequence<uint32_t, Program::block_size(Pc)>{});
}
template<class Program, uint32_t... Pc>
constexpr std::array<VuNativeStep, sizeof...(Pc)> block_table(std::integer_sequence<uint32_t, Pc...>) {
    return {(Program::block_size(Pc) != 0 ? &block_from<Program, Pc> : nullptr)...};
}

}  // namespace rac1::moby_vu
