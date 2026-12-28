// Static lighting of tie and shrub instances. Build a light basis in object space, then feed
// batches of four normals to VU0. Instances share light sets but keep separate output colours.
#include <game/ovl/world_lighting.h>

#include <game/ovl/ovl_reloc.h>
#include <game/ovl/world_cull_hand.h>

namespace rac1 {
namespace {

using namespace vu0l;
constexpr int ones = 21, directions = 24, colours = 27, back = 30;
constexpr int local_point = directions + 2, point_colour = colours + 2;

enum class Mesh { Tie, Shrub };

template <class Registers>
struct InstanceLighting {
    Registers u;

    void load(int reg, uint32_t address) { world_hand::ram_load_vf(u, reg, address); }

    void sum_xyz(int r) {
        u.addabc(r, u.lane(r, 1), X);
        u.maddbc(r, ones, u.lane(r, 2), X);
    }

    void normalise(int r, int squares) {
        sum_xyz(squares);
        u.rsqrt(u.lane(0, 3), u.lane(squares, 0));
        u.mulbc(r, r, u.q, XYZ);
    }

    // The low two nibbles select sets. The upper byte is the fraction of the second.
    void sunlight(uint32_t selector) {
        const uint32_t sets = OV(0x0017fec0u);
        const uint32_t a = sets + 64 * (selector & 15);
        const uint32_t b = sets + 64 * ((selector >> 4) & 15);
        if (selector < 256) {
            for (int i = 0; i < 2; ++i) {
                load(colours + i, a + 32 * i);
                load(directions + i, a + 32 * i + 16);
            }
            u.interlock();
        } else {
            u.set_words(1, (selector >> 8) * 16, 0, 0, 0);
            u.interlock();
            u.itof(1, 1, X, 1.0f / 4096.0f);
            u.subbc(1, 0, u.lane(1, 0), W);
            for (int i = 0; i < 4; ++i) {
                load(2 + i, a + 16 * i);
                load(6 + i, b + 16 * i);
                u.mulbc(2 + i, 2 + i, u.lane(1, 3), XYZW);
                u.mulbc(6 + i, 6 + i, u.lane(1, 0), XYZW);
            }
            for (int i = 0; i < 2; ++i) {
                u.add(directions + i, 3 + 2 * i, 7 + 2 * i, XYZW);
                u.add(colours + i, 2 + 2 * i, 6 + 2 * i, XYZW);
            }
            for (int i = 0; i < 2; ++i) {
                u.mul(1, directions + i, directions + i, XYZW);
                normalise(directions + i, 1);
            }
        }
        for (int i = 0; i < 2; ++i) {
            u.addbc(back, 0, u.lane(colours + i, 3), 1 << i);
            u.subbc(colours + i, 0, u.lane(0, 3), W);
        }
    }

    // Each point contributes its unit direction and a colour attenuated by distance.
    // The sign of the VU subtraction decides sphere membership, including signed zero.
    void point_lights(uint32_t bounds) {
        load(10, bounds);
        u.sub(local_point, 0, 0, XYZW);
        u.sub(point_colour, 0, 0, XYZW);
        int contributors = 0;
        for (uint32_t lights = lhu(bounds + 30) | 0xf0000u; (lights & 15) != 15; lights >>= 4) {
            const uint32_t light = OV(0x001802c0u) + 32 * (lights & 15);
            load(1, light);
            load(2, light + 16);
            u.div(u.lane(0, 3), u.lane(2, 3));
            u.sub(2, 10, 2, XYZ);
            u.mul(4, 2, 2, XYZW);
            sum_xyz(4);
            u.mulbc(11, 0, u.q, W);
            u.subbc_flags(4, u.lane(4, 0), W);
            const bool outside = (u.macflags() & 0x10) != 0;
            u.sqrt(u.lane(4, 0));
            if (outside) continue;

            u.mulbc(11, 11, u.q, W);
            u.mulbc(4, 0, u.q, W);
            u.subbc(11, 0, u.lane(11, 3), W);
            u.div(u.lane(0, 3), u.lane(4, 3));
            u.mulbc(1, 1, u.lane(11, 3), XYZW);
            u.mulabc(2, u.q, XYZ);
            u.maddbc(local_point, local_point, u.lane(0, 3), XYZ);
            u.add(point_colour, point_colour, 1, XYZW);
            ++contributors;
        }
        u.mul(1, local_point, local_point, XYZW);
        if (contributors > 1) normalise(local_point, 1);
        u.subbc(local_point, 0, u.lane(0, 3), W);
        u.addbc(back, 0, u.lane(point_colour, 3), Z);
        u.subbc(point_colour, 0, u.lane(0, 3), W);
        for (int i = 0; i < 3; ++i) u.sub(directions + i, 0, 0, W);
    }

