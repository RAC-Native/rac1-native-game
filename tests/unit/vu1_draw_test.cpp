// Synthetic states for two cases that are easy to miss in a normal frame.
// No game assets, registration or graphics backend are needed.
#include <game/ovl/moby_vu1.h>
#include <game/ovl/world_vu1.h>

#include <cstdio>
#include <cstring>
#include <initializer_list>

namespace {
using namespace rac1;

bool clip_branch(unsigned bank, VuNativeStep step) {
    VUState vu{};
    VuPipe pipe{};
    pipe.halted = false;
    pipe.size = 2048;
    // Enter just before the clip test. Its delay slot is also a material
    // change return address. A taken branch must still append the UV.
    pipe.pc = 0x61 + 18 * bank;
    pipe.issue_limit = 3;
    vu.vi[1] = 1;
    vu.vi[6] = 7;
    vu.vf[9 + bank].f[0] = 3.f;
    while (pipe.issued < pipe.issue_limit && step(vu, pipe)) {}
    return pipe.issued == 3 && pipe.pc == 0x19d + 36 * bank && vu.vi[6] == 8 &&
           std::memcmp(&vu.mem[7 * 16], vu.vf[9 + bank].u, 4) == 0;
}

bool simultaneous_divide(float denominator, VuNativeStep step) {
    VUState vu{};
    VuPipe pipe{};
    pipe.halted = false;
    pipe.size = 2048;
    pipe.pc = 0x81;
    pipe.issue_limit = 1;
    vu.vf[0].f[3] = 1.f;
    vu.vf[1].f[3] = denominator;
    step(vu, pipe);
    // The upper arithmetic clears DIV's current flag, leaving its sticky bit.
    return pipe.issued == 1 && (vu.statusflag & 0x30u) == 0 && (vu.statusflag & (0x20u << 6)) != 0;
}
}  // namespace

int main() {
    for (auto step : {rac1::moby_vu1_step, rac1::moby_vu1_fast}) {
        for (unsigned bank = 0; bank < 4; ++bank) {
            if (!clip_branch(bank, step)) {
                std::fprintf(stderr, "moby clip branch missed the UV store in bank %u\n", bank);
                return 1;
            }
        }
    }
    for (auto step : {rac1::world_shrub_a_step, rac1::world_shrub_a_fast}) {
        if (!simultaneous_divide(0.f, step) || !simultaneous_divide(-0.f, step)) {
            std::fprintf(stderr, "wrong status after simultaneous divide and multiply-add\n");
            return 1;
        }
    }
    return 0;
}
