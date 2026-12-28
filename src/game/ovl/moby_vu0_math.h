// Vector arithmetic shared by the moby VU0 passes. Use the engine's floating point and flag
// rules. In particular a masked lane loses its arithmetic flags without changing its value.
#pragma once

#include <runtime/vu/vu0.h>
#include <runtime/vu/vu_native.h>

namespace rac1::moby_vu {

struct Math {
    VUState& s;
    VuPipe& pipe;
    bool branch = false;
    uint32_t target = 0;

    VUVector& reg(int n) { return s.vf[n]; }
    float lane(int n, int i) { return vun::cop(reg(n).u[i]); }
    float one() { return lane(0, 3); }
    void jump(uint32_t address) { branch = true; target = address; }
    void immediate() { s.i = vun::f_of(static_cast<uint32_t>(vu0::global().micro[pipe.pc])); }
    bool finish() { return vun::end(s, pipe, branch, target); }

    template<class Compute>
    void write(VUVector& out, int mask, Compute value) {
        for (int i = 0; i < 4; ++i) {
            if (mask & (1 << i)) out.u[i] = vun::macw(s, i, value(i));
            else vun::macclr(s, i);
        }
        vun::status(s);
    }

    void offset(int dst, int src, float delta, int mask) {
        write(reg(dst), mask, [&](int i) { return lane(src, i) + delta; });
    }

    // One column of a weighted sum. A destination of zero keeps the partial sum in ACC.
    void product(int dst, int src, float weight, bool add, int mask = 15) {
        write(dst ? reg(dst) : s.acc, mask, [&](int i) {
            const float term = lane(src, i) * weight;
            return add ? vun::cop(s.acc.u[i]) + term : term;
        });
    }

    void rotate(int dst, int matrix, int vector, int axis, int mask = 15) {
        product(axis == 2 ? dst : 0, matrix + axis, lane(vector, axis), axis != 0, mask);
    }
};

// A call can run to the end of a block, but must yield at a backwards edge so the EE
// gets a chance to supply the next vertex. The caller can also cap the instruction count.
template<class BlockSize, class Step>
bool run_blocks(VUState& s, VuPipe& pipe, BlockSize size, Step step) {
    pipe.back_jump = false;
    if (pipe.halt_pending || pipe.branch_pending || pipe.kick_delay) return step(s, pipe);
    for (;;) {
        const unsigned count = size(pipe.pc);
        if (!count) return step(s, pipe);
        if (pipe.issued >= pipe.issue_limit) return pipe.pc < pipe.size;
        if (pipe.issue_limit - pipe.issued < count) return step(s, pipe);
        const uint32_t start = pipe.pc;
        for (unsigned i = 0; i < count; ++i)
            if (!step(s, pipe)) return false;
        if (pipe.pc < start + count) {
            pipe.back_jump = true;
            return true;
        }
    }
}

}  // namespace rac1::moby_vu