    // The colour arithmetic uses floats with a unit in the last place of 1/128.
    // Put each channel in the low byte, as in terrain lighting.
    void base_colour(int reg, uint32_t rgba) {
        const uint32_t bias = f2u(65536.0f);
        u.set_words(reg, bias + (rgba & 255), bias + ((rgba >> 8) & 255),
                    bias + ((rgba >> 16) & 255), bias + (rgba >> 24));
    }

    void transform(Mesh mesh, uint32_t data) {
        for (int row = 0; row < 3; ++row) load(1 + row, data + 16 * row);
        if (mesh == Mesh::Tie) {
            for (int r = 1; r <= 3; ++r) u.mulbc(r, r, u.lane(r, 3), XYZ);
        } else {
            base_colour(31, lwu(data + 12));
            for (int r = 1; r <= 3; ++r) u.mul(3 + r, r, r, XYZ);
            for (int r = 1; r <= 3; ++r) normalise(r, 3 + r);
        }
        // Negate and transpose the basis, then arrange the three light directions
        // as columns so VU0 computes all three dot products in one vector.
        for (int row = 0; row < 3; ++row)
            for (int col = 0; col < 3; ++col)
                u.subbc(4 + col, 0, u.lane(1 + row, col), 1 << row);
        for (int i = 0; i < 3; ++i) u.rotate(1 + i, 4, 5, 6, directions + i, XYZ);
        for (int row = 0; row < 3; ++row)
            for (int col = 0; col < 3; ++col)
                u.addbc(directions + col, 0, u.lane(1 + row, col), 1 << row);
    }

    void send_batch(Mesh mesh, int bank, uint32_t normals, uint32_t base) {
        for (int i = 0; i < 4; ++i) {
            const int reg = 1 + bank * 4 + i;
            const uint32_t n = normals + i * 8;
            u.set_words(reg, lh(n), lh(n + 2), lh(n + 4), lh(n + 6));
            if (mesh == Mesh::Tie)
                base_colour(reg + 8, eer::pext5(eer::mkw(lhu(base + 2 * i), 0, 0, 0)).w());
        }
        u.store();
        vu0::call((mesh == Mesh::Tie ? 0x58 : 0) + bank * 0x2c);
        u.load();
    }

    void shade(Mesh mesh, uint32_t data, uint32_t normals, uint32_t out) {
        const int batches = mesh == Mesh::Tie ? 16 : 6;
        const int first = mesh == Mesh::Tie ? 1 : 9;
        // The output trails the input by one batch. The last lookahead still runs and
        // determines VU0's final state, even though its colours are never written to RAM.
        for (int batch = 0; batch <= batches; ++batch) {
            const int bank = batch % 2;
            send_batch(mesh, bank, normals + 32 * batch, data + 0x140 + 8 * batch);
            if (!batch) continue;
            for (int i = 0; i < 4; ++i) {
                const int reg = first + 4 * (1 - bank) + i;
                uint32_t rgba = 0;
                for (int lane = 0; lane < 4; ++lane) rgba |= (u.word(reg, lane) & 255) << (8 * lane);
                sw(out, rgba);
                out += 4;
            }
        }
    }

    void run(Mesh mesh, uint32_t list) {
        const bool tie = mesh == Mesh::Tie;
        // Keep the scratchpad spill area visible even when the list is empty.
        for (uint32_t p = tie ? 0x3fd8 : 0x3fe0; p < 0x4000; p += 8) sd(SPR_BASE + p, 0);
        const uint32_t bounds = lwu(tie ? OV(0x00160fc0u) : OV(0x00160494u));
        const uint32_t instances = lwu(tie ? OV(0x00160fc8u) : OV(0x0016049cu));
        const uint32_t classes = tie ? OV(0x001c5800u) : OV(0x001bc030u);
        const uint32_t shrub_colours = tie ? 0 : lwu(OV(0x001604a0u));
        load(ones, OV(0x0015fb40u));
        for (; lhu(list) != 0xffff; list += 2) {
            const uint32_t index = lhu(list);
            const uint32_t box = bounds + 32 * index;
            const uint32_t data = instances + (tie ? 0x1c0 : 0x40) * index;
            sunlight(lhu(box + 28));
            point_lights(box);
            transform(mesh, data);
            if (lbu(box + 27)) sb(box + 27, 0);
            const uint32_t cls = lwu(classes + 4 * lbu(box + 26));
            shade(mesh, data, lwu(cls + (tie ? 12 : 44)), tie ? data + 64 : shrub_colours + 96 * index);
        }
    }
};

}  // namespace

// orig: 0x00297728
void world_tie_lighting(uint32_t list) {
    world_hand::run_pass<InstanceLighting>([&](auto& lighting) { lighting.run(Mesh::Tie, list); });
}

// orig: 0x00288908
void world_shrub_lighting(uint32_t list) {
    world_hand::run_pass<InstanceLighting>([&](auto& lighting) { lighting.run(Mesh::Shrub, list); });
}

}  // namespace rac1
