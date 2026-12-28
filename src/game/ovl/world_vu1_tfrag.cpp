// Terrain fragments. The input alternates between two VIF buffers. A
// fragment can carry raw vertices, shared edges, or both, and can request
// either of the two LOD transitions before projection.
#include <game/ovl/world_vu1.h>
#include <game/ovl/vu1_polygon.h>

namespace rac1 {
namespace {

template <bool clipped> struct Terrain : draw::Polygon {
    static constexpr int top = 14, link = 15, page = 328;
    static constexpr int setup = clipped ? 8 : 0x48, idle = setup - 2;
    static constexpr int transform = 0x4f, morph = 0x8a, split = 0x156, seams = 0x278;
    static constexpr int plain = 0x382, textured = 0x45d, detail = 0x51d, strips = clipped ? 0x76 : 0x652;
    static constexpr int distances = 0x373;
    static constexpr unsigned end = clipped ? 0x3ba : 0x74c;
    static constexpr bool clip_history(int pc) { return clipped ? pc < 0x2bf : pc >= 0x332; }
    static constexpr bool status_history(int pc) { return clipped ? pc >= 0x2bf : pc >= 0x150 && pc < 0x332; }
    VUN_INLINE void call(int pc, int to) {
        i[link] = pc + 2;
        jump(to);
    }
    VUN_INLINE void ret() { jump(i[link] & 0x7ff); }
    VUN_INLINE void dispatch(int pc) {
        if (pc == 0) return jump(setup);
        if (pc < (clipped ? 6 : 0x1a)) {
            if (pc % 2) {
                if (pc > 1) i[top] = s.xtop & 0x3ff;
            } else if (clipped) jump(pc == 2 ? strips : idle);
            else switch (pc) {
                    case 4:
                        jump(0x1a);
                        break;
                    case 6:
                        jump(0x1c);
                        break;
                    case 8:
                        jump(0x1e);
                        break;
                    case 10:
                        jump(0x26);
                        break;
                    case 12:
                        jump(0x2c);
                        break;
                    case 14:
                        jump(0x2e);
                        break;
                    case 16:
                        jump(0x38);
                        break;
                    case 18:
                        jump(0x3e);
                        break;
                    case 20:
                        jump(0x44);
                        break;
                    default:
                        jump(idle);
                        break;
                }
            return;
        }
        switch (pc) {
            case 0x1a:
                jump(detail);
                break;
            case 0x1c:
            case 0x2c:
            case 0x44:
                jump(strips);
                break;
            case 0x1e:
            case 0x26:
            case 0x2e:
                call(pc, transform);
                break;
            case 0x20:
                call(pc, 0x160);
                break;
            case 0x22:
                call(pc, 0x27d);
                break;
            case 0x24:
            case 0x2a:
            case 0x36:
            case 0x3c:
                jump(textured);
                break;
            case 0x28:
            case 0x30:
                call(pc, 0x93);
                break;
            case 0x32:
                call(pc, split);
                break;
            case 0x34:
                call(pc, seams);
                break;
            case 0x38:
            case 0x3e:
                call(pc, 0x52);
                break;
            case 0x3a:
            case 0x40:
                call(pc, morph);
                break;
            case 0x42:
                jump(plain);
                break;
        }
    }
    VUN_INLINE void init(int n) {
        if (n == -2 || n == 6) load(4, 664);
        if (n == -2 || (!clipped && n == 5)) stop();
        if (n == 0) set(top, 672);
        if (n == 1) set(1, clipped ? 823 : 848);
        if (n >= 2 && n <= 5) v[3].s[n - 2] = i[n % 2 ? 1 : top];
        if (n == 7) set(top, 974);
        if (n >= 8 && n < 14) store(i[top] + (n - 8) * 7, 0);
        if (n >= 14) {
            const int plane = (n - 14) / 2;
            if (n % 2) word(i[top] + 7 * plane, 2, i[1]);
            else set(1, distances + plane * 2);
            if (n == 24) stop();
        }
    }
    VUN_INLINE void counts(int pc) {
        if (pc == 0x4f || pc == 0x54 || pc == 0x5a) read(5, i[top] + 1, 2);
        if (pc == 0x50 || pc == 0x55) jump(0x5d);
        if (pc == 0x51 || pc == 0x52 || pc == 0x57) read(2, i[top], pc == 0x51 ? 0 : 2);
        if (pc == 0x53 || pc == 0x59) read(4, i[top]);
        if (pc == 0x58) read(1, i[top] + 1);
        if (pc == 0x56 || pc == 0x5b) set(2, i[2] + i[4]);
        if (pc == 0x5c) set(2, i[2] + i[1]);
    }
    VUN_INLINE void translate() { mul(acc, 8, one()); }
    VUN_INLINE void axis(int dst, int src, int n) { madd(n == 2 ? dst : acc, n + 5, lane(src, n)); }
    VUN_INLINE void raw(int pc) {
        if (pc == 0x5d) set(5, i[5] + i[top]);
        if (pc == 0x60 || pc == 0x61) load(pc - 0x5f, 656 + pc - 0x60);
        if (pc == 0x62 || pc == 0x63 || pc == 0x67 || pc == 0x68) {
            const int r = pc == 0x62 ? 5 : pc == 0x63 ? 8 : pc - 0x61;
            load(r, i[top] + r);
        }
        if (pc == 0x6f) set(6, i[5] - 6);
        if (pc == 0x88) ret();
        if (pc < 0x5e || pc >= 0x88) return;
        // Six cycles per point. Transform the position in place and pass
        // the converted attributes through the same four banks.
        const int k = (pc - 0x5e) / 6, phase = (pc - 0x5e) % 6;
        if (phase < 2) next(12 + k % 4 + phase * 4, 5);
        if (phase >= 4) {
            const int r = 12 + k % 4 + (phase - 4) * 4;
            unpack(r, r);
        }
        if (k >= 1 && phase == 3) translate();
        if (k >= 2 && phase < 3) {
            const int r = 12 + (k - 2) % 4;
            axis(r, r, phase);
        }
        if (k >= 3) {
            if (phase == 2) set(2, i[2] - 1);
            if (phase == 3 || phase == 5) append(6, 12 + (k - 3) + (phase == 5 ? 4 : 0));
            if (phase == 4 && (!test(2) != (k == 6))) jump(k == 6 ? 0x70 : 0x88);
        }
    }

    VUN_INLINE void transition(int pc, bool second) {
        const int start = second ? split : morph;
        const int alt = second ? 0x160 : 0x93;
        const int matrix = second ? 0x169 : 0x9b;
        const bool fine = pc < alt;
        const int n = pc - (fine ? start : alt);
        if (pc >= matrix) {
            if (pc == matrix + 3) {
                if (test(top)) jump(second ? 0x1f3 : 0xfb);
            } else {
                const int r = 5 + pc - matrix - (pc > matrix + 3);
                load(r, i[top] + r);
            }
            return;
        }
        if (n == 0) read(2, i[top] + fine, fine ? 0 : 2);
        if (n == 1) read(3, i[top] + 2, fine ? 3 : 1);
        if (n == 2) read(4, i[top] + 3 + fine, fine ? 0 : 2);
        if (n == 3 || n == 5) load(n == 3 ? 1 : 2, n == 3 ? 656 : 657);
        if (n == 4 && !test(2)) jump(second ? 0x1d5 : 0xf9);
        if (n == 6 || n == 7 + (fine && !second)) load(n == 6 ? 18 : 19, (n == 6 ? 666 : 668) + fine, xy);
        if (fine && n == 7 + second) jump(matrix);
        if (second && n == 8 + fine) load(26, 666 + fine, w);
    }
    VUN_INLINE void clamp_weight(int r, bool upper) {
        for (int j = 0; j < 2; ++j) {
            auto& u = v[r].u[j];
            u = upper ? vun::fmin_u(u, v[2].u[j]) : vun::fmax_u(u, v[0].u[j]);
        }
    }
    VUN_INLINE void weights(int r, int src, int phase) {
        if (phase == 1) mul(acc, 19, one(), xy);
        if (phase == 2) madd(r, 18, lane(src, 3), xy);
        if (phase == 6 || phase == 10) clamp_weight(r, phase == 6);
    }
    // A shared vertex interpolates between its own transformed point and
    // the two neighbours which span that edge. Blend attributes likewise.
    VUN_INLINE void shared(int pc, bool upper) {
        const int base = upper ? page : 0;
        const int start = upper ? 0xfb : 0xa0;
        const int k = (pc - start) / 16, n = (pc - start) % 16;
        const int bank = k % 2, ptr = 5 + bank, pos = 12 + bank, prev = 13 - bank;
        if (n == 0) read(ptr, i[3] + base + (bank && k > 1), 3);
        if (n == 1) {
            if (k < 2 || bank) set(3, i[3] + (k < 2 ? 1 : 2));
            else set(2, i[2] - 1);
        }
        if (n == 2) read(7, i[4] + base, k % 4);
        if (n == 4) load(27, i[ptr] + base);
        if (n == 6) read(8, i[7] + base, 3);
        if (n == 8) unpack(pos, 27);
        if (n == 9) read(9, i[3] + base - (k < 2 || bank), 2);
        if (n == 10) load(20, i[8] + base);
        if (n == 11) translate();
        if (n >= 12 && n < 15) axis(pos, pos, n - 12);
        if (n == 12) load(pos + 2, i[ptr] + base + 1);
        if (n == 13 || n == 15) load(n == 13 ? 22 : 23, i[9] + base + (n == 15));
        if (k == 0) return;
        weights(prev + 4, prev, n);
        if (n == 3) load(21, i[8] + base + 1);
        if (n == 5 || n == 7) add(n == 5 ? 25 : 26, n == 5 ? 20 : 21, vec(n == 5 ? 22 : 23));
        if (n == 9) unpack(prev + 2, prev + 2);
        if (n == 11) set(10, i[6 - bank]);
        if (n == 14 && k >= 2) set(k == 3 ? 4 : 2, k == 3 ? i[4] + 1 : i[2] - 1);
        if (n == 15) mul(acc, 25, lane(prev + 4, 0));
        if (k < 2) return;
        if (n == 0) madd(pos, pos, lane(pos + 4, 1));
        if (n == 3) mul(acc, 26, lane(pos + 4, 0));
        if (n == 4) madd(pos + 2, pos + 2, lane(pos + 4, 1));
        if (n == 5 || n == 8) store(i[10] + base + (n == 8), pos + 2 * (n == 8));
        if (n == 7 && (!test(2) != (k == 5))) jump(start + (k == 5 ? 25 : 89));
    }

    VUN_INLINE void neighbor(int k, int n, int base) {
        const int bank = k & 1, ptr = 5 + bank, pos = 12 + bank;
        if (n == 0) load(pos, i[ptr] + base);
        if (n == 1) read(10, i[3] + base + k, 2);
        if (n == 2) read(7 + bank, i[4] + base, k & 3);
        if (n == 4) unpack(pos, pos);
        if (n == 6) translate();
        if (n == 7) read(9, i[7 + bank] + base, 3);
        if (n >= 8 && n <= 10) axis(pos, pos, n - 8);
        if (n == 8 || n == 10) load(n == 8 ? 22 : 23, i[10] + base + (n == 10));
        if (n == 11 || n == 12) load(20 + n - 11, i[9] + base + n - 11);
        if (n == 13 + (k != 0)) load(pos + 2, i[ptr] + base + 1);
    }
    VUN_INLINE void pair_weights(int pos, int n) {
        if (n < 3) weights(pos + 4, pos, n);
        if (n == 3 || n == 4) add(24 + n - 3, 20 + n - 3, vec(22 + n - 3));
    }
    VUN_INLINE void advance_shared(int k) {
        if (k == 2) set(4, i[4] + 1);
        if (k == 3) set(3, i[3] + 4);
    }
    // When both endpoints are below the transition threshold, reuse the
    // earlier vertex descriptor instead of writing new interpolated data.
    VUN_INLINE void stitch(int pc, bool upper) {
        const int base = upper ? page : 0, start = upper ? 0x1f3 : 0x16e;
        const int loop = start + 23, done = loop + 80;
        if (pc < loop) {
            const int n = pc - start;
            if (n == 0) read(5, i[3] + base, 3);
            neighbor(0, n - 4, base);
            if (n == 18) read(6, i[3] + base + 1, 3);
            if (n >= 19) pair_weights(12, n - 18);
            return;
        }
        if (pc == done) return ret();
        if (pc == done + 1) return;
        const bool reuse = pc > done;
        const int t = pc - (reuse ? done + 2 : loop);
        const int k = t / (reuse ? 7 : 20), n = t % (reuse ? 7 : 20);
        const int bank = k & 1, pos = 12 + bank, weight = pos + 4;
        const int resume = loop + ((k + 1) & 3) * 20;
        if (reuse) {
            if (n == 0) load(27, i[7 + bank] + base);
            if (n == 1) read(5 + bank, i[3] + base + k + 2, 3);
            if (n == 2) advance_shared(k);
            if (n == 3 && test(2)) jump(resume);
            if (n == 4) store(i[3] + base + (k == 3 ? -1 : k), 27);
            if (n >= 1 && n <= 4) pair_weights(13 - bank, n);
            if (n == 5) ret();
            return;
        }
        neighbor(k + 1, n, base);
        if (n == 1 || n == 2) sub(0, n == 1 ? 20 : 22, lane(26, 3), w);
        if (n == 3) set(11, i[5 + bank]);
        if (n == 3 || n == 7) clamp_weight(weight, n == 3);
        if (n == 4) set(2, i[2] - 1);
        if (n == 5 || n == 6) i[n == 5 ? 1 : 12] = flags.status_visible & 2;
        if (n == 5) unpack(pos + 2, pos + 2);
        if (n == 9) set(1, i[1] & i[12]);
        if (n == 11 || n == 13) mul(acc, n == 11 ? 24 : 25, lane(weight, 0));
        if (n == 12 || n == 14) madd(pos + n - 12, pos + n - 12, lane(weight, 1));
        if (n == 13 && test(1)) jump(done + 2 + 7 * k);
        if (n == 15) read(5 + bank, i[3] + base + k + 2, 3);
        if (n == 16) advance_shared(k);
        if (n == 17 || n == 19) store(i[11] + base + (n == 19), pos + n - 17);
        if (n == 18 && (!test(2) != (k == 3))) jump(k == 3 ? loop : done);
        if (n >= 16) pair_weights(13 - bank, n - 15);
    }
    VUN_INLINE void seam_start(int pc) {
        const bool fine = pc < 0x27d;
        const int n = pc - (fine ? seams : 0x27d);
        if (n == 0) read(11, i[top] + fine, fine ? 1 : 3);
        if (n == 1) read(2, i[top] + 2 + fine, fine ? 0 : 2);
        if (n == 2) read(3, i[top] + 3 + fine, fine ? 1 : 3);
        if (fine && n == 3) jump(0x281);
        if (n == 3 + fine) load(10, 666 + fine, w);
        if (pc == 0x281 && !test(11)) jump(0x2b9);
        if (pc == 0x282) set(2, i[2] + i[top]);
        if (pc == 0x283) set(10, i[2] + i[11]);
        if (pc == 0x284 && test(top)) jump(0x2dc);
        if (pc == 0x285) set(10, i[10] + 3);
    }
    VUN_INLINE void seam(int pc, bool upper) {
        const int base = upper ? page : 0, start = upper ? 0x2dc : 0x286;
        const int loop = start + 14, done = start + 51;
        const int t = pc - start;
        if (t == 0) next(6, 2);
        if (t == 1) read(4, i[3] + base);
        if (t == 4) index(9, 6, 2);
        if (t < 5) return;
        if (pc == done) return ret();
        if (pc == done + 1) return;
        if (pc > done) {
            const int k = pc >= done + 26 ? 3 : (pc - done - 2) / 8, n = pc - done - 2 - 8 * k;
            if (!n) load(9, i[4 + k] + base);
            if (n == 1) i[1] = flags.status_visible & 2;
            if (n == 2 && !test(1)) jump(loop + k * 9 + 7);
            if (n == 3) index(9, 6, 2);
            if (n == 4 && test(2) == test(10)) jump(done);
            if (n == 5) store(i[2] - 3, 9);
            if (n == 6 && k == 3) set(3, i[3] + 1);
            if (n == 6 + (k == 3)) jump(loop + (k == 3 ? 1 : k * 9 + 10));
            if (n == 7 + (k == 3)) {
                next(6, 2);
                sub(0, 8, lane(10, 3), w);
            }
            return;
        }
        if (pc == done - 1) return index(9, 6, 2);
        const int k = (t - 5) / 9 - 1, n = (t - 5) % 9;
        if (n == 0) next(6, 2);
        if (n == 1) read(8, i[4 + ((k + 1) & 3)] + base, 3);
        if (n == 2) read(4 + ((k + 2) & 3), i[3] + base + (k >= 2), (k + 2) & 3);
        if (n == 3) load(8, i[9] + base);
        if (n == 6) load(7, i[8] + base);
        if (n == 8 && k != 3) index(9, 6, 2);
        if (k < 0) return;
        if (n == 0 || n == 4) sub(0, n == 0 ? 8 : 7, lane(10, 3), w);
        if (n == 4) i[1] = flags.status_visible & 2;
        if (n == 5 && test(1)) jump(done + 2 + k * 8);
        if (n == 7) {
            if (k == 3) set(3, i[3] + 1);
            else if (test(2) == test(10)) jump(done);
        }
        if (n == 8 && k == 3 && test(2) != test(10)) jump(loop);
    }

    // Strip controls have three forms. A positive length appends a tag.
    // Negative lengths change material or switch the output buffer. Zero
    // terminates the packet. Program B flushes pending clipped faces too.
    static constexpr int tags = 0x332, strip_tags = clipped ? 0x22 : 0x5fe;
    VUN_INLINE void size_tag(int n) {
        if (n == 0) set(1, i[12] * 2);
        if (n == 1) set(1, i[1] + i[12]);
    }
    VUN_INLINE void tag_end(int n) {
        if (n == 0) set(5, i[6] + i[1]);
        if (n == 1) append(6, 6);
        if (n == 2) word(i[6] - 1, 0, i[12]);
        if (n == 3) ret();
        if (n == 4) read(12, i[9]);
    }
    VUN_INLINE void material(int n) {
        if (n == 0) set(13, i[13] + i[8]);
        if (n >= 1 && n <= 3) next(28 + n, 13);
        if (n == 4) append(6, 5);
        if (n >= 5 && n <= 7) append(6, n + 24);
        if (n == 8 || n == 9) next(21 + n, 13);
        size_tag(n - 10);
        if (n == 12 || n == 13) append(6, n + 17);
    }
    VUN_INLINE void send(int n) {
        if constexpr (clipped) jump(0x388 + 10 * n);
        else kick(i[1]);
    }
    VUN_INLINE void control(int pc, bool strip) {
        const int start = strip ? strip_tags : tags;
        const int n = pc - start;
        const int count = strip ? 14 : 7;
        const int change = 52 + strip, last = 73 + 3 * strip;
        if (n == -1 || (n == 0 && !strip)) flags.clipflag = 0;
        if (n == 0 && strip) set(7, -1);
        if (n == 1 && test(12) <= 0) jump(start + 11);
        if (n == 2) set(9, i[9] + 1);
        if (n == 3) set(10, i[6]);
        if (n >= 4 && n <= 10) {
            size_tag(n - 4);
            tag_end(n - 6);
        }
        if (n == 11 || n == 12) read(n == 11 ? 1 : 13, i[9] - 1, n - 10);
        if (n == 13 && !test(12)) jump(start + last);
        if (n == 14) read(count, i[10]);
        if (n == 15 && test(1) < 0) jump(start + 37);
        if (n == 16) set(12, i[12] + 128);
        if (n >= 17 && n < 37) {
            material(n - 17);
            if (n == 31) set(10, i[6]);
            tag_end(n - 32);
        }
        if (n == 37 || n == last) index(1, strip ? 24 : 3, strip ? 3 : 0);
        if (n == 38) index(6, 3, 1);
        if (n == 39 || n == last + 1) rotate(3, 3);
        if (n == 40 || n == last + 2) set(count, i[count] + i[11]);
        if (n == 41 && test(13) >= 0) jump(start + change);
        if (n == 42 || n == last + 3) word(i[10], 0, i[count]);
        if (n == 43) send(0);
        if (n == 44) set(10, i[6]);
        if (n == 45 && strip) v[24].s[3] = i[6];
        if (n >= 45 + strip && n < change) {
            size_tag(n - 45 - strip);
            tag_end(n - 47 - strip);
        }
        if (n >= change && n < last) {
            const int j = n - change;
            if (j == 0) set(13, i[13] + i[8]);
            if (j == 1) send(1);
            if (strip && j == 5) v[24].s[3] = i[6];
            else if (j > 1) material(j - 1 - (strip && j > 5));
            if (n == last - 6) set(10, i[6]);
            tag_end(n - last + 5);
        }
        if (n == last + 4 + strip) send(2);
        if (n == last + 5 - strip) load(4, 664);
        if (!clipped && n == last + 5 + strip) stop();
    }

    VUN_INLINE void header_pointers(int n) {
        if (n == 0) read(8, i[top] + 4, 3);
        if (n == 1) read(9, i[top] + 4, 2);
        if (n == 2) read(3, i[top] + 3, 1);
    }
    VUN_INLINE void first_material(int n) {
        if (n == 0 || n == 1) read(12 + n, i[9], n * 2);
        if (n == 2 || n == 3) set(11, (n == 2 ? 0 : i[11]) + (1 << 14));
        if (n == 4) set(12, i[12] + 128);
        if (n == 5) set(13, i[13] + i[8]);
    }
    VUN_INLINE void fetch(int lane, int base) { read(2, i[3] + base, lane & 3); }
    VUN_INLINE void load_point(int r, int base) { load(r, i[4] + base); }
    VUN_INLINE void load_colour(int r, int base) { load(r, i[4] + base + 1); }
    VUN_INLINE void scale_colour(int r) { mul(r, r, vec(4)); }
    VUN_INLINE void clamp_depth(int r, bool high) {
        auto& z = v[r].u[3];
        z = high ? vun::fmin_u(z, v[1].u[2]) : vun::fmax_u(z, v[1].u[1]);
    }
    VUN_INLINE void divide_w(int r) { divide(1, 0, r, 3); }
    VUN_INLINE void outside() { i[1] = (flags.clip_visible & ((1u << 18) - 1)) != 0; }
    VUN_INLINE void bias_uv(int dst, int src, int mask = xyz) { sub(dst, src, lane(2, 2), mask); }
    VUN_INLINE void step_tag(int n) {
        if (n == 0) set(9, i[9] + 1);
        if (n == 1) read(12, i[9]);
    }
    VUN_INLINE void output_limit(int bank, int loop, int tail) {
        const bool last = test(6) == test(5);
        if (bank != 3 && last) jump(tail + (bank + 1) * 2);
        if (bank == 3 && !last) jump(loop);
    }
    VUN_INLINE void next_tag(int offset, int loop, int stride, bool strip = false) {
        if (offset % 2 == 0) jump(strip ? strip_tags - !clipped : tags);
        else set(link, loop + (offset / 2) * stride + (offset > 1 && (stride == 10 || stride == 13)));
    }

    // Already transformed, with an extra clip test for plain fragments.
    VUN_INLINE void plain_header(int n) {
        if (n == 0) {
            header_pointers(0);
            add(25, 0, one(), 4);
        }
        if (n == 1) load(6, 658);
        if (n == 2) load(7, 661);
        if (n == 3) load(5, 660);
        if (n == 4) set(8, i[8] + i[top]);
        if (n == 5) load(29, i[8] + 1, w);
        if (n == 6) flags.clipflag = 0;
        if (n == 7 || n == 8) header_pointers(n - 6);
        if (n == 9) load(8, 662);
        if (n == 10) {
            set(9, i[9] + i[top]);
            add(2, 0, lane(29, 3), 4);
        }
        if (n == 11 && test(top)) jump(0x3f6);
        if (n == 12) {
            index(6, 3, 0);
            add(25, 25, lane(29, 3), 4);
        }
    }
    VUN_INLINE void plain_warm(int n, int base) {
        first_material(n);
        if (n == 6) fetch(0, base);
        if (n >= 7 && n <= 9) next(22 + n, 13);
        if (n == 12 || n == 13) append(6, n == 12 ? 5 : 29);
        if (n == 16 || n == 17) append(6, n + 14);
        if (n == 19 || n == 20) next(n + 10, 13);
        if (n == 24 || n == 25) append(6, n + 5);
        if (n == 28 || n == 29) size_tag(n - 28);
        if (n == 31) set(5, i[6] + i[1]);
        if (n == 32) set(10, i[6]);
        if (n == 36) append(6, 6);
        if (n == 37) word(i[6] - 1, 0, i[12]);
        step_tag(n - 40);
        if (n < 10) return;
        const int k = (n - 10) / 12, phase = (n - 10) % 12;
        if (!phase) read(4, i[2] + base, 3);
        if (phase == 1) load(25, i[2] + base, xy);
        if (phase == 4) load_point(9 + k, base);
        if (phase == 5) load_colour(17 + k, base);
        if (phase == 8) fetch(k + 1, base);
        if (phase == 9) bias_uv(21 + k, 25);
        if (phase == 11) divide_w(9 + k);
        if (k >= 1 && phase == 1) mul(12 + k, 8 + k, vec(8));
        if (k >= 1 && phase == 6) project(8 + k, 8 + k);
        if (k >= 1 && phase == 7) project(20 + k, 20 + k);
        if (n == 34) add(9, 9, vec(7));
        if (n == 37) scale_colour(17);
        if (n == 38) clamp_depth(9, true);
        if (n == 39) clip(13);
    }
    VUN_INLINE void plain_draw(int pc, int base) {
        const int start = base ? 0x3f6 : 0x38f, loop = start + 42, tail = loop + 53;
        if (pc < loop) return plain_warm(pc - start, base);
        if (pc >= tail) return next_tag(pc - tail, loop, 13);
        const int k = (pc - loop - (pc > loop)) / 13;
        const int n = pc - loop - 13 * k - (k != 0);
        const int p0 = 9 + k, p1 = 9 + ((k + 1) & 3), p2 = 9 + ((k + 2) & 3), input = 9 + ((k + 3) & 3);
        if (n == 0) {
            fetch(k + 3, base);
            clamp_depth(p0, false);
        }
        if (n == 1) {
            outside();
            bias_uv(p2 + 12, 25);
        }
        if (n == 2 && !test(1)) jump(pc + 3);
        if (n == 3) divide_w(p2);
        if (n == 2 + (k < 2)) pack(p0 + 8, p0 + 8, 1);
        if (n == 4) add(p0, p0, lane(1, 3), w);
        if (n == 5) {
            read(4, i[2] + base, 3);
            add(p1, p1, vec(7));
        }
        if (n == 6) {
            load(25, i[2] + base, xy);
            mul(p2 + 4, p2, vec(8));
        }
        if (n == 7) append(6, p0 + 12);
        if (n == 8) {
            append(6, p0 + 8);
            pack(p0, p0);
        }
        if (k == 0 && n == 9) set(3, i[3] + 1);
        if (n == (k == 0 ? 9 : 7)) scale_colour(p1 + 8);
        const int t = n - (k == 0);
        if (t == 9) {
            load_point(input, base);
            clamp_depth(p1, true);
        }
        if (t == 10) {
            load_colour(input + 8, base);
            clip(p1 + 4);
        }
        if (t == 11) {
            output_limit(k, loop, tail);
            project(p2, p2);
        }
        if (t == 12) {
            append(6, p0);
            project(p2 + 12, p2 + 12);
        }
    }
    VUN_INLINE void texture_header(int n) {
        if (n == 0) {
            load(5, 660);
            add(13, 0, one(), 4);
        }
        if (n == 1) load(6, 658);
        header_pointers(n - 2);
        if (n == 4) add(13, 13, lane(2, 2), 4);
        if (n == 5) load(7, 661);
        if (n == 6 || n == 7) set(2 + n, i[2 + n] + i[top]);
        if (n == 8 && test(top)) jump(0x4c2);
        if (n == 9) index(6, 3, 0);
    }
    VUN_INLINE void texture_warm(int n, int base) {
        first_material(n);
        if (n >= 6 && n <= 8) next(23 + n, 13);
        if (n == 9 || n == 10) append(6, n == 9 ? 5 : 29);
        if (n == 11) fetch(0, base);
        if (n == 12) append(6, 30);
        if (n == 13 || n == 14) next(16 + n, 13);
        if (n == 18) append(6, 31);
        if (n == 20 || n == 21) append(6, n + 9);
        if (n == 24 || n == 28) size_tag(n == 28);
        if (n == 30) set(5, i[6] + i[1]);
        if (n == 31) set(10, i[6]);
        if (n == 34) append(6, 6);
        if (n == 38) word(i[6] - 1, 0, i[12]);
        step_tag(n - 40);
        if (n < 15) return;
        const int k = (n - 15) / 10, phase = (n - 15) % 10;
        if (phase == 0) read(4, i[2] + base, 3);
        if (phase == 1) load(13, i[2] + base, xy);
        if (phase == 2) fetch(k + 1, base);
        if (phase == 4) load_point(9 + k, base);
        if (phase == 7) load_colour(14 + k, base);
        if (phase == 8) {
            divide_w(9 + k);
            bias_uv(18 + k, 13);
        }
        if (k >= 1 && phase == 2) scale_colour(13 + k);
        if (k >= 1 && phase == 5) project(8 + k, 8 + k);
        if (k >= 1 && phase == 6) project(17 + k, 17 + k);
        if (n == 34) add(9, 9, vec(7));
        if (n == 35) pack(14, 14, 1);
        if (n == 38) clamp_depth(9, false);
    }
    VUN_INLINE void texture_draw(int pc, int base) {
        const int start = base ? 0x4c2 : 0x467, loop = start + 42, tail = loop + 41;
        if (pc < loop) return texture_warm(pc - start, base);
        if (pc >= tail) return next_tag(pc - tail, loop, 10);
        if (pc == loop) return set(3, i[3] + 1);
        const int k = (pc - loop - 1) / 10, n = (pc - loop - 1) % 10;
        const int a = 9 + k, b = 9 + ((k + 1) & 3), c = 9 + ((k + 2) & 3);
        if (n == 0) {
            load_colour(c + 5, base);
            clamp_depth(a, true);
        }
        if (n == 1) {
            divide_w(c);
            bias_uv(c + 9, 13);
        }
        if (n == 2) {
            append(6, a + 9);
            add(b, b, vec(7));
        }
        if (n == 3) {
            read(4, i[2] + base, 3);
            pack(b + 5, b + 5, 1);
        }
        if (n == 4) {
            load(13, i[2] + base, xy);
            pack(a, a);
        }
        if (n == 5) {
            fetch(k, base);
            scale_colour(c + 5);
        }
        if (n == 6) {
            append(6, a + 5);
            clamp_depth(b, false);
        }
        if (n == 7) load_point(9 + ((k + 3) & 3), base);
        if (n == 8) {
            output_limit(k, loop, tail);
            project(c, c);
        }
        if (n == 9) {
            append(6, a);
            project(c + 9, c + 9);
        }
    }

    VUN_INLINE void detail_header(int n) {
        if (n == 0) load(5, 660);
        if (n == 1) load(6, 658);
        if (n == 2) load(25, 661);
        if (n == 3 || n == 4) load(n - 2, 653 + n);
        header_pointers(n - 5);
        if (n >= 8 && n <= 11) load(n - 1, i[top] + n - 3);
        if (n == 12 || n == 13) set(n - 4, i[n - 4] + i[top]);
        if (n == 14 && test(top)) jump(0x595);
        if (n == 15) index(6, 3, 0);
    }
    VUN_INLINE void detail_axis(int r, int n) {
        if (n == 0) mul(acc, 10, one());
        if (n >= 1 && n <= 3) madd(n == 3 ? r : acc, n + 6, lane(r, n - 1));
    }
    VUN_INLINE void detail_warm(int n, int base) {
        if (!n) {
            fetch(0, base);
            for (int j = 0; j < 4; ++j) v[24].u[j] = vun::fmax_u(v[0].u[j], v[0].u[3]);
        }
        if (n >= 1 && n <= 7 && n != 4) first_material(n - 1 - (n > 4));
        if (n == 4) load(23, i[2] + base);
        if (n == 8) index(4, 23);
        if (n == 9 || n == 10 || n == 14) next(n == 14 ? 31 : 20 + n, 13);
        if (n == 16 || n == 17) append(6, n == 16 ? 5 : 29);
        if (n == 18 || n == 21) next(n == 18 ? 29 : 30, 13);
        if (n == 20 || n == 22 || n == 23) append(6, n == 20 ? 30 : n == 22 ? 31 : 29);
        if (n == 29) append(6, 30);
        if (n == 31 || n == 33) size_tag(n == 33);
        if (n == 34) set(5, i[6] + i[1]);
        if (n == 35) set(10, i[6]);
        if (n == 41) set(3, i[3] + 1);
        if (n == 43) append(6, 6);
        if (n == 45) word(i[6] - 1, 0, i[12]);
        step_tag(n - 46);
        if (n < 11) return;
        const int k = n < 24 ? 0 : n < 36 ? 1 : 2;
        const int j = n - (k ? 12 + k * 12 : 11), r = 11 + k;
        if (j == 0) fetch(k + 1, base);
        if (j == 1) load_point(r, base);
        if (j == 2) load_colour(r + 4, base);
        if (j == 3) {
            if (k) divide_w(r - 1);
            bias_uv(r + 8, 23, xy);
        }
        if (j == 4) load(23, i[2] + base);
        if (j == 5) unpack(r, r);
        if (j == 7) detail_axis(r, 0);
        if (j == 8) index(4, 23);
        if (j >= 9 + !k) detail_axis(r, j - 8 - !k);
        if (k && j == 6) v[r + 7].u[2] = v[24].u[2];
        if (n == 36) project(11, 11);
        if (n == 37) project(19, 19);
        if (n == 40) add(11, 11, vec(25));
        if (n == 44) clamp_depth(11, false);
    }
    VUN_INLINE void detail_draw(int pc, int base) {
        const int start = base ? 0x595 : 0x52d, loop = start + 48, tail = loop + 48;
        if (pc < loop) return detail_warm(pc - start, base);
        if (pc >= tail) return next_tag(pc - tail, loop, 12);
        const int k = (pc - loop) / 12, n = (pc - loop) % 12;
        const int a = 11 + k, b = 11 + ((k + 1) & 3), c = 11 + ((k + 2) & 3), d = 11 + ((k + 3) & 3);
        if (n == 0) {
            fetch(k, base);
            project(b, b);
        }
        if (n == 1) {
            load_point(d, base);
            project(b + 8, b + 8);
        }
        if (n == 2) {
            load_colour(d + 4, base);
            clamp_depth(a, true);
        }
        if (n == 3) {
            divide_w(c);
            bias_uv(d + 8, 23, xy);
        }
        if (n == 4) {
            load(23, i[2] + base);
            add(b, b, vec(25));
        }
        if (n == 5) {
            if (k == 3) set(3, i[3] + 1);
            unpack(d, d);
        }
        if (n == 6) {
            append(6, a + 8);
            pack(a, a);
        }
        if (n == 7) append(6, a + 4);
        if (n == 8) {
            index(4, 23);
            clamp_depth(b, false);
        }
        if (n == 9) v[c + 8].u[2] = v[24].u[2];
        if (n == 10) output_limit(k, loop, tail);
        if (n == 11) append(6, a);
        if (n == 7 || n >= 9) detail_axis(d, n == 7 ? 0 : n - 8);
    }

    static constexpr int first_strip = clipped ? 0x86 : 0x661, second_strip = clipped ? 0x1b6 : 0x6d6;
    static constexpr int stride = clipped ? 14 : 15;
    VUN_INLINE void strip_header(int pc) {
        const int n = pc - strips;
        if (clipped) {
            if (n == 0) header_pointers(0);
            if (n == 1) load(2, 665);
            if (n == 2) load(5, 660);
            if (n == 3) load(6, 658);
            if (n == 4) set(8, i[8] + i[top]);
            if (n == 5) load(11, 662);
            if (n == 6) load(29, i[8] + 1, w);
            if (n == 7) load(10, 661);
            if (n == 8 || n == 9) header_pointers(n - 7);
            if (n == 10) add(25, 29, lane(0, 1), w);
            if (n == 11) add(28, 28, lane(29, 3), 4);
        } else {
            if (n == 0) load(2, 657);
            if (n == 1) load(5, 660);
            if (n == 2) load(6, 658);
            if (n == 3 || n == 4) load(7 + n, 658 + n);
            if (n == 5) {
                load(1, 656);
                add(28, 28, lane(2, 2), 4);
            }
            header_pointers(n - 6);
            if (n == 9) flags.clipflag = 0;
        }
        if (n == 1) add(28, 0, one(), 4);
        const int j = pc - first_strip + 4;
        if (j == -1) set(7, -1);
        if (j < 0) return;
        if (j == 0 || j == 1 || j == 3) load(j == 0 ? 4 : j == 1 ? 7 : 8, i[top] + 5 + j - (j == 3));
        if (j == 2 && test(top)) jump(second_strip);
        mul(16 + j, 0, one());
    }
    VUN_INLINE void strip_uv(int r) { sub(r, 28, clipped ? lane(25, 3) : lane(2, 2), xyz); }
    VUN_INLINE void strip_matrix(int r, int n) {
        if (n == 0) mul(acc, 9, one());
        if (n == 1) madd(acc, 4, lane(r, 0));
        if (n == 2) madd(acc, 7, lane(r, 1));
        if (n == 3) madd(r, 8, lane(r, 2));
    }
    VUN_INLINE void strip_warm(int n, int base) {
        if (!n) fetch(0, base);
        if (n == 1) load(9, i[top] + 8);
        if (n == 2) {
            if (clipped) load(1, 656);
            else set(8, i[8] + i[top]);
        }
        if (n == 3) set(9, i[9] + i[top]);
        if (n == 4 || n == 16 || n == 31 || n == 45) load(28, i[2] + base, xy | w);
        if (n == 5) index(6, 3, 0);
        if (n == 6 || n == 7) first_material(n - 6);
        if (n == 8 || n == 23 || n == 37) index(4, 28);
        if (n == 8 || n == 21 || n == 35) strip_uv(n == 8 ? 24 : n == 21 ? 25 : 26);
        if (n == 9 || n == 10) first_material(n - 7);
        if (n == 11 || n == 26 || n == 40) fetch(n == 11 ? 1 : n == 26 ? 2 : 3, base);
        if (n == 12 || n == 27 || n == 41) load_point(n == 12 ? 12 : n == 27 ? 13 : 14, base);
        if (n == 13 || n == 28 || n == 42) load_colour(n == 13 ? 20 : n == 28 ? 21 : 22, base);
        if (n == 14 || n == 15) first_material(n - 10);
        if (n == 16 || n == 31 || n == 45) {
            const int r = n == 16 ? 12 : n == 31 ? 13 : 14;
            unpack(r, r);
        }
        if (n == 17) v[24].s[3] = i[6];
        if (n >= 18 && n <= 20) next(n + 11, 13);
        if (n == 21 || n == 22) append(6, n == 21 ? 5 : 29);
        if (n == 24 || n == 25) append(6, n + 6);
        if (n == 29 || n == 30) next(n, 13);
        if (n == 33 || n == 34) append(6, n - 4);
        size_tag(n - 35);
        if (n == 38) set(5, i[6] + i[1]);
        if (n == 39) set(10, i[6]);
        if (n == 43) append(6, 6);
        if (n == 44) word(i[6] - 1, 0, i[12]);
        step_tag(n - 47);
        if (n == 22 || n == 36) strip_matrix(n == 22 ? 12 : 13, 0);
        if (n == 24 || n == 38) strip_matrix(n == 24 ? 12 : 13, 1);
        if (n == 27 || n == 28 || n == 41 || n == 42) strip_matrix(n < 29 ? 12 : 13, n < 29 ? n - 25 : n - 39);
        if (n == 32 || n == 46) {
            const int r = n == 32 ? 12 : 13;
            divide_w(r);
            mul(r + 4, r, vec(11));
        }
        if (n == 39 || n == 40) project(n == 39 ? 12 : 24, n == 39 ? 12 : 24);
        if (n == 43) add(12, 12, vec(10));
        if (n == 47) clamp_depth(12, true);
        if (n == 48) clip(16);
    }
    VUN_INLINE void strip_draw(int pc, int base) {
        const int start = base ? second_strip : first_strip, loop = start + 49, tail = loop + stride * 4;
        if (pc < loop) return strip_warm(pc - start, base);
        if (pc >= tail) return next_tag(pc - tail, loop, stride, true);
        const int k = (pc - loop) / stride, phase = (pc - loop) % stride;
        const int a = 12 + k, b = 12 + ((k + 1) & 3), c = 12 + ((k + 2) & 3), d = 12 + ((k + 3) & 3);
        if (phase == 0) {
            if (k == 0) set(3, i[3] + 1);
            strip_uv(d + 12);
        }
        if (phase == 1) {
            set(7, i[7] + 1);
            strip_matrix(c, 0);
        }
        if (phase == 2) {
            index(4, 28);
            clamp_depth(a, false);
        }
        if (phase == 3) {
            outside();
            strip_matrix(c, 1);
        }
        if (phase == 4) {
            if (clipped && test(1)) jump((base ? 0x227 : 0x11e) + 38 * k);
            if (!clipped && !test(1)) jump(pc + 3);
            project(b, b);
        }
        if (phase == 5) {
            fetch(k, base);
            project(b + 12, b + 12);
        }
        if (!clipped && phase == 6) add(a, a, lane(1, 3), w);
        const int n = phase + clipped;
        if (n == 7) {
            load_point(d, base);
            strip_matrix(c, 2);
        }
        if (n == 8) {
            load_colour(d + 8, base);
            strip_matrix(c, 3);
        }
        if (n == 9) {
            append(6, a + 12, k ? all : xyz);
            add(b, b, vec(10));
        }
        if (n == 10) {
            append(6, a + 8);
            pack(a, a);
        }
        if (n == 11) {
            load(28, i[2] + base, xy | w);
            unpack(d, d);
        }
        if (n == 12) {
            divide_w(c);
            mul(c + 4, c, vec(11));
        }
        if (n == 13) {
            output_limit(k, loop, tail);
            clamp_depth(b, true);
        }
        if (n == 14) {
            append(6, a);
            clip(b + 4);
        }
    }

    template <int pc> VUN_INLINE void regular() {
        if constexpr (pc < 0x5d) counts(pc);
        else if constexpr (pc < morph) raw(pc);
        else if constexpr (pc < 0xa0) transition(pc, false);
        else if constexpr (pc < 0xf9) shared(pc, false);
        else if constexpr (pc < 0xfb) {
            if constexpr (pc == 0xf9) ret();
        } else if constexpr (pc < 0x154) shared(pc, true);
        else if constexpr (pc < split) {
            if constexpr (pc == 0x154) ret();
        } else if constexpr (pc < 0x16e) transition(pc, true);
        else if constexpr (pc < seams) stitch(pc, pc >= 0x1f3);
        else if constexpr (pc < 0x286) seam_start(pc);
        else if constexpr (pc < tags) seam(pc, pc >= 0x2dc);
        else if constexpr (pc < plain) control(pc, false);
        else if constexpr (pc < 0x38f) plain_header(pc - plain);
        else if constexpr (pc < textured) plain_draw(pc, pc < 0x3f6 ? 0 : page);
        else if constexpr (pc < 0x467) texture_header(pc - textured);
        else if constexpr (pc < detail) texture_draw(pc, pc < 0x4c2 ? 0 : page);
        else if constexpr (pc < 0x52d) detail_header(pc - detail);
        else if constexpr (pc < strip_tags - 1) detail_draw(pc, pc < 0x595 ? 0 : page);
        else if constexpr (pc < strips) control(pc, true);
        else if constexpr (pc < first_strip) strip_header(pc);
        else if constexpr (pc < 0x74b) strip_draw(pc, pc < second_strip ? 0 : page);
        else add(0, 0, lane(0, 0));
    }
    static constexpr Layout layout{true};
    // A clipped triangle temporarily borrows the other packet buffer.
    VUN_INLINE void save_state(int n, bool saving) {
        const int address = n == 0 ? 1022 : n == 1 ? 1021 : 1020 + (n - 2) / 4;
        const int channel = n == 0 ? 1 : n == 1 ? 2 : (n - 2) % 4;
        const int r = n == 0 ? (saving ? 13 : 14) : n == 7 ? 12 : n + 4;
        if (saving) word(address, channel, i[r]);
        else read(r, address, channel);
    }
    VUN_INLINE void pause(int n) {
        if (n == 0 || n == 1) set(14, i[n ? 14 : 7] + (1 << 14));
        if (n >= 2 && n <= 9) save_state(n - 2, true);
        if (n == 10) word(i[10], 0, i[14]);
        if (n == 11) load(6, 659);
        if (n == 12) jump(0x3a6);
        if (n == 13) index(11, 3, 1);
        if (n == 14 || n == 15) set(1, (n == 14 ? 0 : i[1]) + (1 << 14));
        if (n == 16) store(i[11], 6);
        if (n == 17) ret();
        if (n == 18) word(i[11], 0, i[1]);
    }
    VUN_INLINE void resume(int n) {
        if (n < 8) save_state(n, false);
        if (n == 8) load(6, 658);
        if (n == 9) index(11, 3, 1);
        if (n == 10) set(1, i[6] - 4);
        if (n == 11) set(14, i[14] - i[7]);
        if (n == 12) set(14, i[14] + 1);
        if (n == 13) jump(0x3b0);
        if (n == 14) v[24].s[3] = i[1];
        if (n == 15) set(10, i[1]);
        if (n == 16) store(i[1], 6);
        if (n == 17) word(i[1], 0, i[14]);
        if (n == 18) ret();
        if (n == 19) set(7, 1);
    }
    VUN_INLINE void guard(int pc, int base) {
        const int t = pc - (base ? 0x227 : 0x11e), k = t / 38, n = t % 38;
        const int after = (base ? 0x1ed : 0xbd) + 14 * k;
        if (n < 3) mul(29 + n, 16 + ((k + n + 2) & 3), vec(2));
        if (n == 0) set(1, i[7] - 2);
        if (n == 1) word(1021, 3, i[15]);
        if (n == 2 && test(1) < 0) jump(after);
        if (n == 3) add(12 + k, 12 + k, lane(1, 3), w);
        if (n >= 4 && n <= 6) clip(29 + n - 4);
        if (n == 7) set(11, (1 << 6) - 1);
        if (n >= 8 && n <= 10) i[n == 8 ? 1 : n + 4] = flags.clip_visible & 0xfff;
        if (n >= 11 && n <= 13) {
            set(1, i[1] & i[n == 13 ? 11 : n + 2]);
            clip(16 + ((k + n - 9) & 3));
        }
        if (n == 14 || n == 16 || n == 35 || n == 37) set(11, (n == 14 || n == 35 ? 0 : i[11]) + (1 << 14));
        if (n == 15 && test(1)) jump(after);
        if (n == 17) read(13, i[10]);
        if (n == 18) call(pc, 0xf7);
        if (n == 19) index(1, 24);
        if (n == 20) read(14, i[3] + base - 2 + (k >= 2), (k + 2) & 3);
        if (n == 21 || n == 22 || n == 23 || n == 25 || n == 26) {
            const int j = n <= 22 ? 0 : n == 26 ? 2 : 1;
            const int colour = n == 22 || n == 25;
            store(i[11] + 28 + j * 3 + colour, 16 + ((k - j) & 3) + colour * 4);
        }
        if (n == 24) read(13, i[14] + base, 3);
        if (n == 27) read(1, i[3] + base - 1, k);
        if (n == 28) load(29, i[13] + base + 1);
        if (n == 29) call(pc, base ? 0x2c6 : 0x2bf);
        if (n == 30) read(13, i[3] + base - 1 - (k == 0), (k + 3) & 3);
        if (n == 31) call(pc, 0x10a);
        if (n == 33) read(15, 1021, 3);
        if (n == 34) index(4, 28);
        if (n == 36) jump(after);
        if (pc == 0x1b5) add(15, 15, lane(1, 3), w);
    }
    VUN_INLINE void gather(int n) {
        const int phase = n % 7;
        if (phase < 3) store(i[11] + 45 + phase, 16 + phase);
        else if (phase == 5) jump(0x2cd);
        else {
            const int j = phase == 6 ? 2 : phase - 3;
            load(16 + j, i[j == 0 ? 1 : 12 + j] + (n >= 7 ? page : 0), xy);
            if (j) add(15 + j, 0, one(), 4);
        }
    }
    VUN_INLINE void polygon(int pc) {
        const int n = pc - 0x2cd;
        if (n == 0) add(18, 0, one(), 4);
        if (n < 3) store(i[11] + 42 + n, 20 + n);
        if (n == 3 || n == 4) load(20 + n - 3, i[11] + 29 + (n - 3) * 3);
        if (n >= 3 && n <= 5) sub(13 + n, 13 + n, lane(25, 3), xy);
        if (n == 5 || n == 6 || n == 10) {
            const int j = n == 10 ? 2 : n - 5;
            store(i[11] + 39 + j, 12 + j);
        }
        if (n >= 7 && n <= 9) {
            store(i[11] + 30 + (n - 7) * 3, n + 9);
            unpack(n + 13, n == 9 ? 29 : n + 13);
        }
        if (n >= 11 && n <= 13) store(i[11] + 29 + (n - 11) * 3, n + 9);
        if (n == 14) set(14, i[11] + 1);
        if (n == 15) load(31, 663);
        if (n == 16) word(1022, 0, i[15]);
        if (n == 17) set(4, 0);
        if (n >= 18 && n <= 23) {
            if (n % 2) set(6, i[11] + 28 + 3 * ((n - 19) / 2));
            else call(pc, layout.start);
        }
        if (n == 24) jump(layout.close);
    }
    VUN_INLINE void emit(int n) {
        if (n < 3) load(layout.vertex(n), i[6] + n);
        if (n == 3) set(4, i[4] + 1);
        if (n == 5) {
            reciprocal(12);
            mul(12, 12, vec(31));
        }
        if (n == 6) pack(20, 20, 1);
        if (n == 8) set(14, i[14] + 3);
        if (n == 9) {
            wait_q();
            project(16, 16);
        }
        if (n == 10) {
            store(i[14] - 2, 20);
            project(12, 12);
        }
        if (n == 11) add(12, 12, vec(10));
        if (n == 12 || n == 13) clamp_depth(12, n == 13);
        if (n == 14) {
            store(i[14] - 3, 16);
            pack(12, 12);
        }
        if (n == 15) store(i[14] - 1, 12);
        pop_edge(n - 16, layout);
    }
    VUN_INLINE void restore(int pc) {
        close_edges(pc, layout);
        if (pc == 0x364) word(i[11], 0, i[4]);
        if (pc == 0x365) read(15, 1022);
        if (pc == 0x366 || pc == 0x367) load(29 + pc - 0x366, i[11] + 37 + pc - 0x366);
        if (pc >= 0x368 && pc < 0x371) {
            const int n = pc - 0x368;
            load(layout.vertex(n / 3) + n % 3, i[11] + 39 + n);
        }
        if (pc == 0x371) ret();
        if (pc == 0x372) load(31, i[11] + 48);
    }
    VUN_INLINE void flush(int t) {
        const int k = t / 10, n = t % 10, r = k == 4 ? 10 : 1;
        if (n == 1) kick(i[k == 4 ? 11 : 1]);
        if (n == 3) set(r, 670);
        if (n == 7) kick(i[r]);
        if (n == 8) {
            if (k == 2) stop();
            else jump(k == 0 ? 0x4f : k == 1 ? 0x5a : k == 3 ? 0x105 : 0x119);
        }
    }
    template <int pc> VUN_INLINE void clipped_draw() {
        if constexpr (pc < strips) control(pc, true);
        else if constexpr (pc < first_strip) strip_header(pc);
        else if constexpr (pc < 0xf7) strip_draw(pc, 0);
        else if constexpr (pc < 0x10a) pause(pc - 0xf7);
        else if constexpr (pc < 0x11e) resume(pc - 0x10a);
        else if constexpr (pc < second_strip) guard(pc, 0);
        else if constexpr (pc < 0x227) strip_draw(pc, page);
        else if constexpr (pc < 0x2bf) guard(pc, page);
        else if constexpr (pc < 0x2cd) gather(pc - 0x2bf);
        else if constexpr (pc < layout.start) polygon(pc);
        else if constexpr (pc < 0x31b) clip_plane(pc, layout);
        else if constexpr (pc < layout.close) emit(pc - 0x31b);
        else if constexpr (pc < distances) restore(pc);
        else if constexpr (pc < layout.interpolate) plane_distance(pc - distances, layout);
        else if constexpr (pc < 0x388) interpolate_edge(pc - layout.interpolate, layout);
        else flush(pc - 0x388);
    }
    static constexpr auto boundaries() {
        draw::Boundaries<end> b;
        for (int pc = 0; pc <= setup; pc += 2) b.add({pc});
        if constexpr (!clipped) {
            b.add({transform, 0x52, 0x57,  0x5d,  0x70,  0x76,  0x7c,  0x82,  0x88,  morph, 0x90, 0x93,
                   0x99,      0x9b, split, 0x15c, 0x160, 0x166, 0x169, seams, 0x27d, 0x281, 0x283});
            for (int entry : {0xa0, 0xfb}) b.add({0, 25, 41, 57, 73, 89}, entry);
            for (int entry : {0x16e, 0x1f3}) {
                b.add({0, 103}, entry);
                for (int k = 0; k < 4; ++k) {
                    b.add({0, 15}, entry + 23 + k * 20);
                    b.add({0, 5}, entry + 105 + k * 7);
                }
            }
            for (int entry : {0x286, 0x2dc}) {
                b.add({0, 14, 15, 51}, entry);
                for (int k = 0; k < 4; ++k) {
                    b.add({0, 1, 7}, entry + 14 + k * 9);
                    b.add({0, 4, 6}, entry + 53 + k * 8);
                }
            }
            b.add({tags, 0x335, 0x33d, 0x341, 0x343, 0x357, 0x35d, 0x366, 0x37b, plain, textured, detail, strip_tags - 1});
            for (int entry : {0x38f, 0x3f6, 0x467, 0x4c2, 0x52d, 0x595}) {
                const bool raw = entry >= detail;
                const int width = raw ? 12 : entry < textured ? 13 : 10;
                const int loop = entry + (raw ? 48 : 42), tail = loop + width * 4 + !raw;
                b.add({entry});
                for (int k = 0; k < 4; ++k) {
                    const int row = loop + k * width + (k && !raw);
                    b.add({row, tail + 2 * k});
                    if (entry < textured) b.add({4, 5}, row);
                }
            }
        } else {
            b.add({0xf7,
                   0x105,
                   0x10a,
                   0x119,
                   0x2bf,
                   0x2c6,
                   0x2cd,
                   0x2e1,
                   0x2e3,
                   0x2e5,
                   0x2e7,
                   0x2e8,
                   0x2e9,
                   0x2ed,
                   0x2f1,
                   0x2f3,
                   0x2f9,
                   0x2fb,
                   0x2fd,
                   0x303,
                   0x305,
                   0x307,
                   0x309,
                   0x30e,
                   0x310,
                   0x312,
                   0x31b,
                   0x32b,
                   0x32d,
                   0x331,
                   0x333,
                   0x334,
                   0x33a,
                   0x33c,
                   0x33e,
                   0x344,
                   0x346,
                   0x348,
                   0x34f,
                   0x351,
                   0x353,
                   0x35a,
                   0x35b,
                   0x360,
                   0x362,
                   0x365,
                   layout.interpolate,
                   0x388,
                   0x392,
                   0x39c,
                   0x3a6,
                   0x3b0});
            for (int k = 0; k < 6; ++k) b.add({distances + 2 * k});
            for (int entry : {0x11e, 0x227})
                for (int k = 0; k < 4; ++k) b.add({0, 4, 17, 20, 31, 33}, entry + k * 38);
        }
        b.add({0, 3, 11, 15, 17, 37, 43, 53, 76}, strip_tags);
        if constexpr (clipped) b.add({0x4f, 0x5a, 0x75});
        b.add({strips, int(end)});
        for (int entry : {first_strip, second_strip}) {
            b.add({entry});
            for (int k = 0; k < 4; ++k) {
                const int row = entry + 49 + stride * k;
                b.add({row, row + 6, entry + 49 + 4 * stride + 2 * k});
                if (!clipped) b.add({row + 7});
            }
        }
        if (!clipped) b.add({0x74b});
        return b;
    }
    template <int pc> VUN_INLINE void stage() {
        if constexpr (pc < idle) dispatch(pc);
        else if constexpr (pc < setup + (clipped ? 26 : 7)) init(pc - setup);
        else if constexpr (!clipped) regular<pc>();
        else clipped_draw<pc>();
    }
};
} // namespace
bool world_tfrag_a_step(VUState& s, VuPipe& p) {
    return draw::step<Terrain<false>>(s, p);
}
bool world_tfrag_b_step(VUState& s, VuPipe& p) {
    return draw::step<Terrain<true>>(s, p);
}
bool world_tfrag_a_fast(VUState& s, VuPipe& p) {
    return draw::batch<Terrain<false>>(s, p);
}
bool world_tfrag_b_fast(VUState& s, VuPipe& p) {
    return draw::batch<Terrain<true>>(s, p);
}
} // namespace rac1
