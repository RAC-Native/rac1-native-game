// The same sine approximation drives drop shadows, sky sprites and Novalis water.
// Cosine is the phase-shifted entry. The rotation helper evaluates both in parallel.
#include <game/ovl/moby_vu0.h>
#include <game/ovl/moby_vu0_math.h>

namespace rac1 {
namespace {

constexpr uint32_t cosine = 0x190, sine = 0x192, orientation = 0x1a3, pair = 0x1c4, compose = 0x1e5;

struct ShadowAngles : moby_vu::Math {
    // Fold into the central half-turn, then form x^2 and the odd powers through x^9.
    // The pair entry interleaves separate banks ten registers apart.
    void fold(int base, int phase) {
        const int angle = base + 1;
        auto& x = reg(angle).u[0];
        if (phase < 2) {
            const float reflected = lane(5 + phase, 0) - lane(angle, 0);
            write(reg(angle + 1 + phase), 1, [&](int) { return reflected; });
        } else if (phase == 2) x = vun::fmin_u(x, reg(angle + 1).u[0]);
        else if (phase == 3) x = vun::fmax_u(x, reg(angle + 2).u[0]);
        else {
            const int power = phase - 4;
            const int factor = power < 2 ? angle : angle + power;
            product(angle + 1 + power, factor, lane(power ? angle + 1 : angle, 0), false, 1);
        }
    }

    // Each coefficient arrives with the preceding term in the player's VIF upload.
    void polynomial(int base, int dst, int term) {
        const int power = base + (term ? term + 2 : 1);
        product(term == 4 ? dst : 0, power, term ? vun::copf(s.i) : one(), term != 0, 1);
        if (term < 4) immediate();
    }

    void evaluate(uint32_t pc) {
        const bool both = pc >= pair;
        const int phase = pc - (both ? pair : cosine);
        if (phase == 0) immediate();
        else if (phase == 1) {
            offset(both ? 11 : 1, 1, vun::copf(s.i), 1);
            if (both) immediate();
        } else if (!both && phase == 2) immediate();
        else {
            const int stage = phase - (both ? 2 : 3);
            const int terms = both ? 18 : 9;
            if (stage < 2) {
                offset(5 + stage, 0, vun::copf(s.i), 1);
                if (stage == 0) immediate();
            } else if (stage < terms + 2) {
                const int n = stage - 2;
                fold(both ? 10 * (n % 2) : 0, both ? n / 2 : n);
            } else {
                const int n = stage - terms - 2;
                if (!both && n == 3) vun::ebit(pipe);
                if (both && n == 9) jump(static_cast<uint32_t>(s.vi[15]));
                if (n < 10) polynomial(n >= 5 ? 10 : 0, n >= 5 ? 2 : 1, n % 5);
            }
        }
    }

    void axis_z(int dst) {
        for (int i = 0; i < 4; ++i) reg(dst).u[i] = reg(0).u[(i + 1) % 4];
    }

    void call(uint32_t subroutine) {
        s.vi[15] = static_cast<int16_t>(pipe.pc + 2);
        jump(subroutine);
    }

    // Construct an XYZ rotation. Skip axes whose angles compared equal to zero.
    void start_basis(int n) {
        if (n == 0) {
            axis_z(22);
            write(reg(31), 7, [&](int i) { return lane(1, i) + lane(0, i); });
        } else if (n <= 3) {
            s.vi[10 + n] = static_cast<int16_t>(s.vi[0] + (1 << (4 - n)));
            if (n < 3) product(19 + n, 0, lane(0, 0), false, 15 ^ (1 << (n - 1)));
            else offset(20, 0, one(), 1);
        } else if (n == 4) {
            s.vi[10] = static_cast<int16_t>(s.vi[0] | s.mac_visible);
            offset(21, 0, one(), 2);
        } else if (n == 5 || n == 6 || n == 8) {
            s.vi[n == 8 ? 13 : n + 6] &= s.vi[10];
        }
        if (n == 7 && s.vi[11] != s.vi[0]) jump(orientation + 15);
        if (n == 7 || n == 8) product(17 + n, 0, lane(0, 0), false);
        if (n == 9) call(pair);
        if (n >= 11) {
            const bool last = n >= 13;
            const float value = lane((n == 11 || n == 13) ? 2 : 1, 0);
            offset(last ? 22 : 21, 0, n == 14 ? -value : value, n == 11 || n == 14 ? 2 : 4);
        }
    }

    void next_axis(int axis, int phase) {
        const bool yaw = axis == 1;
        const int row = yaw ? 26 : 25;
        const int mask = 1 << (3 - axis);
        if (phase == 0) {
            if (s.vi[11 + axis] != s.vi[0]) jump(pipe.pc + 8);
            offset(1, 0, lane(31, axis), 1);
        }
        if (phase == 1 && !yaw) axis_z(26);
        if (phase == 2) {
            call(pair);
            product(yaw ? 26 : 24, 0, lane(0, 0), false);
        }
        if (phase == 3) {
            if (yaw) offset(25, 0, one(), 2);
            else product(25, 0, lane(0, 0), false);
        }
        if (phase >= 4) {
            const bool diagonal = (phase % 2) == 0;
            const float value = lane(diagonal ? 2 : 1, 0);
            const bool negate = phase == (yaw ? 5 : 7);
            if (phase == 6) call(compose);
            offset(phase < 6 ? 24 : row, 0, negate ? -value : value, phase == 4 || phase == 7 ? 1 : mask);
        }
    }

    void run(uint32_t pc) {
        if (pc < orientation || (pc >= pair && pc < compose)) evaluate(pc);
        else if (pc < orientation + 15) start_basis(pc - orientation);
        else if (pc < pair - 2) {
            const int n = pc - (orientation + 15);
            next_axis(1 + n / 8, n % 8);
        } else if (pc == pair - 2) {
            vun::ebit(pipe);
            reg(23) = reg(0);
        } else if (pc >= compose) {
            const int n = pc - compose;
            if (n == 7) jump(static_cast<uint32_t>(s.vi[15]));
            rotate(20 + n / 3, 24, 20 + n / 3, n % 3);
        }
    }
};

}  // namespace

// orig: 0x0010e4d0
bool moby_vu0_shadow_step(VUState& s, VuPipe& p) {
    if (p.pc < cosine || p.pc >= compose + 9) return false;
    vun::begin(s, p, false);
    ShadowAngles angles{{s, p}};
    angles.run(p.pc);
    return angles.finish();
}

bool moby_vu0_shadow_fast(VUState& s, VuPipe& p) {
    auto cycles = [](uint32_t pc) { return pc == cosine ? sine - cosine : pc == sine ? orientation - sine : 0u; };
    return moby_vu::run_blocks(s, p, cycles, moby_vu0_shadow_step);
}

}  // namespace rac1
