// Moby vertex pipeline. The EE streams batches with two, three and one joint per vertex,
// followed by two empty slots that flush the pipeline. Alternate outputs are handed back
// through VF11/12 and VF9/10. The integer handshakes let the EE refill the input registers.
#include <game/ovl/moby_vu0.h>
#include <game/ovl/moby_vu0_math.h>

#include <cstring>

namespace rac1 {
namespace {

constexpr uint32_t rigid = 7, dual = 0x3d, triple = 0x87, flush = 0xd9, stop = 0x10f;
constexpr uint32_t individual = 0x111, two_joints = 0x121, one_joint = 0x12d, shade = 0x132, end = 0x148;

// Both banks use the same stages. The number of blend operations determines the spacing.
struct Slot {
    unsigned joints, start, cycles, bank, phase;

    constexpr explicit Slot(unsigned pc) : joints(0), start(0), cycles(0), bank(0), phase(0) {
        joints = pc < dual ? 1 : pc < triple ? 2 : pc < flush ? 3 : 0;
        start = joints == 1 ? rigid : joints == 2 ? dual : joints == 3 ? triple : flush;
        cycles = joints == 2 ? 37 : joints == 3 ? 41 : 27;
        bank = (pc - start) / cycles;
        phase = (pc - start) % cycles;
    }

    constexpr int colour() const { return bank ? 9 : 11; }
    constexpr int ready() const { return bank ? 1 : 2; }
    constexpr unsigned next() const { return start + (bank ? 0 : cycles); }
    constexpr unsigned remaining() const { return cycles - phase; }

    constexpr unsigned block_size() const {
        if (remaining() == 2 || remaining() == 4) return 2;
        if (remaining() == 6 && joints != 2) return 2;
        if (remaining() == 8 && joints >= 2) return joints == 2 ? 4 : 2;
        if (phase == 0) {
            if (joints >= 2) return cycles - 8;
            // The first flush count test is reached only via a backwards branch.
            return joints || bank ? 2 : 0;
        }
        if (phase == 2 && joints < 2) return cycles - 8;
        return 0;
    }
};

struct Skin : moby_vu::Math {
    VUN_INLINE void unpack(int dst, int src, float scale = 1.0f) {
        for (int i = 0; i < 4; ++i) reg(dst).f[i] = static_cast<float>(reg(src).s[i]) * scale;
    }

    VUN_INLINE void pack(int dst, int src, int count = 4, float scale = 1.0f) {
        for (int i = 0; i < count; ++i) reg(dst).u[i] = vun::ftoi(reg(src).u[i], scale);
    }

    VUN_INLINE void load(int dst, int base, int offset) {
        std::memcpy(reg(dst).u, vun::qw(s, s.vi[base] + offset), 16);
    }

    VUN_INLINE void save(int src, int base, int offset) {
        std::memcpy(vun::qw(s, s.vi[base] + offset), reg(src).u, 16);
    }

    VUN_INLINE void start(unsigned n) {
        vun::begin(s, pipe, n == 2);
        if (!n) --s.vi[3];
        if (n == 1) s.vi[1] = s.vi[0] + 1;
        if (n == 2) {
            const float prior = s.q;
            vun::vdiv(s, reg(0).u[0], reg(0).u[3]);
            vun::efu_issued(s, pipe, prior, 0x38);
        }
        if (n < 4) {
            const int dst = (n < 2 ? 15 : 17) + n;
            for (int i = 0; i < 4; ++i) reg(dst).u[i] = vun::fmax_u(reg(0).u[i], reg(0).u[3]);
        }
        if (n == 3 && s.vi[3] >= 0) jump(dual);
        if (n == 4) s.vi[11] = s.vi[0] + 2;
        if (n == 5 && s.vi[4] != s.vi[0]) jump(triple);
    }

    // One result occupies two registers. The first is overwritten with the busy marker
    // while the input's joint rows and normal are fetched.
    VUN_INLINE void inputs(const Slot& slot) {
        const int n = slot.phase;
        auto index = [&](int dst, int src, int component) __attribute__((always_inline)) { s.vi[dst] = static_cast<int16_t>(reg(src).u[component]); };
        const bool rigid_or_flush = slot.joints < 2;
        if (n == (rigid_or_flush ? 3 : slot.joints == 2 ? 9 : 8)) load(slot.colour(), 0, 255);
        if (n == (rigid_or_flush ? 14 : slot.joints == 2 ? 19 : 10)) s.vi[slot.ready()] = s.vi[0] + 1;
        if (!slot.joints) {
            if (!n && s.vi[11] == s.vi[0]) jump(stop);
            if (n == 15) --s.vi[11];
        } else if (slot.joints == 1) {
            if (!n && s.vi[5] == s.vi[0]) jump(flush + slot.bank * slot.cycles + 2);
            if (n == 1) index(8, 3, 3);
            if (n == 2) index(6, 3, 2);
            if (n >= 9 && n < 13) load(21 + n - 9, 6, n - 9);
            if (n == 15) --s.vi[5];
        } else {
            const bool two = slot.joints == 2;
            if (n == 0) index(two ? 8 : 6, two ? 4 : 3, 2);
            if (n == 1) index(two ? 6 : 7, 3, two ? 2 : 3);
            if (n == 2) index(two ? 7 : 8, 3, two ? 3 : 1);
            if (n == 3) index(9, 4, 3);
            if (!two && n == 6) s.vi[8] &= s.vi[10];
            if (!two && n == 7) --s.vi[4];
            if (two && slot.remaining() == 8) --s.vi[3];
            if (two && slot.remaining() == 10 && s.vi[3] == s.vi[0]) jump(triple + 33 + slot.bank * 41);
            if (!two && slot.remaining() == 8 && s.vi[4] == s.vi[0]) jump(rigid + 21 + slot.bank * 27);
        }
        if (slot.joints == 1 || slot.joints == 2) {
            const int row = n - 5;
            if (row >= 0 && row < 4) save(5 + row, 8, row);
        }
    }

