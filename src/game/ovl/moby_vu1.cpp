// Moby drawing. The mesh contains a position, colour and ST stream plus
// signed indices. A negative index addresses the other half of the source
// bank. A zero consumes the next material and replaces the index in place.
#include <game/ovl/moby_vu1.h>
#include <game/ovl/vu1_draw.h>

namespace rac1 {
namespace {

struct Moby : draw::Pipeline {
    static constexpr int origin = 356, output = 6, room = 7, indices = 8, count = 9;
    static constexpr int pool = 11, replacement = 12, base = 13;
    static constexpr int buffers = 27, tag = 23, tag_ptr = 29;
    static constexpr int positions = 355, colours = 452, texcoords = 549, offset = 128;
    static constexpr int start = 0x1a, direct = 0x22d;
    static constexpr int loop = 0x54, rollover = 0x9c, submit = 0xb6, changes = 0xc0;
    static constexpr int refill = 0x15d, guard = 0x19d;
    static constexpr int direct_loop = 0x266, direct_roll = 0x299, direct_changes = 0x2b3;
    static constexpr int direct_refill = 0x32f, polygon = 0x36b;
    static constexpr bool clip_history(int pc) { return pc < direct || pc >= polygon; }
    static constexpr bool status_history(int pc) { return pc < direct || pc >= polygon; }
    static constexpr unsigned end = 0x508;

    struct Vertex {
        int bank, point, colour, st, clip, index;
        constexpr explicit Vertex(int k)
            : bank(k & 3), point(1 + bank), colour(5 + bank), st(9 + bank), clip(13 + bank), index(2 + bank) {}
    };
    VUN_INLINE void entry(int pc) {
        if (pc == 0) jump(0x14);
        if (pc >= 2 && pc < 8 && !(pc % 2)) stop();
        if (pc >= 8 && pc < 16) {
            if (!(pc % 2)) jump(pc < 12 ? start : direct);
            else if (pc & 2) i[base] = s.xtop & 0x3ff;
            else set(base, origin);
        }
        if (pc == 16 || pc == 18 || pc == 24) stop();
        if (pc == 20 || pc == 23) set(1, 2 * origin + (pc == 23 ? offset : 0));
        if (pc == 21 || pc == 22) v[buffers].s[(pc - 21) * 2] = i[1];
        if (pc == 24 || pc == 25) v[buffers].s[(pc - 24) * 2 + 1] = i[1];
    }
    VUN_INLINE void position(Vertex a, int ptr = 1, bool other = false) { load(a.point, i[ptr] + positions + other * offset); }
    VUN_INLINE void uv(Vertex a, int ptr = 1, bool other = false) { load(a.st, i[ptr] + texcoords + other * offset, xyz); }
    VUN_INLINE void colour(Vertex a, int ptr = 1, bool other = false) { load(a.colour, i[ptr] + colours + other * offset); }
    VUN_INLINE void decode_uv(Vertex a) { unpack(a.st, a.st, 1.f / 4096, xyz); }
    VUN_INLINE void camera(int r, int address) { load(r, i[base] + address); }
    VUN_INLINE void divide_w(Vertex a) { divide(tag, 0, a.point, 3); }
    VUN_INLINE void clip_point(Vertex a) { mul(a.clip, a.point, vec(21)); }
    VUN_INLINE void project_point(Vertex a) { project(a.point, a.point); }
    VUN_INLINE void project_uv(Vertex a) { project(a.st, a.st); }
    VUN_INLINE void screen(Vertex a, bool flat = false) { add(a.point, a.point, vec(22), flat ? xyz : all); }
    VUN_INLINE void adc(Vertex a) { add(a.point, a.point, lane(9, 3), w); }
    VUN_INLINE void limit(int r, bool high) {
        auto& z = v[r].u[3];
        z = high ? vun::fmin_u(z, v[11].u[3]) : vun::fmax_u(z, v[24].u[0]);
    }
    VUN_INLINE void fixed_depth(Vertex a) { mul(a.point, 30, one(), w); }
    VUN_INLINE void translation() { mul(acc, 20, one()); }
    VUN_INLINE void axis(Vertex a, int j, bool last = false) { madd(last ? a.point : acc, 17 + j, lane(a.point, j)); }
    VUN_INLINE void first_axis(Vertex a) { mul(acc, 17, lane(a.point, 0)); }
    VUN_INLINE void translated(Vertex a) { madd(a.point, 20, one()); }
    VUN_INLINE void transformed(Vertex a, int n) {
        if (!n) first_axis(a);
        if (n == 1 || n == 2) axis(a, n);
    }
    VUN_INLINE void stream_index(Vertex a, int ptr = 1) { set(ptr, i[a.index] + i[base]); }
    VUN_INLINE void load_index(Vertex a) { read(a.index, i[indices] - (a.bank >= 2), a.bank); }
    VUN_INLINE void restart(Vertex a, int pc) {
        if (!test(a.index)) jump(pc + 5);
        adc(a);
    }

