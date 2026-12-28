// Four normals at a time, with two banks so the EE can fill one while VU0 shades the other.
// The EE supplies three columns of light directions and colours, and the back-light factors.
// Ties have a colour per vertex. Shrubs share a colour across the instance.
#include <game/ovl/world_light_vu0.h>

#include <runtime/vu/vu0.h>
#include <runtime/vu/vu_native.h>

#include <cstdlib>

namespace rac1 {
namespace {

constexpr unsigned batch_size = 4;
constexpr unsigned batch_cycles = 44;
constexpr unsigned program_size = 4 * batch_cycles;

struct LightingBatch {
    VUState& s;
    unsigned first_normal;
    bool tie;

    LightingBatch(VUState& state, unsigned batch)
        : s(state), first_normal(1 + batch_size * (batch % 2)), tie(batch >= 2) {}

    VUVector& normal(unsigned vertex) { return s.vf[first_normal + vertex]; }
    VUVector& colour(unsigned vertex) { return s.vf[first_normal + vertex + 8]; }
    VUVector& result(unsigned vertex) { return tie ? normal(vertex) : colour(vertex); }

    void unpack(unsigned vertex) {
        auto& n = normal(vertex);
        for (int i = 0; i < 3; ++i) n.f[i] = static_cast<float>(n.s[i]) / 32768.0f;
    }

    // One column of a matrix-vector product. Capture the coefficient before overwriting
    // the input on the final column. The fourth lane and accumulator are visible to the EE.
    void accumulate(VUVector& dst, const VUVector& column, uint32_t coefficient, bool start) {
        const float k = vun::cop(coefficient);
        for (int i = 0; i < 4; ++i) {
            const float term = vun::cop(column.u[i]) * k;
            const float sum = start ? term : vun::cop(s.acc.u[i]) + term;
            dst.u[i] = vun::macw(s, i, sum);
        }
        vun::status(s);
    }

    void project(unsigned vertex, unsigned axis) {
        auto& n = normal(vertex);
        accumulate(axis == 2 ? n : s.acc, s.vf[24 + axis], n.u[axis], axis == 0);
    }

    void back_light(unsigned vertex) {
        auto& back = s.vf[17 + vertex];
        for (int i = 0; i < 3; ++i)
            back.u[i] = vun::macw(s, i, vun::cop(normal(vertex).u[i]) * vun::cop(s.vf[30].u[i]));
        vun::macclr(s, 3);  // The masked W lane keeps its value but drops its arithmetic flags.
        vun::status(s);
    }

    void select_light(unsigned vertex) {
        auto& n = normal(vertex);
        for (int i = 0; i < 3; ++i) n.u[i] = vun::fmax_u(n.u[i], s.vf[17 + vertex].u[i]);
    }

    void shade(unsigned vertex, unsigned component) {
        if (component == 0) {
            accumulate(s.acc, tie ? colour(vertex) : s.vf[31], s.vf[0].u[3], true);
        } else {
            accumulate(component == 3 ? result(vertex) : s.acc, s.vf[26 + component],
                       normal(vertex).u[component - 1], false);
        }
    }

    void clamp(unsigned vertex) {
        auto& rgb = result(vertex);
        for (int i = 0; i < 3; ++i) rgb.u[i] = vun::fmin_u(rgb.u[i], vun::u_of(s.i));
    }

    // The exact runner can resume partway through a group. Keep the same phase boundaries
    // for the whole-batch runner, including the final four cycles of flag history.
    void cycle(unsigned phase) {
        if (phase < 4) unpack(phase);
        else if (phase < 16) project((phase - 4) / 3, (phase - 4) % 3);
        else if (phase < 20) back_light(phase - 16);
        else if (phase < 24) select_light(phase - 20);
        else if (phase < 40) shade((phase - 24) / 4, phase % 4);
        else clamp(phase - 40);
    }
};

}  // namespace

bool world_light_vu0_step(VUState& s, VuPipe& p) {
    if (p.pc >= program_size) return false;
    const unsigned phase = p.pc % batch_cycles;
    vun::begin(s, p, false);
    p.vi_hz_reg = -1;
    if (phase == batch_cycles - 2) vun::ebit(p);
    LightingBatch(s, p.pc / batch_cycles).cycle(phase);
    // The colour ceiling is the immediate supplied by the player's VIF upload at each entry.
    if (!phase) s.i = vun::f_of(static_cast<uint32_t>(vu0::global().micro[p.pc]));
    return vun::end(s, p, false, 0);
}

bool world_light_vu0_fast(VUState& s, VuPipe& p) {
    p.back_jump = false;
    if (p.branch_pending || p.kick_delay || p.halt_pending || p.pc % batch_cycles)
        return world_light_vu0_step(s, p);
    if (p.issued >= p.issue_limit) return p.pc < p.size;
    if (p.issue_limit - p.issued < batch_cycles) return world_light_vu0_step(s, p);
    while (world_light_vu0_step(s, p)) {}
    return false;
}

void world_light_vu0_register() {
    if (std::getenv("RAC1_VU0_LIGHT_INTERP")) return;
    const bool exact = std::getenv("RAC1_VU_EXACT") || std::getenv("RAC1_VU0_EXACT");
    // Match the uploaded image by the same runtime fingerprint as the earlier registration.
    vu0::register_program(0, program_size, 0x8330869c13bb8c1dull,
                          exact ? &world_light_vu0_step : &world_light_vu0_fast, "world static lighting");
}

}  // namespace rac1
