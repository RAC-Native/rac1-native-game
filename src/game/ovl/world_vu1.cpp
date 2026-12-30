// Dispatch uploaded terrain, tie and shrub programs by hash. Keep the exact
// entry points for tracing and for comparison with the batched paths.
#include <game/ovl/vu1_parameters.h>
#include <game/ovl/ovl_common.h>
#include <game/ovl/world_vu1.h>

#include <runtime/vu/vu1.h>
#include <runtime/vu/vu_native.h>
#include <runtime/vu/vu_prof.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace rac1 {

namespace {

const WorldVu1Program k_programs[] = {
    {"tfrag A", 0x74c, 0x7af1655d8332d13dull, &world_tfrag_a_step, &world_tfrag_a_fast},
    {"tfrag B", 0x3ba, 0x2a1b011291666a63ull, &world_tfrag_b_step, &world_tfrag_b_fast},
    {"tie A", 0x3d9, 0x52c8f765e4557bbeull, &world_tie_a_step, &world_tie_a_fast},
    {"tie B", 0x6ec, 0xdfa6c7d28920bedfull, &world_tie_b_step, &world_tie_b_fast},
    {"shrub A", 0x16c, 0x617e427100e072d3ull, &world_shrub_a_step, &world_shrub_a_fast},
    {"shrub B", 0x24d, 0x202c265b05300479ull, &world_shrub_b_step, &world_shrub_b_fast},
};

// orig: (none) a program run from `start` to its end (E bit) or its instruction budget; the instruction count
uint64_t world_vu1_run(VUState& vu, uint32_t start, VuNativeStep step) {
    VuMicroRun run;  // (execute_microprogram, with its instruction count for RAC1_VU_PROF)
    run.start(vu, nullptr, 2048, start, step);
    run.limit_issue(2000000);
    while (run.pipe().issued < 2000000 && run.step()) {
    }
    run.finish();
    return run.pipe().issued;
}

// orig: (none) testing (RAC1_VU_SELFCHECK=1): each program run on a copy by the exact port as well, the end state and
// the XGKICK packets compared with the fast port's (what differs goes to stderr)
uint64_t world_vu1_run_checked(const WorldVu1Program& prog, VUState& vu, uint32_t start, const std::function<void(uint32_t)>& kick) {
    using Packets = std::vector<std::vector<uint8_t>>;
    auto tap = [](VUState& st, Packets& out, uint32_t addr) {
        const uint32_t qwc = vu1::gif_packet_qwc(st, addr);
        std::vector<uint8_t> pkt(static_cast<size_t>(qwc) * 16 + 4);
        std::memcpy(pkt.data(), &addr, 4);
        for (uint32_t q = 0; q < qwc; ++q) std::memcpy(&pkt[4 + q * 16], &st.mem[((addr + q) & 0x3ff) << 4], 16);
        out.push_back(std::move(pkt));
    };
    auto ref = std::make_unique<VUState>(vu);
    Packets pr, pf;
    ref->xgkick_hook = [&](uint32_t addr) { tap(*ref, pr, addr); };
    vu.xgkick_hook = [&](uint32_t addr) {
        tap(vu, pf, addr);
        kick(addr);
    };
    const uint64_t ir = world_vu1_run(*ref, start, prog.exact);
    const uint64_t i = world_vu1_run(vu, start, prog.fast);
    static int shown = 0;
    std::string d;
    if (ir != i) d += "issued ";
    if (std::memcmp(ref->vf.data(), vu.vf.data(), sizeof(ref->vf)) != 0) d += "vf ";
    if (ref->vi != vu.vi) d += "vi ";
    if (std::memcmp(&ref->acc, &vu.acc, 16) != 0) d += "acc ";
    if (std::memcmp(&ref->q, &vu.q, 4) != 0 || std::memcmp(&ref->i, &vu.i, 4) != 0) d += "q/i ";
    if (ref->macflag != vu.macflag || ref->statusflag != vu.statusflag || ref->clipflag != vu.clipflag) d += "flags ";
    if (ref->mem != vu.mem) d += "mem ";
    if (pr != pf) d += "kicks ";
    if (!d.empty() && shown++ < 20)
        std::fprintf(stderr, "[vu1 selfcheck] world %s start %03x: the fast port differs from the exact one (%llu / %llu instructions): %s\n", prog.name, start,
                     static_cast<unsigned long long>(ir), static_cast<unsigned long long>(i), d.c_str());
    static int checked = 0;
    if (++checked % 5000 == 0) std::fprintf(stderr, "[vu1 selfcheck] world: %d programs checked\n", checked);
    return i;
}

// orig: (none) a started program run to its end (E bit) on the port, its XGKICKs to the backend
template <int K>
void world_vu1_start(VUState& vu, uint32_t start, const std::function<void(uint32_t)>& kick) {
#if defined(__WIIU__)
    static const bool like_wiiu = std::getenv("RAC1_VU1_LIKE_WIIU") != nullptr;  // testing: as the Wii U's build, which has no such program
    if (like_wiiu) return;
#endif
    static const bool exact = std::getenv("RAC1_VU_EXACT") != nullptr || std::getenv("RAC1_VU1_EXACT") != nullptr;  // testing: the exact step-by-step port
    static const bool check = std::getenv("RAC1_VU_SELFCHECK") != nullptr;
    const WorldVu1Program& prog = k_programs[K];
    vuprof::Scope prof(1);
    if (check && !exact) {
        prof.insns = world_vu1_run_checked(prog, vu, start, kick);
    } else {
        if (vuprof::enabled()) {  // (the XGKICK sink's time counted apart: the GS emulation behind it is not the micro program)
            vu.xgkick_hook = [&kick](uint32_t addr) {
                vuprof::Scope sink(2);
                kick(addr);
            };
        } else {
            vu.xgkick_hook = kick;
        }
        prof.insns = world_vu1_run(vu, start, exact ? prog.exact : prog.fast);
    }
    vu.xgkick_hook = nullptr;
}

}  // namespace

// orig: (none) the six programs, for the oracle's proof
const WorldVu1Program* world_vu1_programs(int& count) {
    count = static_cast<int>(sizeof k_programs / sizeof k_programs[0]);
    return k_programs;
}

// orig: (none) the ports' registration with the VU1 backend (fnv1a64 of each program's instructions)
void world_vu1_register() {
    draw::parameters.read_world([](uint32_t address) { return lwu(address); });
    vu1::register_program(0x000, k_programs[0].n, k_programs[0].hash, &world_vu1_start<0>, "world tfrag A");
    vu1::register_program(0x000, k_programs[1].n, k_programs[1].hash, &world_vu1_start<1>, "world tfrag B");
    vu1::register_program(0x000, k_programs[2].n, k_programs[2].hash, &world_vu1_start<2>, "world tie A");
    vu1::register_program(0x000, k_programs[3].n, k_programs[3].hash, &world_vu1_start<3>, "world tie B");
    vu1::register_program(0x000, k_programs[4].n, k_programs[4].hash, &world_vu1_start<4>, "world shrub A");
    vu1::register_program(0x000, k_programs[5].n, k_programs[5].hash, &world_vu1_start<5>, "world shrub B");
}

}  // namespace rac1