    VUN_INLINE void header(int pc, bool flat) {
        const Vertex a(0), b(1), c(2);
        const int n = pc - (flat ? direct : start);
        const auto& stream = flat ? draw::parameters.direct : draw::parameters.indexed;
        if (n == 0) set(base, i[base] - origin);
        if (n == 1) set(indices, i[base] + 659);
        if (n == 2 || n == 3) read(9 + n, i[indices] - 2, n - 1);
        if (n == 4) read(2, i[indices] - 1);
        if (n == 5) set(room, 115);
        if (n == 6) set(pool, i[pool] + i[indices]);
        if (n == 7) set(pool, i[pool] - 2);
        if (n == 8) v[10].s[3] = i[pool];
        if (n == 9) s.i = stream.pool_bias;
        if (n == 10 || n == 11) read(n - 7, i[indices] - 1, n - 9);
        if (n == 12) {
            if (i[2]) jump(pc + 5);
            unpack(10, 10);
        }
        if (n == 13) set(1, i[2] + offset);
        if (n == 14) set(1, i[replacement]);
        if (n == 15) word(i[indices] - 1, 0, i[replacement]);
        if (n == 16) {
            read(replacement, i[pool], 3);
            add(10, 10, one(), w);
        }
        if (n == 17) set(1, i[1] + i[base]);
        if (n == 18) position(a);
        if (n == 19) {
            uv(a);
            add(10, 10, vun::vq(s.i), w);
        }
        if (n == 20) colour(a);
        if (n == 21) camera(20, 656);
        if (n >= 22 && n <= 24) camera(n - 5, n + 631);
        if (n == 22 || n == 30 || n == 37) {
            const int r = n == 22 ? 1 : n == 30 ? 2 : 3;
            unpack(r, r);
        }
        if (n == 23) decode_uv(a);
        if (n == 25) stream_index(b);
        if (n == 26) position(b, 1, true);
        if (n == 27) uv(b, 1, true);
        if (n == 28) camera(tag, 648);
        if (n == 29) colour(b, 1, true);
        if (n == 30) stream_index(c);
        if (n == 31) {
            position(c);
            decode_uv(b);
        }
        if (n == 32) divide_w(a);
        if (n == 33) uv(c);
        if (n == 34) camera(21, 650);
        if (n == 35) colour(c);
        if (n == 36) camera(22, 652);
        if (n == 37) word(976, 0, i[base]);
        if (n == 25 || n == 33) translation();
        if (n >= 26 && n <= 28) axis(a, n - 26, n == 28);
        if (n >= 34 && n <= 36) axis(b, n - 34, n == 36);
        if (n == 38) {
            clip_point(a);
            s.i = stream.first_tag;
        }
        if (n == 39) {
            camera(24, 647);
            project_point(a);
        }
        if (n == 40) {
            divide_w(b);
            project_uv(a);
        }
        if (n == 41) {
            index(output, buffers, 0);
            decode_uv(c);
        }
        if (n == 42) {
            add(9, 0, vun::vq(s.i), w);
            s.i = stream.second_tag;
        }
        if (n == 43) {
            camera(28, 649);
            screen(a, flat);
        }
        if (n == 44) read(10, i[indices] - 2);
        if (n == 45) v[tag_ptr].s[3] = i[output];
        if (n == 46) {
            append(output, tag);
            add(11, 0, vun::vq(s.i), w);
        }
        if (n == 47) read(5, i[indices] - 1, 3);
        if (n == 49) set(count, -1);
        if (n >= 44) prime(n - 44, flat);
    }
    VUN_INLINE void prime(int n, bool flat) {
        const Vertex a(0), b(1), c(2), d(3);
        if (flat) {
            if (n == 0) add(30, 20, lane(22, 3), w);
            if (n == 1) translation();
            if (n == 3 || n == 5 || n == 6) axis(c, n == 3 ? 2 : 6 - n, n == 6);
            if (n == 4 || n == 8) limit(30, n == 8);
            if (n == 9) fixed_depth(a);
            if (n == 10) project_uv(b);
        } else {
            if (n == 1) first_axis(c);
            if (n == 3) limit(a.point, false);
            if (n == 4 || n == 5) axis(c, n - 3);
            if (n == 6) project_uv(b);
            if (n == 7) clip_point(b);
            if (n == 9) translated(c);
        }
        const int t = n + flat;
        if (t == 8) {
            if (!i[5]) jump((flat ? direct_refill : refill) + (flat ? 3 * 15 : 3 * 16) + 6);
            project_point(b);
        }
        if (t == 9) stream_index(d);
        if (t == 10 && test(5) < 0) jump((flat ? direct_refill : refill) + (flat ? 3 * 15 : 3 * 16) + 2);
        if (t == 12) jump((flat ? direct_loop : loop) + 4);
        if (t == 13) position(d);
    }
    VUN_INLINE void winding(bool second) {
        if (!second) mul(acc, 29, lane(30, 1), 1);
        else write(0, vun::vsub(vec(acc), vun::vmul(vec(30), lane(29, 1))), 1);
    }
    VUN_INLINE void active(int pc) {
        const int t = pc - loop, k = t / 18, n = t % 18;
        const Vertex a(k), b(k + 1), c(k + 2), d(k + 3);
        if (!n) {
            if (test(d.index) <= 0) jump(refill + 16 * d.bank);
            project_point(b);
        }
        if (n == 1) {
            stream_index(d);
            translated(c);
        }
        if (n == 2) append(output, d.point);
        if (n == 3) position(d);
        if (n == 2 || n == 3) winding(n == 3);
        if (n == 4) {
            uv(d);
            screen(b);
        }
        if (n == 5) {
            colour(d);
            clip(a.clip);
        }
        if (n == 6) {
            divide_w(c);
            limit(a.point, true);
        }
        if (n == 7) {
            i[1] = flags.status_visible & 2;
            unpack(d.point, d.point);
        }
        if (n == 8) {
            if (test(a.index) <= 0) jump(changes + 39 * k);
            sub(29 + (k & 1), b.point, vec(a.point), xy);
        }
        if (n == 9) {
            set(count, i[count] + 1);
            limit(b.point, false);
        }
        if (n == 10) {
            if (test(10) != test(1)) jump(pc + 3);
            decode_uv(d);
        }
        if (n == 11 || n == 12) {
            const unsigned z = 1u << 5;
            const unsigned mask = n == 11 ? (1u << 18) - 1 : z | (z << 6) | (z << 12);
            i[1] = (flags.clip_visible & mask) != 0;
            if (n == 12) adc(a);
        }
        if (n == 13) load_index(a);
        if (n == 14 && test(1)) jump(guard + 36 * k);
        if (n == 11 || n == 13 || n == 14) transformed(d, n == 11 ? 0 : n - 12);
        if (n == 15) {
            append(output, a.st, xyz);
            project_uv(c);
        }
        if (n == 16) {
            if (k == 1) set(indices, i[indices] + 1);
            if (k == 2) set(room, i[room] - 12);
            if (k == 3 && test(room) >= 0) jump(loop);
            pack(a.point, a.point);
        }
        if (n == 17) {
            append(output, a.colour);
            clip_point(c);
        }
    }

