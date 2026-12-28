// Shrubs share class unpacking. The regular pass projects vertices as it reads
// them. The clipped pass keeps clip-space positions until the strip test.
// Both use two output packets, so the GS can consume one during the next draw.
#include <game/ovl/world_vu1.h>
#include <game/ovl/vu1_draw.h>

namespace rac1 {
namespace {

template <bool clipped> struct Shrub : draw::Pipeline {
    static constexpr unsigned end = clipped ? 0x24d : 0x16c;
    static constexpr int class_start = 0x11, tags = 0x25, textures = 0x37, vertices = 0x53, instances = 0x63;
    static constexpr int positions = 6, attributes = 8, cursor = 9, mesh = 11, count = 12, record = 13;
    static constexpr int buffer = 17, translation = 21, limits = 29, bias = 30, tag = 31;

    VUN_INLINE void setup(int n) {
        // Store packet addresses as floats in alternating lanes. The bias makes
        // their low halves usable as addresses after adding a vertex slot.
        if (n < 3) load(tag - n, n);
        if (n == 3) set(mesh, 120);
        if (n == 4 || n == 7) set(1, n == 4 ? 856 : 520);
        if (n == 5 || n == 6) v[buffer].s[2 * (n - 5)] = i[1];
        if (n == 8 || n == 9) v[buffer].s[1 + 2 * (n - 8)] = i[1];
        if (clipped && n >= 10 && n < 13) load(22 + n - 10, n - 7);
        if (n == 12) unpack(buffer, buffer);
        if (n == 15) stop();
        if (n == 16) add(buffer, buffer, lane(bias, 1));
    }

    VUN_INLINE void select_class(int pc) {
        const bool first = pc < 0x15;
        const int n = pc - (first ? class_start : 0x15);
        if (n == 0) {
            set(1, 122);
            sub(buffer, 0, lane(buffer, 0), 5);
        }
        if (n == 1) {
            set(mesh, i[1] - i[mesh]);
            add(28, 0, lane(bias, 1));
        }
        if (first && n == 2) jump(0x18);
        if (n == (first ? 3 : 2)) set(record, first ? 379 : 238);
    }

    VUN_INLINE void header(int n) {
        if (!n) word(1, 1, i[record]);
        if (n == 1) {
            set(cursor, i[mesh] + 1);
            sub(buffer, buffer, lane(buffer, 1), 5);
        }
        if (n == 2) read(5, i[mesh], 1);
        if (n == 3) read(15, i[mesh]);
        if (n == 4) next(1, cursor);
        if (n == 5) add(buffer, buffer, lane(bias, 0), 5);
        if (n == 7) set(15, i[15] - 1);
        if (n == 8) index(4, 1);
        if (n == 9 || n == 11) index(n == 9 ? 2 : 3, buffer, n == 11);
        if (n == 10 && test(15)) jump(tags);
        if (n == 12) add(28, 28, lane(tag, 2), 2);
    }

    // Duplicate each strip tag at its explicit slot in both packet templates.
    // Read one ahead, then back up to the start of the texture records.
    VUN_INLINE void strip_tags(int n) {
        if (n >= 16) {
            if (n == 16) set(cursor, i[cursor] - 1);
            else read(5, i[mesh]);
            return;
        }
        const int bank = n / 8;
        const int phase = n % 8;
        if (!phase) next(2 - bank, cursor);
        if (phase == 1 || phase == 2) set(phase == 1 ? 1 : 14, i[4] + i[phase + 1]);
        if (phase == 3) set(5, i[5] - 1);
        if (phase == 4) index(4, 2 - bank);
        if (phase == 5 || phase == 7) store(i[phase == 5 ? 1 : 14], 1 + bank);
        if (phase == 6 && (test(5) != 0) == (bank != 0)) jump(bank ? tags : textures - 2);
    }

    VUN_INLINE void texture(int n) {
        const int first = clipped ? 18 : 1;
        if (n < 4) next(first + n, cursor);
        if (n == 4) index(4, first);
        if (n == 5) set(5, i[5] - 1);
        if (n < 8) return;
        if (n == 19) {
            if (test(5)) jump(textures);
            return;
        }
        const int part = (n - 8 - (n == 20)) % 6;
        if (!part) set(1, i[4] + i[n < 14 ? 2 : 3]);
        else store(i[1] + part - 1, part == 1 ? tag : first + part - 2);
    }

    VUN_INLINE void vertex_arrays(int n) {
        if (n == 0) read(count, i[mesh], 2);
        if (n == 1) read(positions, i[mesh], 3);
        if (n == 2 || n == 3) set(n == 2 ? 15 : 5, 1);
        if (n == 4) set(5, i[5] + i[count]);
        if (n == 5) set(positions, i[positions] + i[mesh]);
        if (n == 6) set(attributes, i[positions] + i[count]);
    }

    // Convert two vertices at a time in place. Keep the integer colour
    // reference and end marker in W of the second array.
    VUN_INLINE void convert(int n) {
        const int pos = clipped ? 18 : 8, uv = clipped ? 19 : 12;
        if (n == 0 || n == 2) load(n ? pos : 1, i[positions] + n / 2);
        if (n == 1 || n == 4) load(n == 1 ? 5 : uv, i[attributes] + (n == 4), xyz);
        if (n == 3) set(5, i[5] - 2);
        if (n == 4 || n == 7) unpack(n == 4 ? 1 : pos, n == 4 ? 1 : pos);
        if (n == 5 || n == 8) unpack(n == 5 ? 5 : uv, n == 5 ? 5 : uv, 1.0f / 4096.0f, xyz);
        if (n == 8 || n == 11) append(positions, n == 8 ? 1 : pos);
        if (n == 10 || n == 13) append(attributes, n == 10 ? 5 : uv, xyz);
        if (n == 9 && !test(5)) jump(instances - 2);
        if (n == 12 && test(5) != test(15)) jump(vertices);
        if (n == 14) stop();
    }

    // With clipping enabled, save the homogeneous coordinates and 1/W in
    // the packet first. The strip pass needs the last three clip-space points.
    VUN_INLINE void pairs(int n) {
        if (n < 10) {
            const bool second = n >= 5;
            const int pos = second ? 1 : 14, uv = second ? 5 : 15;
            const int phase = n % 5;
            if (!phase) mul(acc, translation, one());
            if (phase == 1) add(second ? 7 : 16, pos, vec(buffer));
            if (phase >= 2) madd(phase == 4 ? (second ? 1 : 6) : acc, 16 + phase, lane(pos, phase - 2));
            if (phase == 2) index(second ? 1 : 4, uv);
            if (n == 1 || n == 5) next(second ? 14 : 1, positions);
            if (n == 3) next(5, attributes);
            if (n == 8) reciprocal(6);
            if (n == 9) index(7, 16);
            return;
        }
        if (n == 10 || n == 12) set(n == 10 ? 4 : 1, i[n == 10 ? 4 : 1] & i[10]);
        if (n == 15) index(2, 7);
        if (n == 16) reciprocal(1);
        if (n == 24) next(15, attributes);
        const bool second = n >= 21;
        const int addr = second ? 1 : 4, dest = second ? 2 : 7, uv = second ? 5 : 15;
        if (n == 11 || n == 21) set(addr, i[addr] + i[record]);
        if (n == 13 || n == 22) load(4, i[addr], xyz);
        if (n == 14 || n == 23) set(3, i[3] - 1);
        if (n == 16 || n == 24) project(uv, uv, 4);
        if (n == 17 || n == 26) store(i[dest] + 1, 4);
        if (n == 18 || n == 25) store(i[dest] + 2, second ? 1 : 6);
        if ((n == 19 || n == 27) && (test(3) != 0) == second) jump(second ? 0x7b : 0x98);
        if (n == 20 || n == 28) store(i[dest], uv);
    }

    VUN_INLINE void strip(int n) {
        if (!n) {
            index(2, buffer);
            pack(2, 2, 16, w);
        }
        if (n == 1) set(cursor, i[mesh] + 1);
        if (n == 2) read(5, i[mesh], 1);
        if (n == 3) set(1, i[10] + 1);
        if (n == 4) next(8, cursor);
        if (n == 5) index(4, 2);
        if (n == 6) set(4, i[4] | i[1]);
        if (n == 7) v[3].s[3] = i[4];
        if (n == 8 || n == 9) index(n == 8 ? 4 : 3, 8, n == 8 ? 3 : 0);
        if (n == 10) set(5, i[5] - 1);
        if (n == 11) set(7, -3);
        if (n == 12) set(6, i[4] + i[2]);
        if (n == 13 || n == 14) load(n == 13 ? 16 : 15, i[6] + (n == 13 ? 3 : 1));
        if (n == 15) set(3, i[3] & i[10]);
        if (n == 16) flags.clipflag = 0;
        if (n == 17) set(6, i[6] + 1);
    }

    VUN_INLINE void viewport(int n) {
        if (n == 0) mul(acc, 2, vec(22), xyz);
        if (n == 1) madd(2, 23, one(), xyz);
    }

    VUN_INLINE void triangle(int n) {
        if (n < 3) v[27 - n] = n == 2 ? v[16] : v[26 - n];
        if (n == 0) mul(2, 16, lane(15, 2), xyz);
        if (n == 1) clip(16);
        if (n == 2) mul(15, 15, lane(15, 2), xy);
        if (n == 3) set(3, i[3] - 1);
        if (n == 4) v[14].u[3] = v[2].u[3];
        viewport(n - 4);
        if (n == 5) i[1] = (this->flags.clip_visible & ((1u << 18) - 1)) != 0;
        if (n == 6) store(i[6], 15);
        if (n == 7) set(6, i[6] + 3);
        if (n == 8 && test(1)) jump(0xc4);
        if (n == 9) {
            set(7, i[7] + 1);
            pack(14, 2, 16, xyz);
        }
        if (n == 10 || n == 11) load(n == 10 ? 15 : 16, i[6] + (n == 10 ? 0 : 2));
        if (n == 12 && test(3)) jump(0xaa);
        if (n == 13) store(i[6] - 1, 14);
        if (n == 14 && test(5)) jump(0xa0);
        if (n == 15) next(8, cursor);
    }

    VUN_INLINE void submit(int n) {
        if (n == 0) index(15, buffer, 1);
        if (n == 1) rotate(buffer, buffer);
        if (n == 2) index(9, 28, 0);
        if (n == 3) set(14, i[14] - 1);
        if (n == 4) set(record, i[record] + 28);
        if (n == 5) set(15, i[15] + i[9]);
        if (n == 6) {
            if (test(14)) jump(0x6a);
            add(28, 0, lane(28, 1), 1);
        }
        if (n == 7) kick(i[15]);
        if (n == 8) stop();
    }

    // Reject the first two points and any triangle wholly beyond a plane.
    // The test uses three successive six-bit groups in the delayed clip flags.
    VUN_INLINE void reject(int n) {
        if (!n) v[14].u[3] = v[3].u[3];
        if (n == 1 && test(7) < 0) jump(0xb4);
        if (n >= 2 && n <= 16) {
            const int phase = (n - 2) % 3;
            const int bit = (n - 2) / 3;
            if (phase == 0) {
                const uint32_t mask = (1u | (1u << 6) | (1u << 12)) << (bit == 0 ? 5 : 4 - bit);
                i[1] = (this->flags.clip_visible & mask) == mask;
            }
            if (phase == 2 && test(1)) jump(0xb4);
        }
    }

    VUN_INLINE void scratch(int n) {
        if (n == 0) sub(1, 0, lane(buffer, 0), 1);
        if (n == 1) sub(1, 1, lane(buffer, 1), 1);
        if (n == 2) add(1, 1, lane(bias, 0), 1);
    }

    // Preserve the strip cursor, then gather the triangle in reverse order.
    // Undo perspective correction so that interpolation is linear along each edge.
    VUN_INLINE void gather(int n) {
        scratch(n);
        if (n == 3) index(15, 1, 0);
        if (n >= 4 && n < 9) {
            const int src = n < 6 ? n - 2 : n == 6 ? cursor : n == 7 ? 5 : 7;
            word(i[15] + (n == 8), (n - 4) % 4, i[src]);
        }
        if (n == 9) set(15, i[15] + 4);
        if (n < 10) return;
        const int vertex = (n - 10) / 7, phase = (n - 10) % 7;
        const int from = i[6] - 3 * (vertex + 1), to = i[15] + 3 * vertex;
        if (!phase) load(5, from);
        if (phase == 1) divide(0, 3, 5, 2);
        if (phase == 2) load(1, from + 1);
        if (phase == 3) {
            store(to, 25 + vertex);
            unpack(1, 1);
        }
        if (phase == 4) wait_q();
        if (phase == 5) {
            store(to + 2, 1);
            project(5, 5);
        }
        if (phase == 6) store(to + 1, 5);
    }

    // Sutherland-Hodgman in homogeneous space. Each pass swaps the two
    // polygon buffers. Test near, left, right, bottom and top in that order.
    static constexpr int restore = 0x218, entering = 0x226, leaving = 0x238, inside = 0x247;
    VUN_INLINE void polygon(int pc) {
        const int plane = (pc >= 0x127) + (pc >= 0x155) + (pc >= 0x184) + (pc >= 0x1b2);
        const int axis = plane ? (plane - 1) / 2 : 2;
        const bool positive = plane && plane % 2 == 0;
        const int start = 0xfe + 46 * plane + (plane >= 3);
        const int advance = start + 27 + positive;
        const int n = pc - start;
        if (n < 0) {
            // Previous vertex starts at the end of the polygon. Positions,
            // texture coordinates and colours occupy three qwords per vertex.
            if (n == -5) set(4, i[7] - 1);
            if (n == -4) set(3, i[4] * 2);
            if (n == -3) set(3, i[3] + i[4]);
            if (n == -2) set(3, i[3] + i[15]);
            if (n == -1) set(4, i[15]);
            return;
        }
        if (n == 0) set(2, advance);
        if (n == 1 || n == 2) load(n == 1 ? 1 : 5, i[2 + n]);
        if (n >= 3 && n <= 6) load(15 + n, i[n < 5 ? 3 : 4] + (n % 2 ? 1 : 2));
        if (n == 6) clip(1);

        // Distance of the old point from the plane divided by the change
        // along the edge. For the positive planes W changes sign first.
        const int mask = 1 << axis;
        if (n == 7) sub(6, 5, vec(1), positive ? mask : mask | w);
        if (positive && n == 8) sub(6, 1, vec(5), w);
        const int phase = n - positive;
        if (phase == 8) add(6, 6, lane(6, axis), w);
        if (phase == 9) {
            if (positive) add(6, 0, lane(1, 3), mask);
            else sub(6, 0, lane(1, 3), mask);
        }
        if (phase == 10) sub(6, 6, lane(1, axis), mask);
        if (phase == 11) {
            divide(6, axis, 6, 3);
            clip(5);
        }
        const unsigned side = 1u << (2 * axis + !positive);
        if (phase == 15 || phase == 18 || phase == 21) {
            const unsigned flags = side * (phase == 15 ? 65 : phase == 18 ? 64 : 1);
            i[1] = (this->flags.clip_visible & flags) == flags;
        }
        if (phase == 17 && test(1)) jump(advance);
        if (phase == 20 && test(1)) jump(entering);
        if (phase == 23 && test(1)) jump(leaving);
        if (phase == 25) jump(inside);

        const int tail = pc - advance;
        if (tail == 0) set(7, i[7] - 1);
        if (tail == 1) set(3, i[4]);
        if (tail == 2) set(4, i[4] + 3);
        if (tail == 3 && test(7)) jump(start);
        if (tail == 5) set(8, i[15]);
        if (tail == 6) set(15, i[5]);
        if (tail == 7) set(5, i[8]);
        if (tail == 8) set(7, i[9]);
        if (tail == 9) set(9, 0);
        if (tail == 10) set(2, i[7] - 3);
        if (tail == 12 && test(2) < 0) jump(restore);
    }

    static constexpr int point(int part, bool current) {
        if (part == 0) return current ? 5 : 1;
        return (current ? 19 : 17) + part;
    }
    VUN_INLINE void intersect(int pc) {
        const bool keep = pc < leaving || pc >= inside;
        const int n = pc - (pc < leaving ? entering : pc < inside ? leaving : inside);
        if (pc < inside && n < 12) {
            const int a = point(n / 4, false), b = point(n / 4, true);
            switch (n % 4) {
                case 0:
                    sub(6, b, vec(a));
                    break;
                case 1:
                    mul(acc, 6, vun::vq(quotient()));
                    break;
                case 2:
                    madd(6, a, one());
                    break;
                case 3:
                    append(8, 6);
                    break;
            }
            return;
        }
        const int part = n - (pc < inside ? 12 : 0);
        if (keep && part < 3) append(8, point(part, true));
        if (part == (keep ? 3 : 0)) set(9, i[9] + (pc < leaving ? 2 : 1));
        if (part == (keep ? 4 : 1)) jump(i[2] & 0x7ff);
    }

    // Find the texture record that precedes the clipped strip and resend
    // it with a new vertex count, followed by the projected polygon.
    VUN_INLINE void packet(int pc) {
        scratch(pc - 0x1e1);
        if (pc == 0x1e7) index(2, 1, 0);
        if (pc == 0x1e8) set(8, i[2] + 76);
        if (pc == 0x1e9 || pc == 0x1fe) set(3, i[8]);
        if (pc == 0x1ea) append(8, 24);
        if (pc == 0x1eb) kick(i[3]);
        if (pc == 0x1ec || pc == 0x1ed) read(pc == 0x1ec ? 5 : 3, i[mesh], pc == 0x1ec);
        if (pc == 0x1ee) set(cursor, i[mesh] + 1);
        if (pc == 0x1ef) set(cursor, i[cursor] + i[5]);
        if (pc == 0x1f0) load(18, i[cursor]);
        if (pc == 0x1f1 || pc == 0x1f2) index(pc == 0x1f1 ? 4 : 2, pc == 0x1f1 ? 8 : 18);
        if (pc == 0x1f3) set(4, i[4] - i[2]);
        if (pc == 0x1f4) set(3, i[3] - 1);
        if (pc == 0x1f5 && test(4) < 0) jump(0x1f9);
        if (pc == 0x1f7 && test(3)) jump(0x1f0);
        if (pc == 0x1f8 || pc == 0x1f9) set(cursor, i[cursor] + (pc == 0x1f8 ? 4 : -4));
        if (pc >= 0x1fa && pc <= 0x1fd) next(18 + pc - 0x1fa, cursor);
        if (pc == 0x1ff) append(8, tag);
        if (pc >= 0x200 && pc < 0x204) append(8, 18 + pc - 0x200);
        if (pc == 0x204)
            for (int l = 1; l < 4; ++l) v[1].u[l] = v[24].u[l];
        if (pc == 0x205) index(2, 24, 0);
        if (pc == 0x206) set(2, i[2] + i[7]);
        if (pc == 0x207) v[1].s[0] = i[2];
        if (pc == 0x208) append(8, 1);
    }

    VUN_INLINE void clipped_vertex(int n) {
        if (n < 3) next(point(n, false), 15);
        if (n == 3) reciprocal(1);
        if (n == 4) wait_q();
        if (n == 5 || n == 6) project(n == 5 ? 18 : 2, n == 5 ? 18 : 1);
        viewport(n - 7);
        if (n == 9) {
            set(7, i[7] - 1);
            pack(2, 2, 16, xyz);
        }
        if (n == 10) pack(4, 19, 1, xyz);
        if (n == 10 || n == 11 || n == 13) append(8, n == 10 ? 18 : n == 11 ? 4 : 2);
        if (n == 12 && test(7)) jump(0x209);
        if (n == 14) kick(i[3]);
    }

    VUN_INLINE void resume(int n) {
        scratch(n);
        if (n == 3) index(15, 1, 0);
        if (n >= 4 && n <= 7) read(n < 6 ? n - 2 : n == 6 ? cursor : 5, i[15], n - 4);
        if (n == 6 || n == 7 || n == 9) clip(n == 6 ? 27 : n == 7 ? 26 : 25);
        if (n == 8) jump(0xb4);
        if (n == 9) read(7, i[15] + 1);
        if (n == 12) jump(i[2] & 0x7ff);
    }

    template <int pc> VUN_INLINE void clipped_instances() {
        if constexpr (pc < 0x7b) {
            instance(pc);
            if constexpr (pc == 0x76) set(3, i[count]);
            if constexpr (pc == 0x78 || pc == 0x79) next(pc == 0x78 ? 14 : 15, pc == 0x78 ? positions : attributes);
        } else if constexpr (pc < 0x98) pairs(pc - 0x7b);
        else if constexpr (pc < 0xaa) strip(pc - 0x98);
        else if constexpr (pc < 0xba) triangle(pc - 0xaa);
        else if constexpr (pc < 0xc4) submit(pc - 0xba);
        else if constexpr (pc < 0xd6) reject(pc - 0xc4);
        else if constexpr (pc < 0xf5) gather(pc - 0xd6);
        else if constexpr (pc < 0xf9) {
            if constexpr (pc == 0xf5) set(7, 3);
            if constexpr (pc == 0xf6) set(9, 0);
            if constexpr (pc == 0xf7) set(8, i[15] + 36);
            if constexpr (pc == 0xf8) set(5, i[8]);
        } else if constexpr (pc < 0x1e1) polygon(pc);
        else if constexpr (pc < 0x209) packet(pc);
        else if constexpr (pc < restore) clipped_vertex(pc - 0x209);
        else if constexpr (pc < entering) resume(pc - restore);
        else intersect(pc);
    }

    template <int pc> VUN_INLINE void stage() {
        if constexpr (pc < class_start) setup(pc);
        else if constexpr (pc < 0x18) select_class(pc);
        else if constexpr (pc < tags) header(pc - 0x18);
        else if constexpr (pc < textures) strip_tags(pc - tags);
        else if constexpr (pc < 0x4c) texture(pc - textures);
        else if constexpr (pc < vertices) vertex_arrays(pc - 0x4c);
        else if constexpr (pc < instances) convert(pc - vertices);
        else if constexpr (clipped) clipped_instances<pc>();
        else regular_instances<pc>();
    }

    // Two alternating banks overlap loading the next point, projecting its
    // predecessor and storing a third vertex. Each slot contains STQ, RGBA and XYZF.
    struct Bank {
        int point, screen, colour, st, projected, slot, palette, destination;
        constexpr explicit Bank(bool second)
            : point(second ? 8 : 1), screen(point + 1), colour(point + 3), st(point + 4), projected(point + 5), slot(point + 6),
              palette(second ? 4 : 1), destination(palette + 1) {}
    };

    VUN_INLINE void transform(int n, Bank b) {
        if (n == 0) add(b.slot, b.point, vec(buffer));
        if (n == 1) mul(acc, translation, one());
        if (n >= 2 && n <= 4) madd(n == 4 ? b.point : acc, 18 + n - 2, lane(b.point, n - 2));
    }

    VUN_INLINE void fog(int dst, bool ceiling) {
        auto& f = v[dst].u[3];
        f = ceiling ? vun::fmin_u(f, v[limits].u[1]) : vun::fmax_u(f, v[limits].u[0]);
    }

    VUN_INLINE void instance(int pc) {
        if (pc == instances) read(record, 1, 1);
        if (pc == 0x64) set(1, 617);
        if (pc == (clipped ? 0x6b : 0x65)) read(positions, i[mesh], 3);
        const int change = pc - (clipped ? 0x66 : 0x67);
        if (change == 0) set(record, i[1] - i[record]);
        if (change == 1) word(1, 1, i[record]);
        if (change == 2) read(14, i[record]);
        if (pc == (clipped ? 0x69 : 0x6f)) set(record, i[record] + 5);
        const int matrix = i[record] + (clipped ? -4 : 1);
        if (pc == 0x6a) load(translation, matrix + 3);
        const int axis = pc - (clipped ? 0x6c : 0x6b);
        if (axis >= 0 && axis < 3) load(18 + axis, matrix + axis);
        if (pc == (clipped ? 0x6f : 0x6e)) load(clipped ? 4 : 22, matrix + 4, w);
        if (pc == 0x70) set(positions, i[positions] + i[mesh]);
        if (pc == 0x71 || (clipped && pc == 0x74)) set(10, 0x7fff);
        if (pc == 0x72) set(attributes, i[positions] + i[count]);

        const int depth = clipped ? 2 : 9;
        if (pc == 0x6e) mul(acc, translation, lane(bias, 2), w);
        if (pc == 0x6f) madd(depth, bias, one(), w);
        if (pc == 0x73 || pc == (clipped ? 0x77 : 0x74)) {
            fog(depth, pc != 0x73);
            if (!clipped) v[pc == 0x73 ? 4 : 11].u[3] = v[22].u[3];
        }
    }

    VUN_INLINE void prime(int pc) {
        if (pc < 0x75) return instance(pc);
        const Bank a(false), b(true);
        if (pc == 0x75 || pc == 0x76) next(pc == 0x75 ? a.point : a.st, pc == 0x75 ? positions : attributes);
        if (pc == 0x77 || pc == 0x78) pack(pc == 0x77 ? a.screen : b.screen, b.screen, 16, w);
        if (pc == 0x78 || pc == 0x79) next(pc == 0x78 ? b.point : b.st, pc == 0x78 ? positions : attributes);
        if (pc >= 0x79 && pc < 0x83) transform((pc - 0x79) % 5, Bank(pc >= 0x7e));
        if (pc == 0x81) reciprocal(a.point);
        if (pc == 0x83) index(a.palette, a.st);
        if (pc == 0x88 || pc == 0x89) project(pc == 0x88 ? a.screen : a.projected, pc == 0x88 ? a.point : a.st);
        if (pc >= 0x8a) fetch(pc - 0x8a, a, b);
        if (pc == 0x90) index(b.palette, b.st);
        if (pc >= 0x90) transform(pc - 0x90, a);
        if (pc >= 0x91) colour(pc - 0x91, a);
        if (pc == 0x95 || pc == 0x96) project(pc == 0x95 ? b.screen : b.projected, pc == 0x95 ? b.point : b.st);
    }

    VUN_INLINE void fetch(int n, Bank input, Bank prior) {
        if (n == 0) next(input.point, positions);
        if (n == 1) reciprocal(prior.point);
        if (n == 2) next(input.st, attributes);
        if (n == 3) index(input.destination, input.slot);
    }

    VUN_INLINE void colour(int n, Bank b, int offset = 0) {
        if (n == 0) set(7, i[b.palette] & i[10]);
        if (n == 1) set(7, i[7] + i[record]);
        if (n == 2) load(b.colour, i[7] + offset, xyz);
    }

    VUN_INLINE void emit(int part, Bank b) {
        const int src = part == 0 ? b.projected : part == 1 ? b.colour : b.screen;
        store(i[b.destination] + part, src);
    }

    VUN_INLINE void perspective(int n, Bank b) {
        if (n == 0) project(b.screen, b.point);
        if (n == 1) project(b.projected, b.st);
    }

    // Fill the pipeline. At the end marker (the palette index's sign bit),
    // switch to the tail that consumes this bank last.
    static constexpr int even_tail = 0xf9, odd_tail = 0x132;
    VUN_INLINE void fill(int pc) {
        const bool second = pc >= 0xbb;
        if (pc == 0x97 || pc == 0xbb) return set(10, 0x7fff);
        const int k = pc - (second ? 0xbc : 0x98);
        const int stage = k < 11 ? 0 : k < (second ? 23 : 22) ? 1 : 2;
        const int n = k - 11 * stage - (second && stage == 2);
        const Bank input(second == (stage == 1)), prior(second != (stage == 1));
        fetch(n, input, prior);
        const int phase = n - (second && stage == 1 && n >= 4 ? 1 : 0);
        if (phase == 4) pack(prior.screen, prior.screen, 16, xyz);
        if (phase == 4 || phase == 5) emit(phase - 4, prior);
        transform(phase - 5, input);
        if (phase == 6 || phase == 7) colour(phase - 6, input);
        if (phase == (stage == 1 ? 8 : 9)) emit(2, prior);
        if (phase == 8 && stage == 2 && test(prior.palette) < 0) jump(second ? even_tail : odd_tail);
        if (phase == 8 + stage) colour(2, input);
        if (phase == (stage == 2 ? 12 : 10)) index(prior.palette, prior.st);
        if (phase == 11 && stage == 2) jump(second ? 0xec : 0xe0);
        perspective(phase - (stage == 2 ? 11 : 10), prior);
        // The UV projection shares a cycle with the following point fetch.
        if (n == 0 && stage) perspective(1, input);
    }

    VUN_INLINE void stream(int pc) {
        const bool second = pc >= 0xec;
        const Bank input(second), prior(!second);
        const int n = pc - (second ? 0xec : 0xe0);
        fetch(n, input, prior);
        if (n == 3) pack(prior.screen, prior.screen, 16, xyz);
        transform(n - 4, input);
        if (n == 4) colour(0, input);
        if (n == 5 || n == 6 || n == 9) emit(n == 9 ? 2 : n - 5, prior);
        if (n == 7) index(prior.palette, prior.st);
        if (n == 8 && test(prior.palette) < 0) jump(second ? odd_tail : even_tail);
        if (n == 10) colour(1, input);
        if (n == 11 + second) colour(2, input);
        if (n == 11 && second) jump(0xe0);
        perspective(n - 9, prior);
    }

    // While finishing the last three vertices, read the next instance's
    // transform. The palette still belongs to the old instance for two reads.
    VUN_INLINE void tail(int pc) {
        const bool odd = pc >= odd_tail;
        const int n = pc - (odd ? odd_tail : even_tail);
        const Bank input(!odd), prior(odd);
        if (n < 13) {
            if (!n) read(positions, i[mesh], 3);
            if (n == 1) rotate(buffer, buffer);
            perspective(n - 1, input);
            if (n == 2 || n == 3) colour(n - 1, prior);
            if (n >= 4 && n <= 8) load(18 + n - 4, i[record] + 20 + n, n == 8 ? w : all);
            if (n == 9) set(record, i[record] + 28);
            if (n == 10) index(input.palette, input.st);
            if (n == 11) set(positions, i[positions] + i[mesh]);
            if (n == 12) set(attributes, i[positions] + i[count]);
            return;
        }

        const int t = n - 13;
        if (t <= 10 + odd) {
            fetch(t, input, prior);
            if (t >= 4 && t <= 6) emit(t - 4, prior);
            const int phase = t - odd;
            if (phase == 3) pack(prior.screen, prior.screen, 16, xyz);
            transform(phase - 4, input);
            if (phase == 7) index(prior.palette, prior.st);
            if (phase >= 8) colour(phase - 8, input, -28);
            perspective(phase - 9, prior);
            return;
        }
        const int k = t - 11 - odd;
        if (k < 12) {
            fetch(k, prior, input);
            if (k == 3) pack(input.screen, input.screen, 16, xyz);
            transform(k - 4, prior);
            if (k == 4 || k == 7 || k == 10) colour((k - 4) / 3, prior, -28);
            if (k == 5 || k == 6 || k == 9) emit(k == 9 ? 2 : k - 5, input);
            if (k == 8) index(9, 28, 0);
            if (k == 9) mul(input.screen, translation, lane(bias, 2), w);
            perspective(k - 10, input);
            if (k == 11) index(input.palette, input.st);
            return;
        }

        const int phase = k - 12;
        fetch(phase, input, prior);
        if (phase == 2 + odd) add(input.screen, bias, lane(input.screen, 3), w);
        if (phase == 4 || phase == 7 || phase == 11) colour(phase == 11 ? 2 : (phase - 4) / 3, input);
        if (phase == 5) pack(prior.screen, prior.screen, 16, xyz);
        if (phase == 5 || phase == 6 || phase == 9) emit(phase == 9 ? 2 : phase - 5, prior);
        if (phase != 10) transform(phase - 6 - (phase > 10), input);
        if (phase == 8) set(14, i[14] - 1);
        if (phase == 10) index(15, buffer, 0);
        if (phase == 10 || phase == 13) fog(input.screen, phase == 13);
        if (phase == 12) index(prior.palette, prior.st);
        if (phase == 12 || phase == 14) perspective((phase - 12) / 2, prior);
        if (phase == 14 || phase == 15) v[phase == 14 ? 4 : 11].u[3] = v[22].u[3];
        if (phase == 15) add(28, 0, lane(28, 1), 1);
        if (phase == 16) set(15, i[15] + i[9]);
        if (phase == 17 || phase == 18) pack(phase == 17 ? prior.screen : input.screen, input.screen, 16, w);
        if (phase == 17 && test(14)) jump(odd ? 0x97 : 0xbb);
        if (phase == 18) kick(i[15]);
        if (phase == 19) stop();
    }

    static constexpr bool clip_history(int) { return clipped; }
    static constexpr auto boundaries() {
        // Class unpack, instance transform, strip loop and polygon edges.
        if constexpr (!clipped)
            return std::array{0,        class_start, 0x15,     0x18,          0x24,          tags,      tags + 8,  textures - 2,
                              textures, 0x4c,        vertices, vertices + 11, instances - 2, instances, 0x97,      0xb8,
                              0xbb,     0xdd,        0xe0,     0xea,          0xec,          0xf6,      even_tail, 0x130,
                              odd_tail, 0x16a,       int(end)};
        else
            return std::array{
                0,        class_start,   0x15,          0x18,      0x24,    tags,   tags + 8, textures - 2, textures, 0x4c,
                vertices, vertices + 11, instances - 2, instances, 0x6a,    0x7b,   0x90,     0x98,         0xa0,     0xaa,
                0xb4,     0xb8,          0xba,          0xc2,      0xc4,    0xc7,   0xca,     0xcd,         0xd0,     0xd3,
                0xd6,     0xfe,          0x111,         0x114,     0x117,   0x119,  0x11e,    0x127,        0x12c,    0x13f,
                0x142,    0x145,         0x147,         0x14c,     0x155,   0x15a,  0x16e,    0x171,        0x174,    0x176,
                0x17b,    0x184,         0x189,         0x19c,     0x19f,   0x1a2,  0x1a4,    0x1a9,        0x1b2,    0x1b7,
                0x1cb,    0x1ce,         0x1d1,         0x1d3,     0x1d8,   0x1e1,  0x1f0,    0x1f7,        0x1f9,    0x209,
                0x217,    restore,       0x222,         entering,  leaving, inside, int(end)};
    }

    template <int pc> VUN_INLINE void regular_instances() {
        if constexpr (pc < 0x97) prime(pc);
        else if constexpr (pc < 0xe0) fill(pc);
        else if constexpr (pc < even_tail) stream(pc);
        else tail(pc);
    }
};
} // namespace

bool world_shrub_a_step(VUState& s, VuPipe& p) {
    return draw::step<Shrub<false>>(s, p);
}

bool world_shrub_b_step(VUState& s, VuPipe& p) {
    return draw::step<Shrub<true>>(s, p);
}

bool world_shrub_a_fast(VUState& s, VuPipe& p) {
    return draw::batch<Shrub<false>>(s, p);
}
bool world_shrub_b_fast(VUState& s, VuPipe& p) {
    return draw::batch<Shrub<true>>(s, p);
}

} // namespace rac1