    // Blended matrices are streamed through two alternating temporaries while their
    // earlier rows are being consumed. The final row shares registers with the weights.
    VUN_INLINE void blend(const Slot& slot) {
        const int width = slot.joints;
        const int fetch = static_cast<int>(slot.phase) - 11;
        if (fetch >= 0 && fetch < 4 * width) {
            const int row = fetch / width, joint = fetch % width;
            int dst;
            if (joint == width - 1) dst = row == 3 ? 15 : 21 + row;
            else if (width == 2) dst = 25 + row % 3;
            else if (row % 2) dst = 26 + joint;
            else dst = joint ? 25 : 15;
            load(dst, 6 + joint, row);
        }

        const int term = fetch - 4;
        if (term < 0 || term >= 4 * width) return;
        const int row = term / width, joint = term % width;
        const bool last = joint + 1 == width;
        int src;
        if (last) src = row == 3 ? 15 : 21 + row;
        else if (width == 2) src = 25 + row % 3;
        else if (row % 2) src = 26 + joint;
        else src = joint ? 25 : 15;
        product(last ? 21 + row : 0, src, lane(24, joint), joint != 0);
    }

    // The light basis shares space with the joint blend. Restore its columns from VU
    // memory as the temporaries die. The back factors occupy the third column briefly.
    VUN_INLINE void basis(const Slot& slot) {
        const int left = slot.remaining();
        if (slot.joints < 2) {
            if (left == 14) load(27, 0, 251);
        } else {
            if (left >= 15 && left <= 17) {
                const int i = slot.joints == 2 ? left - 15 : 17 - left;
                load(25 + i, 0, i == 2 ? 251 : 252 + i);
            }
            if (left >= 11 && left <= 14) save(21 + 14 - left, 9, 14 - left);
        }
    }

    VUN_INLINE void begin_vertex(const Slot& slot) {
        const unsigned n = slot.phase;
        if (!n) product(0, 23, lane(13, 3), true);
        if (n == 1) product(17, 24, one(), true);
        if (n == 2) unpack(13, 1);
        if (n == 4) reg(14) = reg(2);
        if (slot.joints > 1) {
            if (n == 3) unpack(24, 4, 1.0f / 4096.0f);
            const unsigned scaling = slot.joints == 2 ? 11 : 10;
            if (n == scaling - 1) immediate();
            if (n == scaling) product(24, 24, vun::copf(s.i), false);
        }
        if (n == (slot.joints == 1 ? 9u : slot.joints == 2 ? 10u : 11u))
            product(14, 14, lane(14, 2), false, 3);
        if (slot.remaining() >= 12 && slot.remaining() <= 14) {
            const int axis = 14 - slot.remaining();
            product(axis == 2 ? 15 : 0, 21 + axis, lane(14, axis == 2 ? 3 : axis), axis != 0);
        }
    }

    VUN_INLINE void light(const Slot& slot) {
        const int n = static_cast<int>(slot.phase) - (slot.joints >= 2 ? 1 : 0);
        if (n == 3 || n == 8) offset(16, 16, lane(16, n == 3 ? 1 : 2), 1);
        if (n == 4) {
            for (int i = 0; i < 4; ++i) reg(20).u[i] = vun::fmax_u(reg(19).u[i], reg(20).u[i]);
        }
        if (n >= 5 && n <= 7) rotate(19, 25, 15, n - 5);
        const int colour_axis = n - (slot.joints >= 2 ? 11 : 10);
        if (colour_axis >= 0 && colour_axis < 3) rotate(20, 28, 20, colour_axis);
        const int left = slot.remaining();
        if (left == 11) product(0, 20, vun::copf(s.q), false);
        if (left == 10) write(reg(20), 15, vun::vmul(lanes(19), lanes(27)));
        if (left == (slot.joints < 2 ? 10 : 9)) load(27, 0, 254);
        if (left == 9) product(slot.colour(), 31, one(), true);
        if (left == 8) pack(slot.colour() + 1, 18);
        if (left == 7) {
            const float prior = s.q;
            vun::vrsqrt(s, reg(0).u[3], reg(16).u[0]);
            vun::efu_issued(s, pipe, prior, 0x3a);
            if (slot.joints) write(reg(16), 15, vun::vmul(lanes(15), lanes(15)));
        }
    }