    // When the packet fills, preserve the last two vertices so that a
    // triangle spanning a buffer boundary keeps the same winding.
    VUN_INLINE void rotate_packet(int n, bool flat) {
        if (n == 0) index(1, tag_ptr);
        if (n == 1) index(15, buffers, 0);
        if (n == 2 + flat) store(i[output], flat ? 14 : 4);
        if (n == 3 - flat) set(14, i[count] + 1);
        if (n == 4 || n == 5) set(14, i[14] + (1 << 14));
        if (n == 6) word(i[1], 0, i[14]);
        if (n == 7) index(1, buffers, 1);
        if (n == 8) rotate(buffers, buffers);
        if (n == 9) set(room, 109);
        if (n == 10) kick(i[15]);
        if (n == 11) v[tag_ptr].s[3] = i[1];
        if (n == 12) append(1, tag);
        if (n == 13 && !i[count]) jump((flat ? direct_roll : rollover) + 22);
        if (n >= 14 && n < 20) {
            const int k = (n - 14) % 3, r = k == 0 ? 31 : k == 1 ? 25 : 17;
            if (n < 17) load(r, i[output] + k - 5);
            else append(1, r);
        }
        if (n == 20) camera(17, 653);
        if (n == 21) set(count, 1);
        if (n == 22 || n == 23) append(1, n == 22 ? 12 : 8);
        if (n == 24) jump(flat ? direct_loop : loop);
        if (n == 25) set(output, i[1]);
    }
    VUN_INLINE void finish_packet(int n) {
        if (n == 0) set(count, i[count] + 1);
        if (n == 1) index(1, tag_ptr);
        if (n == 2) index(15, buffers, 0);
        if (n == 3 || n == 4) set(count, i[count] + (1 << 14));
        if (n == 5) word(i[1], 0, i[count]);
        if (n == 6) rotate(buffers, buffers);
        if (n == 7) kick(i[15]);
        if (n == 8) stop();
    }
    VUN_INLINE void switch_packet(int n, Vertex a, bool flat) {
        if (!n) word(i[1], 0, i[count]);
        if (n == 1 && i[a.bank == 3 ? 14 : room] >= 0)
            jump((flat ? direct_changes + 30 + 31 * (a.bank - 1) + 16 : changes + 39 * a.bank + 27) + (a.bank == 3));
        if (n == 2 || n == 3) set(count, i[count] + (1 << 14));
        if (n == 4) word(i[1], 0, i[count]);
        if (n == 5 || n == 6) index(n == 5 ? 1 : output, buffers, n - 5);
        if (n == 7) rotate(buffers, buffers);
        if (n == 8) set(room, (flat ? 110 : 114) + 3 * a.bank - 12 * (a.bank == 3));
        if (!flat && n == 9) set(room, i[room] - i[15]);
        if (n == 10 - flat) kick(i[1]);
    }
    VUN_INLINE void change(int pc) {
        const int k = (pc - changes) / 39 - (pc == refill - 1), n = pc - changes - 39 * k;
        const Vertex a(k), c(k + 2), d(k + 3);
        if (n == 0) restart(a, pc);
        if (n == 1) {
            load_index(a);
            decode_uv(d);
        }
        if (n >= 2 && n <= 7) transformed(d, (n - 2) % 3);
        if (n == 3) jump(loop + 18 * k + 15);
        if (n == 5) read(15, i[pool], 2);
        if (n == 6) index(1, tag_ptr);
        if (n == 7) next(31, pool);
        if (n == 8) {
            set(room, i[room] - i[15]);
            project_uv(c);
        }
        if (n == 9 && i[15] >= 0) jump(pc + 7);
        if (n == 10) set(room, i[room] - 2);
        if (n == 11) set(15, i[15] + 256);
        if (n == 12) set(room, i[room] - 256);
        if (n == 13 && i[10]) jump(pc + 3);
        if (n == 14) set(10, i[10] - 2);
        if (n == 15) set(10, 2);
        if (n == 16) {
            pack(31, 31, 1, 4);
            if (k == 3) set(14, i[room] + 12);
        }
        const int t = n - (k == 3);
        switch_packet(t - 16, a, false);
        if (t == 27) append(output, 24);
        if (t == 28) jump(pc + 3);
        if (t == 29) word(i[output] - 1, 0, i[15]);
        if (t == 30) next(31, pool);
        if (t == 31) set(15, i[15] - 1);
        if (t == 32) set(count, 0);
        if (t == 33 && i[15]) jump(pc - 3);
        if (t == 34) append(output, 31);
        if (t == 35) v[tag_ptr].s[3] = i[output];
        if (t == 36) append(output, tag);
        if (t == 37) jump(loop + k * 18 + 16);
        if (t == 38) append(output, a.st);
    }
    static constexpr int flat_row(int k) { return k == 0 ? 0x26c : k == 1 ? 0x279 : k == 2 ? 0x285 : 0x292; }
    VUN_INLINE void replenish(int pc, bool flat) {
        const int t = pc - (flat ? direct_refill : refill), k = t / (flat ? 15 : 16), n = t % (flat ? 15 : 16);
        const Vertex a(k), b(k + 1), c(k + 2);
        const int again = flat ? flat_row(b.bank) : loop + 18 * b.bank + 6;
        if (n == 0 && !i[a.index]) jump(pc + 6);
        if (n == 1) append(output, flat ? 14 : a.point);
        if (n == 2) position(a, 1, true);
        if (n == 3) uv(a, 1, true);
        if (n == 4) jump(again);
        if (n == 5) colour(a, 1, true);
        if (flat) {
            if (k == 1) {
                if (n == 0) axis(Vertex(0), 0, true);
                if (n == 1) project_point(c);
            } else {
                if (n == 4 || n == 6) screen(c, true);
                if (n == 5 || n == 12) fixed_depth(b);
            }
            if (n == 3 || n == 10) project_uv(c);
        } else {
            if (n == 1 || n == 3 || n == 11) winding(n != 1);
            if (n == 4 || n == 6) screen(c);
            if (n == 5 || n == 13) clip(b.clip);
            if (n == 6) word(i[indices] - (k > 0), k, i[replacement]);
        }
        const int j = n + flat;
        if (j == 7) set(14, i[replacement] + i[base]);
        if (j == 8) {
            index(1, 10);
            add(10, 10, one(), w);
        }
        if (j == 9) position(a, 14);
        if (j == 10) uv(a, 14);
        if (j == 11) colour(a, 14);
        if (j == 12 && i[replacement]) jump(again);
        if (j == 13) read(replacement, i[1], 3);
        if (j == 14) jump(submit);
    }
    VUN_INLINE void guard_band(int pc) {
        const int k = (pc - guard) / 36, n = (pc - guard) % 36;
        const Vertex a(k), b(k + 1), c(k + 2), d(k + 3);
        if (n < 3) {
            word(976, n + 1, i[2 + n]);
            mul(n == 0 ? 31 : n == 1 ? 25 : 17, Vertex(k + 2 + n).clip, vec(28));
        }
        if (n == 3) {
            word(977, 2, i[replacement]);
            adc(a);
        }
        if (n == 4 || n == 5 || n == 6) clip(n == 4 ? 31 : n == 5 ? 25 : 17);
        if (n == 5) word(977, 1, i[pool]);
        if (n == 6) camera(17, 653);
        if (n == 7) set(13, (1 << 6) - 1);
        if (n >= 8 && n <= 10) i[n == 8 ? 1 : n + 5] = flags.clip_visible & 0xfff;
        if (n >= 11 && n <= 13) set(1, i[1] & i[n == 13 ? 13 : n + 3]);
        if (n >= 12 && n <= 14) clip(Vertex(k + n - 10).clip);
        if (n == 14) read(base, 976);
        if (n == 15 && i[1]) jump(loop + 18 * k + 16);
        if (n >= 16 && n <= 18) i[n == 16 ? 1 : n == 17 ? 14 : 13] = flags.clip_visible & 0xfff;
        if (n == 19) set(11, k == 3 ? 12 : 0);
        if (n == 20) set(12, 111 + 3 * k - 12 * (k == 3));
        if (n >= 21 && n <= 23) {
            const int lane = ((k + 2) & 3) + n - 21;
            read(n - 19, i[indices] - 2 + lane / 4, lane % 4);
        }
        if (n >= 24 && n <= 26) store(979 + 5 * (n - 24), Vertex(k + n - 22).clip);
        if (n == 25) pack(18, a.point);
        if (n == 27) {
            store(991, a.colour);
            if (k % 2) add(12, 0, lane(0, 0), w);
            else mul(12, 0, lane(0, 0), w);
        }
        if (n == 28) store(992, a.st);
        if (n == 29) call(15, pc, polygon);
        if (n == 30) store(993, 18);
        if (n == 31) divide_w(c);
        if (n >= 31 && n <= 33) transformed(d, n - 31);
        if (n == 34) {
            jump(loop + 18 * k + 16);
            clip(d.clip);
        }
        if (n == 35) {
            append(output, a.st);
            clip(a.clip);
        }
    }
    // The constant-depth pipeline transforms in Z,Y,X order. Its palette
    // stream advances once for every four positions.
    VUN_INLINE void flat_pass(int pc) {
        const int k = pc < 0x276 ? 0 : pc < 0x282 ? 1 : pc < 0x28f ? 2 : 3;
        const int n = pc - (k == 0 ? 0x269 : k == 1 ? 0x276 : k == 2 ? 0x282 : 0x28f);
        const Vertex a(k), b(k + 1), c(k + 2), d(k + 3);
        if (pc < 0x269) {
            if (pc == direct_loop) {
                if (i[5] <= 0) jump(0x35c);
                axis(c, 0, true);
            }
            if (pc == 0x267) {
                stream_index(d);
                project_point(b);
            }
            if (pc == 0x268) {
                position(d);
                fixed_depth(a);
            }
            return;
        }
        if (n == (k == 1 || k == 2)) append(output, 14);
        if (n == (k == 1 || k == 2 ? 0 : 1)) uv(d);
        if (n == 2) colour(d);
        if (pc == 0x26c) next(26, indices);
        if (pc == 0x28a) set(room, i[room] - 12);
        if (pc == 0x269 || pc == 0x277 || pc == 0x283 || pc == 0x28f) project_uv(b);
        if (n == (k == 2 ? 4 : 2)) screen(b, true);
        if (n == 3) unpack(d.point, d.point);
        if (n == 4) divide_w(c);
        if (n == (k == 1 ? 4 : 5)) decode_uv(d);
        if (n == (k ? 3 : 5) && i[a.index] <= 0) jump(direct_changes + (k ? k * 31 - 1 : 0));
        if (n == (k ? 5 : 6)) set(count, i[count] + 1);
        if (n == (k == 1 || k == 3 ? 6 : 7)) append(output, a.st, xyz);
        if (n == (k == 0 ? 8 : k == 2 ? 6 : 7)) index(a.index, 26, k);
        const int start_axis = k == 1 ? 5 : 6;
        if (n == start_axis) translation();
        if (n == (k == 1 ? 7 : start_axis + 1) || n == (k == 1 ? 9 : start_axis + 2))
            axis(d, k == 1 ? (n == 7 ? 2 : 1) : start_axis + 3 - n);
        if (n == (k == 0 || k == 2 ? 9 : 8 + (k == 3))) {
            append(output, a.colour);
            pack(14, a.point);
        }
        if (k == 3) {
            if (n == 8 && i[room] >= 0) jump(direct_loop);
            return;
        }
        const int tail = n - (k == 1 ? 9 : 10);
        if (!tail && i[a.index] <= 0) jump(direct_refill + k * 15);
        if (tail == 1) stream_index(a);
        if (tail == 2) position(a);
        if (tail == (k == 1 ? 2 : 0)) axis(d, 0, true);
        if (k != 1 && tail == 1) project_point(c);
        if (k == 2 && !n) project_point(b);
        if (tail == (k == 1 ? 1 : 2)) fixed_depth(b);
    }
    VUN_INLINE void flat_change(int pc) {
        const int k = pc == direct_refill - 1 ? 3 : (pc - direct_changes + 1) / 31;
        const int n = pc - direct_changes - k * 31 + (k > 0);
        const Vertex a(k), d(k + 3);
        const int again = k == 0 ? 0x270 : k == 1 ? 0x27c : k == 2 ? 0x288 : 0x295;
        if (n == 0) {
            if (i[a.index]) jump(again);
            adc(a);
        }
        if (n == 1 && k) {
            set(count, i[count] + 1);
            if (k == 1) translation();
            else decode_uv(d);
        }
        if (n == 2) index(1, tag_ptr);
        if (n == 3) {
            next(31, pool);
            if (k) translation();
            else axis(d, 2);
        }
        if (n == 4 && k) {
            index(a.index, 26, k);
            if (k >= 2) axis(d, 2);
        }
        const int t = n + !k;
        if (t == 5) {
            set(room, i[room] - 6);
            pack(31, 31, 1, 4);
        }
        if (t == 6 && k == 3) set(14, i[room] + 12);
        const int j = t - (k == 3);
        switch_packet(j - 6, a, true);
        if (j == 16 || j == 17 || j == 19) next(j == 16 ? 13 : j == 17 ? 15 : 16, pool);
        if (j == 18) append(output, 24, xyz);
        if (j == 20) set(15, 4);
        if (j == 21) set(count, 0);
        if (j == 22) word(i[output] - 1, 0, i[15]);
        if (j >= 23 && j <= 26) append(output, j == 23 ? 31 : j == 24 ? 13 : j - 10);
        if (j == 27) v[tag_ptr].s[3] = i[output];
        if (j == 28) append(output, tag);
        if (j == 29) jump(again + (k < 2 ? 1 : 2));
        if (j == 30) append(output, a.st);
    }
    VUN_INLINE void call(int r, int pc, int to) {
        i[r] = pc + 2;
        jump(to);
    }
    VUN_INLINE void ret() { jump(static_cast<unsigned>(i[15])); }
    static constexpr int scratch = 968, saved = 976, vertices = 979;
    static constexpr int sides = 0x3ce, prepare = 0x3db, clip_loop = 0x40e;
    static constexpr int emit = 0x482, restore = 0x4b3, planes = 0x4cc;
    static constexpr int saved_index(int k) {
        switch (k) {
            case 0:
                return base;
            case 4:
                return 15;
            case 5:
                return pool;
            case 6:
                return replacement;
            case 7:
                return 5;
            case 8:
                return 10;
            case 9:
                return output;
            case 10:
                return 11;
            case 11:
                return 12;
            default:
                return k + 1;
        }
    }
    VUN_INLINE void save_triangle(int n) {
        if (n < 6) {
            const int j = n ? n + 6 : 4;
            word(saved + j / 4, j % 4, i[saved_index(j)]);
        }
        if (n >= 6 && n < 10) store(scratch + n - 6, n - 5);
        if (n == 10) read(5, saved);
        if (n >= 11 && n < 15) store(scratch + n - 7, n + 2);
        if (n == 15) load(28, i[5] + 651);
        if (n == 16) load(4, i[output] - 7);
        if (n == 17) load(21, i[output] - 4);
        if (n == 18) load(13, i[output] - 5);
        if (n == 19) store(vertices + 3, 4);
        if (n == 21) load(24, i[output] - 2);
        if (n < 20) return;
        const int k = (n - 20) / 4, phase = (n - 20) % 4, r = k + 2;
        if (n == 32) load(31, i[4] + texcoords);
        else if (!phase && i[r] > 0) jump(polygon + n + 3);
        if (phase == 1 && k > 0) load(k == 1 ? 2 : 19, i[r - 1] + texcoords);
        if (phase == 2) set(r, i[r] + offset);
        if (phase == 3) set(r, i[r] + i[5]);
    }
    VUN_INLINE void unpack_colour(int pc) {
        const int k = pc < 0x394 ? 0 : pc < 0x39d ? 1 : 2;
        const int n = pc - (k == 0 ? 0x38c : k == 1 ? 0x394 : 0x39d);
        const int r = n % 4 == 0 ? 15 : n % 4 == 3 ? 3 : 3 + n % 4;
        if (n < 4) read(r, k ? i[output] - 3 * k : 991, n);
        else if (n < 8) v[k == 1 ? 20 : 3].s[n - 4] = i[r];
        if (pc == 0x397) unpack(3, 3);
        if (pc == 0x39c) store(991, 3);
        if (pc == 0x39f) unpack(20, 20);
    }
    // A clipped vertex keeps clip coordinates, texture coordinates plus
    // fog, colour, projected texture and packed screen position.
    VUN_INLINE void unpack_triangle(int pc) {
        const int n = pc - 0x3a5;
        if (n == 0 || n == 1) index(5 - n, n ? 24 : 13);
        if (n == 2) read(3, 993, 3);
        if (n == 3) store(987, 21);
        if (n == 4) {
            set(10, 255 << 4);
            unpack(3, 3);
        }
        if (n == 0 || n == 3 || n == 5) {
            const int r = n == 0 ? 2 : n == 3 ? 19 : 31;
            unpack(r, r, 1.f / 4096);
        }
        if (n == 5 || n == 7 || n == 9) store(980 + 5 * ((n - 5) / 2), n == 5 ? 2 : n == 7 ? 19 : 31, xyz);
        if (n == 6 || n == 10 || n == 12) {
            const int r = n == 6 ? 5 : n == 10 ? 4 : 3;
            set(r, i[r] & i[10]);
        }
        if (n == 8 || n == 11 || n == 14) v[n == 8 ? 13 : n == 11 ? 24 : 25].s[3] = i[n == 8 ? 5 : n == 11 ? 4 : 3];
        if (n == 13) word(993, 3, i[3]);
        if (n >= 15 && n <= 18)
            store(n == 15 ? 981 : n == 16 ? 983 : n == 17 ? 986 : 988, n == 15 ? 3 : n == 16 ? 13 : n == 17 ? 20 : 24);
        if (n == 16 || n == 18 || n == 20) {
            const int r = n == 16 ? 13 : n == 18 ? 24 : 25;
            unpack(r, r, 1.f / 16, n == 20 ? w : all);
        }
        if (n == 19) set(11, 1 << 5);
        if (n == 20) set(10, i[1] & i[11]);
        if (n == 21 || n == 22) store(n == 21 ? 980 : 985, n == 21 ? 13 : 24, w);
    }
    VUN_INLINE void plane_mask(int pc) {
        const int n = pc - 0x3bc;
        if (n == 0 && !i[10]) jump(0x3c0);
        if (n == 1) store(990, 25, w);
        if (n == 2) call(15, pc, sides);
        if (n >= 4) {
            const int j = (n - 4) % 7, k = (n - 4) / 7, r = k ? 13 : 14;
            if (j == 0) set(10, i[r] & i[11]);
            if (j == 1) word(982 + k * 5, 3, i[1]);
            if (j == 2) set(2, (k ? i[2] : 0) | i[1]);
            if (j == 3 && !i[10]) jump(k ? prepare : 0x3c7);
            if (j == 4) set(1, i[r]);
            if (j == 5) {
                if (k) set(15, prepare);
                else call(15, pc, sides);
            }
        }
        if (n == 3 || n == 10 || n == 17) set(10, 3);
    }
    VUN_INLINE void expand_sides(int n) {
        if (n == 0 || n == 6) set(10, i[1] & i[10]);
        if (n == 2 || n == 8) {
            if (i[10]) jump(sides + n + 3);
        }
        if (n == 4 || n == 10) set(1, i[1] + (n == 4 ? 3 : 12));
        if (n == 5) set(10, 12);
        if (n == 11) ret();
    }
    VUN_INLINE void outcodes(int pc) {
        const int n = pc - prepare;
        if (n == 0) mul(17, 0, lane(0, 0), w);
        if (n == 1) word(992, 3, i[1]);
        if (n == 2) set(2, i[2] | i[1]);
        if (n == 3) set(1, 63);
        if (n == 4 || n == 8) add(17, 0, vun::vq(s.i), n == 4 ? 1 : 2);
        if (n == 0 || n == 4 || n == 8) s.i = draw::parameters.clip_scale[n / 4];
        if (n == 5) set(2, i[2] & i[1]);
        if (n == 6) set(2, i[2] + 512);
        if (n == 7) set(1, 1 << 5);
        if (n == 9) set(1, i[2] & i[1]);
        if (n == 10) set(3, planes);
        if (n == 11 && !i[1]) jump(clip_loop);
        if (n == 12) {
            set(13, 3);
            add(29, 0, vun::vq(s.i), 4);
        }
        if (n == 13) read(14, 978);
        if (n == 18 && !i[14]) jump(0x3f2);
        if (n == 19) set(14, i[14] - 2);
        if (n == 21 && i[14]) jump(clip_loop);
    }
    VUN_INLINE void facing(int n) {
        if (n == 0) pack(12, 12, 16, w);
        if (n < 6) {
            const int j = n % 3, r = j == 0 ? 31 : j == 1 ? 25 : 14;
            if (n < 3) load(r, vertices + 5 * j);
            else v[r].u[2] = v[r].u[3];
        }
        if (n == 6 || n == 7) {
            const int r = n == 6 ? 25 : 14;
            sub(r, r, vec(31));
        }
        // Cross product followed by a dot product with the first point.
        if (n == 8 || n == 9) {
            const bool second = n == 9;
            const auto left = v[second ? 14 : 25], right = v[second ? 25 : 14];
            for (int j = 0; j < 3; ++j) {
                const float product = vun::cop(left.u[(j + 1) % 3]) * vun::cop(right.u[(j + 2) % 3]);
                auto& dest = second ? v[25] : s.acc;
                dest.u[j] = vun::macw(flags, j, second ? vun::cop(s.acc.u[j]) - product : product);
            }
            if (second) vun::macclr(flags, 3);
            vun::status(flags);
        }
        if (n == 10) mul(31, 31, vec(25));
        if (n == 11 || n == 13) add(31, 31, lane(31, n == 11 ? 1 : 2), 1);
        if (n == 12) read(14, 978);
        if (n == 13) index(10, 12);
        if (n == 17) i[1] = flags.status_visible & 2;
        if (n == 18 && !i[10]) jump(0x409);
        if (n == 20 && i[14]) jump(0x409);
        if (n == 21 || n == 22) set(14, n == 21 ? 0 : 2);
        if (n == 24 && i[14] != i[1]) jump(clip_loop);
        if (n == 26) jump(restore);
        if (n == 27) set(output, i[output] - 1);
    }
    static constexpr int entering = 0x431, leaving = 0x461, next_edge = 0x47d;
    static constexpr int channel(int j) { return j < 3 ? 1 + j : j + 12; }
    VUN_INLINE void plane_start(int n) {
        if (n == 0) {
            set(1, 1 << 5);
            pack(31, 17, 1, 1);
        }
        if (n == 1) set(1, i[1] & i[2]);
        if (n == 2) set(2, i[2] * 2);
        if (n == 3 && !i[1]) jump(0x480);
        if (n == 4) index(11, 31, 0);
        if (n == 5 && !i[13]) jump(emit);
        if (n == 6 || n == 7) set(n - 2, vertices + (n == 6 ? 10 : 0));
        if (n == 8 || n == 9) set(1, i[n == 8 ? 13 : 1] * 2);
        if (n == 10) set(1, i[1] + i[13]);
        if (n >= 11 && n < 16) load(channel(n - 11), vertices + n - 11);
        if (n >= 16 && n < 21) store(i[1] + vertices + n - 16, channel(n - 16));
        if (n == 21) set(12, i[13] - 1);
        if (n == 22) set(13, 0);
    }
    VUN_INLINE void edge(int n) {
        if (n == 0 || n == 1) read(n ? 14 : 1, i[4] - 7 + 5 * n, 3);
        if (n == 2 || n == 3) load(n == 2 ? 1 : 18, i[4] - (n == 2 ? 10 : 5));
        if (n == 4 || n == 5) {
            const int r = n == 4 ? 1 : 14;
            set(r, i[r] & i[11]);
        }
        if (n == 6 && !i[1]) jump(0x453);
        if (n == 7) load(19, i[4] - 4);
        if (n == 8 && i[14]) jump(next_edge);
        if (n == 9) load(20, i[4] - 3);
        if (n == 10) {
            call(15, entering - 2, i[3]);
            sub(14, 18, vec(1));
        }
        if (n == 11) load(2, i[4] - 9);
    }
    VUN_INLINE void intersect(int pc, bool exit) {
        const int n = pc - (exit ? leaving : entering), a = exit ? 18 : 1, uv0 = exit ? 19 : 2;
        const int dst = exit ? 24 : 13, st = exit ? 21 : 4;
        if (n == 0) {
            divide(31, 3, 25, 3);
            mul(acc, a, vec(28));
        }
        if (n == 1) {
            mul(dst, 14, vec(28));
            if (!exit) load(2, i[4] - 9);
        }
        if (n == 2) {
            sub(16, exit ? 3 : 20, vec(exit ? 20 : 3));
            if (!exit) load(3, i[4] - 8);
        }
        if (exit && (n == 3 || n == 4)) return;
        const int j = n - (exit ? 2 : 0);
        if (j == 3) {
            if (!exit) load(24, i[4] - 1);
            add(2, uv0, lane(17, 1), w);
        }
        if (j == 4) add(3, exit ? 20 : 3, lane(17, 1));
        if (j == 5) madd(dst, dst, vun::vq(quotient()));
        if (j == 6) add(acc, a, lane(0, 0));
        if (j == 7) madd(1, 14, vun::vq(quotient()));
        if (j == 8) project(31, 0, w);
        if (j == 9) add(acc, uv0, lane(0, 0), xy | w);
        if (j == 10) madd(2, 15, vun::vq(quotient()), xy | w);
        if (j == 11) {
            divide(tag, 0, dst, 3);
            project(16, 16, all);
        }
        if (j == 12 || j == 16) i[j == 12 ? 1 : 14] = flags.status_visible & 2;
        if (j == 12) sub(25, 0, lane(31, 3), w);
        if (j == 13) {
            store(i[5] - 5, 1);
            v[31].u[3] = vun::fmax_u(v[31].u[3], v[0].u[0]);
        }
        if (j == 14) {
            clip(1);
            if (!exit) load(1, i[4] - 10);
        }
        if (j == (exit ? 17 : 15)) store(i[5] - 4, 2);
        if (j == 15) add(3, 3, vec(16));
        if (j == 17) add(dst, 2, lane(0, 0), w);
        if (j == 18) {
            i[10] = flags.clip_visible & 0xfff;
            project(dst, dst);
        }
        if (j == 19) {
            set(1, i[1] | i[14]);
            v[31].u[3] = vun::fmin_u(v[31].u[3], v[0].u[3]);
        }
        if (j == 20) {
            store(i[5] - 3, 3);
            project(st, 2, all);
        }
        if (j == 21) word(i[5] - 2, 3, i[10]);
        if (j == 22) {
            v[25].u[3] = v[0].u[3];
            add(dst, dst, vec(22), xyz);
        }
        if (j == 23) {
            if (i[1]) jump(exit ? leaving : entering);
            pack(dst, dst);
        }
        if (j == 24) store(i[5] - 2, st, xyz);
        if (j == 25 && !exit && i[4] == i[5]) jump(next_edge);
        if (j == 25 + !exit) store(i[5] - 1, dst);
    }
    VUN_INLINE void copy_end(int pc) {
        const int n = pc - 0x453;
        if (n == 0 && i[14]) jump(0x45e);
        if (n >= 1 && n <= 3) load(n == 3 ? 24 : 19 + n, i[4] + n - 4);
        if (pc < 0x453 || (n >= 4 && n <= 10)) {
            const int j = pc < 0x453 ? pc - 0x44c : n - 4;
            if (j < 5) append(5, j == 4 ? 24 : 18 + j);
            if (j == 5) jump(next_edge);
            if (j == 6) set(13, i[13] + 1);
        }
        if (n == 11) set(1, i[3] + 5);
        if (n == 12) {
            call(15, pc, i[1]);
            sub(14, 1, vec(18));
        }
        if (n == 13) load(2, i[4] - 9);
    }
    VUN_INLINE void advance(int n) {
        if (!n) set(4, i[4] + 5);
        if (n == 1 && i[12]) jump(0x425);
        if (n == 2) set(12, i[12] - 1);
        if (n == 3) {
            if (i[2] >= 0) jump(clip_loop);
            mul(17, 17, lane(29, 2), 1);
        }
        if (n == 4) set(3, i[3] + 10);
    }
    VUN_INLINE void distance(int t) {
        const int j = t / 5, n = t % 5, component = 2 - j / 4;
        const bool exit = j & 1, negative = !(j & 2);
        const int a = exit ? 18 : 1, b = exit ? 1 : 18;
        if (n == 0) {
            load(3, i[4] - 8);
            sub(25, negative ? b : a, vec(negative ? a : b), w | (1 << component));
        }
        if (n == 1) {
            if (!exit) load(21, i[4] - 2);
            if (negative) sub(acc, 17, lane(a, 3), w);
            else sub(31, a, lane(a, component), w);
        }
        if (n == 2) {
            set(5, i[5] + 5);
            if (negative) write(31, vun::vsub(vec(acc), vun::vmul(vec(0), lane(a, component))), w);
        }
        if (n == 3) {
            ret();
            sub(15, exit ? 2 : 19, vec(exit ? 19 : 2), xy | w);
        }
        if (n == 4) {
            set(13, i[13] + 1);
            if (negative) add(25, 25, lane(25, component), w);
            else sub(25, 25, lane(25, component), w);
        }
    }
    VUN_INLINE void emit_polygon(int pc) {
        const int n = pc - emit;
        if (n == 0 && !i[13]) jump(restore);
        if (n == 1) set(output, i[output] - 1);
        if (n == 2) read(10, 978, 2);
        if (n == 3) index(1, tag_ptr);
        if (n == 4) set(15, 2 * i[13]);
        if (n == 5) set(15, i[15] + i[13]);
        if (n == 6) set(room, i[room] - 5);
        if (n == 7 || n == 18) set(room, i[room] - i[15]);
        if (n == 8) set(14, i[room] + i[10]);
        if (n == 9 || n == 13) word(i[1], 0, i[count]);
        if (n == 10 && i[14] >= 0) jump(0x496);
        if (n == 11 || n == 12) set(count, i[count] + (1 << 14));
        if (n == 14) read(room, 978, 3);
        if (n == 15 || n == 16) index(n == 15 ? 1 : output, buffers, n - 15);
        if (n == 17) rotate(buffers, buffers);
        if (n == 19) kick(i[1]);
        if (n == 20 || n == 24) rotate(31, n == 20 ? tag : 31);
        if (n == 21) append(output, tag);
        if (n == 22) word(i[output] - 1, 0, i[13]);
        if (n == 23) set(1, vertices);
        if (n == 25 || n == 30) load(3, i[1] + 2);
        if (n == 26) read(14, 978, 1);
        if (n == 27) jump(0x4a2);
        if (n == 28) store(i[output] - 1, 31, 2);
        if (n == 29 || n == 38) append(output, 3);
        if (n == 31 || n == 39) append(output, 13);
        if (n == 32 || n == 33) load(n == 32 ? 4 : 13, i[1] + n - 29);
        if (n == 34) {
            set(13, i[13] - 1);
            pack(3, 3, 1);
        }
        if (n == 35) set(1, i[1] + 5);
        if (n == 36 && i[13]) jump(0x49f);
        if (n == 37) append(output, 4);
        if (n >= 40 && n <= 42) load(n == 40 ? 31 : 66 - n, i[14] + n - 44);
        if (n == 43) v[tag_ptr].s[3] = i[output];
        if (n == 44) append(output, tag);
        if (n >= 45 && n <= 47) append(output, n == 45 ? 31 : 71 - n);
        if (n == 48) set(count, 1);
    }
    VUN_INLINE void reload(int n) {
        if (n < 9) read(saved_index(n), saved + n / 4, n % 4);
        if (n == 9) camera(21, 650);
        if (n == 10) camera(24, 647);
        if (n == 11) camera(28, 649);
        if (n >= 12 && n < 16) camera(5 + n, 641 + n);
        if (n == 23) ret();
        else if (n >= 16) {
            const int k = n - 16 - (n > 23);
            load(k < 4 ? 1 + k : 9 + k, scratch + k);
        }
    }

    static constexpr int interlock = 0x434;
    static constexpr bool hazards = false;
    // The usual case is a strip with both indices already in the current
    // bank. Advance a whole vertex without dispatching again at each
    // potential refill. The two flag reads are local: winding from phase 3
    // and the outcode from phase 5. A back face skips the ADC update.
    template <int K> static bool strip_vertex(VUState& s, VuPipe& p) {
        constexpr int first = loop + K * 18;
        Moby op{{s, p}};
        if (op.i[Vertex(K).index] <= 0 || op.i[Vertex(K + 3).index] <= 0) return false;
        const auto start = p.issued;
        auto phase = [&](int n) __attribute__((always_inline)) {
            op.active(first + n);
            ++op.time;
        };
        phase(0);
        phase(1);
        phase(2);
        phase(3);
        op.flags.status_visible = op.flags.statusflag;
        phase(4);
        phase(5);
        op.flags.clip_visible = op.flags.clipflag;
        phase(6);
        phase(7);
        phase(8);
        phase(9);
        phase(10);
        phase(11);
        if (!op.taken) phase(12);
        op.taken = false;
        const uint32_t attr = op.flags.statusflag;
        phase(13);
        const uint32_t y = op.flags.statusflag;
        phase(14);
        const uint32_t z = op.flags.statusflag;
        phase(15);
        const uint32_t uv = op.flags.statusflag;
        const uint32_t next = op.flags.clipflag;
        if (!op.taken) {
            phase(16);
            phase(17);
        }
        // Keep the delayed flags correct on either exit (the clip path
        // leaves after the UV store, the main loop after the colour).
        p.issued = op.time;
        p.pc = op.taken ? op.target : first + 18;
        const bool clipped = op.time - start <= 16;
        const auto end = op.time;
        p.status_ring[(end - 4) & 3] = clipped ? attr : z;
        p.status_ring[(end - 3) & 3] = clipped ? y : uv;
        p.status_ring[(end - 2) & 3] = clipped ? z : uv;
        p.status_ring[(end - 1) & 3] = op.flags.statusflag;
        for (auto& mask : p.clip_ring) mask = next;
        p.clip_ring[(end - 1) & 3] = op.flags.clipflag;
        op.commit();
        return true;
    }