    VUN_INLINE void stream(const Slot& slot) {
        const int left = slot.remaining();
        vun::begin(s, pipe, left == 7);
        inputs(slot);
        if (slot.joints) begin_vertex(slot);
        light(slot);
        if (slot.joints >= 2) blend(slot);
        basis(slot);
        // Wait for the EE on the opposite bank, overlapping the first two position terms.
        if (left == 6 || left == 4) {
            if (s.vi[3 - slot.ready()] == s.vi[0]) jump(slot.next());
        }
        if (left == 2) jump(pipe.pc - 2);
        if (left == 5) reg(18) = reg(17);
        if (slot.joints && (left == 6 || left == 5))
            product(0, 21 + 6 - left, lane(13, 7 - left), left == 5);
    }

    // The second list supplies one vertex at a time, with its matrices already in VF10..21.
    VUN_INLINE void single(unsigned pc) {
        vun::begin(s, pipe, false);
        if (pc < shade) {
            const int joints = pc < two_joints ? 3 : pc < one_joint ? 2 : 1;
            const int n = pc - (joints == 3 ? individual : joints == 2 ? two_joints : one_joint);
            const int prep = n - (joints > 1);
            if (prep < 0) unpack(9, 9, 1.0f / 4096.0f);
            if (prep == 0) product(4, 8, lane(8, 2), false, 3);
            if (prep == 1) offset(5, 0, lane(8, 3), 4);
            if (prep == 2) unpack(1, 7);
            if (joints == 1) {
                if (n < 4) reg(18 + n) = reg(10 + n);
            } else if (prep >= 3) {
                const int row = (prep - 3) / joints, joint = (prep - 3) % joints;
                product(joint + 1 == joints ? 18 + row : 0, 10 + joint * 4 + row, lane(9, joint), joint != 0);
                if (row == 3 && joint == joints - 2) jump(shade);
            }
            return;
        }
        const int n = pc - shade;
        if (n < 3) product(n == 2 ? 4 : 0, 18 + n, n == 2 ? lane(5, 2) : lane(4, n), n != 0);
        else if (n < 7) product(n == 6 ? 1 : 0, 15 + n, n == 6 ? one() : lane(1, n - 3), n != 3);
        else if (n < 10) rotate(2, 25, 4, n - 7, 7);
        else if (n < 13) rotate(3, 22, 4, n - 10);
        else if (n == 13) {
            for (int i = 0; i < 3; ++i) reg(2).u[i] = vun::fmax_u(reg(2).u[i], reg(0).u[i]);
        } else if (n == 14) pack(1, 1);
        else if (n == 16) offset(3, 3, one(), 3);
        else if (n == 17) product(0, 31, one(), false);
        else if (n >= 18 && n <= 20) {
            if (n == 20) vun::ebit(pipe);
            product(n == 20 ? 2 : 0, 28 + n - 18, lane(2, n - 18), true);
        } else if (n == 21) pack(3, 3, 2, 4096.0f);
    }
};

struct Program {
    static constexpr unsigned block_size(unsigned pc) {
        if (pc < rigid) return pc == 0 ? 5 : pc == 5 ? 2 : 0;
        if (pc < stop) return Slot(pc).block_size();
        if (pc == stop) return 2;
        if (pc == individual || pc == two_joints) return pc == individual ? 16 : 12;
        if (pc == one_joint) return 5;
        return pc == shade ? end - shade : 0;
    }

    template<uint32_t Pc>
    VUN_INLINE static bool at(VUState& s, VuPipe& p) {
        Skin skin{{s, p}};
        if constexpr (Pc < rigid) skin.start(Pc);
        else if constexpr (Pc < stop) {
            constexpr Slot slot(Pc);
            skin.stream(slot);
        } else if constexpr (Pc < individual) {
            vun::begin(s, p, false);
            if (Pc == stop) vun::ebit(p);
        } else skin.single(Pc);
        return skin.finish();
    }
};

}  // namespace

// orig: 0x00100090
bool moby_vu0_skin_step(VUState& s, VuPipe& p) {
    static constexpr auto steps = moby_vu::step_table<Program>(std::make_integer_sequence<uint32_t, end>{});
    return p.pc < end && steps[p.pc](s, p);
}

bool moby_vu0_skin_fast(VUState& s, VuPipe& p) {
    static constexpr auto blocks = moby_vu::block_table<Program>(std::make_integer_sequence<uint32_t, end>{});
    auto size = [](uint32_t pc) { return pc < end ? Program::block_size(pc) : 0u; };
    return moby_vu::run_blocks(s, p, size, moby_vu0_skin_step, [](VUState& state, VuPipe& pipe, unsigned) { return blocks[pipe.pc](state, pipe); });
}

}  // namespace rac1