    static bool strip(VUState& s, VuPipe& p) {
        if (p.issue_limit - p.issued < 18) return false;
        switch (p.pc) {
            case loop:
                return strip_vertex<0>(s, p);
            case loop + 18:
                return strip_vertex<1>(s, p);
            case loop + 36:
                return strip_vertex<2>(s, p);
            case loop + 54:
                return strip_vertex<3>(s, p);
            default:
                return false;
        }
    }

    static constexpr auto boundaries() {
        draw::Boundaries<end> b;
        for (int pc = 0; pc <= 20; pc += 2) b.add({pc});
        b.add({0, 14, 17, 54, 56}, start);
        b.add({0, 14, 17, 53, 55}, direct);
        for (int k = 0; k < 4; ++k) {
            // Phase 15 also accepts material-change returns. It must remain
            // in the clip branch delay slot. A direct entry uses one step.
            b.add({0, 2, 4, 6, 10, 12, 13, 16}, loop + k * 18);
            b.add({0, 2, 5, 11, 15, 16, 19 + (k == 3), 27 + (k == 3), 30 + (k == 3), 31 + (k == 3), 35 + (k == 3)},
                  changes + k * 39);
            b.add({0, 2, 6, 14}, refill + k * 16);
            b.add({0, 17, 31}, guard + k * 36);
            b.add({0, 2, 9 + (k == 3) - (k == 0), 16 + (k == 3) - (k == 0)}, direct_changes + k * 31 - (k != 0));
            b.add({0, 2, 6, 13}, direct_refill + k * 15);
        }
        b.add({rollover, 0xab,  0xb2,  submit, direct_loop, 0x268, 0x26a, 0x26c, 0x270, 0x271, 0x275, 0x279,       0x27b, 0x27c,
               0x27d,    0x281, 0x285, 0x287,  0x288,       0x28a, 0x28e, 0x292, 0x294, 0x295, 0x297, direct_roll, 0x2a8, 0x2af});
        b.add({polygon, 0x381, 0x382, 0x385, 0x386, 0x389, 0x38a,     0x3be,         0x3c0, 0x3c5, 0x3c7, 0x3cc, 0x3ce,
               0x3d2,   0x3d3, 0x3d8, 0x3d9, 0x3db, 0x3e8, 0x3ef,     0x3f2,         0x406, 0x408, 0x409, 0x40c, 0x40e,
               0x413,   0x415, 0x425, 0x42d, 0x42f, 0x431, interlock, interlock + 1, 0x44a, 0x44c, 0x453, 0x455, 0x45e,
               0x461,   0x47c, 0x47d, 0x480, 0x482, 0x484, 0x48e,     0x496,         0x49f, 0x4a2, 0x4a8, 0x4b3});
        for (int pc = planes; pc <= int(end); pc += 5) b.add({pc});
        return b;
    }
    VUN_INLINE int test(int r) const { return i[r]; }
    template <int pc> VUN_INLINE void stage() {
        if constexpr (pc < start) entry(pc);
        else if constexpr (pc < loop) header(pc, false);
        else if constexpr (pc < rollover) active(pc);
        else if constexpr (pc < submit) rotate_packet(pc - rollover, false);
        else if constexpr (pc < changes) finish_packet(pc - submit);
        else if constexpr (pc < refill) change(pc);
        else if constexpr (pc < guard) replenish(pc, false);
        else if constexpr (pc < direct) guard_band(pc);
        else if constexpr (pc < direct_loop) header(pc, true);
        else if constexpr (pc < direct_roll) flat_pass(pc);
        else if constexpr (pc < direct_changes) rotate_packet(pc - direct_roll, true);
        else if constexpr (pc < direct_refill) flat_change(pc);
        else if constexpr (pc < polygon) replenish(pc, true);
        else if constexpr (pc < 0x38c) save_triangle(pc - polygon);
        else if constexpr (pc < 0x3a5) unpack_colour(pc);
        else if constexpr (pc < 0x3bc) unpack_triangle(pc);
        else if constexpr (pc < sides) plane_mask(pc);
        else if constexpr (pc < prepare) expand_sides(pc - sides);
        else if constexpr (pc < 0x3f2) outcodes(pc);
        else if constexpr (pc < clip_loop) facing(pc - 0x3f2);
        else if constexpr (pc < 0x425) plane_start(pc - clip_loop);
        else if constexpr (pc < entering) edge(pc - 0x425);
        else if constexpr (pc < 0x44c) intersect(pc, false);
        else if constexpr (pc < leaving) copy_end(pc);
        else if constexpr (pc < next_edge) intersect(pc, true);
        else if constexpr (pc < emit) advance(pc - next_edge);
        else if constexpr (pc < restore) emit_polygon(pc);
        else if constexpr (pc < planes) reload(pc - restore);
        else distance(pc - planes);
    }
};
} // namespace
bool moby_vu1_step(VUState& s, VuPipe& p) {
    return draw::step<Moby>(s, p);
}
bool moby_vu1_fast(VUState& s, VuPipe& p) {
    return draw::batch<Moby>(s, p);
}
} // namespace rac1
