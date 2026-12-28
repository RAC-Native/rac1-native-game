// A tie class supplies two GIF packet templates, a strip list, and two
// streams of vertices. The second stream also carries a morph delta.
#include <game/ovl/world_vu1.h>
#include <game/ovl/vu1_polygon.h>

namespace rac1 {
namespace {

template <bool clipped> struct Tie : draw::Polygon {
    static constexpr int setup = clipped ? 0x1d : 0xb;
    static constexpr int textures = clipped ? 0x28 : 0x15;
    static constexpr int simple = textures + 49;
    static constexpr int morph = clipped ? 0x76 : 0x5f;
    static constexpr int ranges = clipped ? 0x9c : 0x83;
    static constexpr int instance = clipped ? 0xa9 : 0x8f;
    static constexpr int reset = clipped ? 0x646 : 0x3d0;
    static constexpr int data = 50;
    static constexpr int buffer = 21, bases = 22, bias = 23;

    VUN_INLINE void begin(int pc) {
        if (pc == 0) jump(instance);
        if (pc == 1) rotate(buffer, buffer);
        if (pc == 2) jump(reset);
        if (pc == 4) {
            if (clipped) stop();
            else jump(reset + 7);
        }
        if (pc == 6) jump(setup);
        if (pc == 7) {
            set(2, 0);
            sub(buffer, bias, lane(buffer, 0), 5);
        }
        const int base = clipped ? 970 : 968;
        if (pc == 8) load(buffer, base + 1);
        if (pc == 9) {
            load(bias, base, 5);
            if (!clipped) stop();
        }
        if (pc == 10) load(bases, base + 2);
        // Link the six clip buffers to their continuation points.
        if (pc >= 11 && pc < 17) store(976 + 7 * (pc - 11), 0);
        if (pc >= 17) {
            const int n = (pc - 17) / 2;
            if (pc % 2) set(1, 0x6d7 + 2 * n);
            else word(976 + 7 * n, 2, i[1]);
            if (n == 5 && pc % 2) stop();
        }
    }

    VUN_INLINE void header(int n) {
        if (n == 0) load(1, 966, xyz);
        if (n == 1) set(4, 0);
        if (n == 2) next(7, 2);
        if (n == 3) index(6, buffer, 1);
        if (n == 4) sub(buffer, buffer, lane(buffer, 1), 5);
        if (n >= 4 && n <= 9 && n != 8) next(n - 2 - (n > 8), 2);
        if (n == 8) index(5, buffer, 0);
        if (n == 9) sub(1, 1, vec(1), w);
        if (n == 10) set(1, 969);
    }

    VUN_INLINE void offset_pair(int n) {
        if (!n) set(3, i[4] + i[5]);
        if (n == 1) set(4, i[4] + i[6]);
    }
    VUN_INLINE void texture(int n) {
        offset_pair(n);
        if (n >= 2 && n < 14) append(3 + (n - 2) / 6, 1 + (n - 2) % 6);
        if (n == 14) index(4, 7, 0);
        if (n >= 15 && n < 20) next(2 + n - 15, 2);
        if (n == 20 && test(4) > 0) jump(textures);
        if (n == 21)
            for (int l = 0; l < 3; ++l) v[7].u[l] = v[7].u[l + 1];
    }

    VUN_INLINE void strip(int n) {
        if (!n) index(9, 2);
        if (n == 1) {
            set(2, i[2] - 2);
            sub(7, 7, vec(7), w);
        }
        if (n == 2 || n == 15) read(7, i[2]);
        if (n == 3 || n == 16) read(4, i[2], 2);
        if (n == 4 || n == 10) set(9, i[9] - 1);
        if (n == 5) load(7, 967, xyz);
        if (n == 6 && !test(9)) jump(textures + 41);
        if (n == 7 || n == 18) set(2, i[2] + 1);
        if (n == 17 && test(9)) jump(textures + 30);
        // Set the end bit in the last tag, then fill both destinations.
        if (n == 19 || n == 20) set(7, i[7] + (1 << 14));
        offset_pair(n - (n < 19 ? 8 : 21));
        const int part = n - (n < 19 ? 11 : 23);
        if (part >= 0 && part < 4) {
            const int out = 3 + part / 2;
            if (part % 2 == 0) store(i[out], 7);
            else word(i[out], 0, i[7]);
        }
    }

    // Three banks allow one vertex to be read, one unpacked and one written
    // in the same iteration. The last two lookahead records are padding.
    static constexpr int src = clipped ? 11 : 5, dst = clipped ? 2 : 8;
    static constexpr int simple_end = clipped ? 12 : 6, morph_end = clipped ? 13 : 7;
    static constexpr int pos = clipped ? 6 : 5, uv = clipped ? 12 : 15;
    VUN_INLINE void texcoord(int r, bool slot) { unpack(r, r, slot ? 1.0f : 1.0f / 4096.0f, slot ? w : xyz); }
    VUN_INLINE void unpack_simple(int pc) {
        const int n = pc - simple;
        if (n == 0) index(simple_end, 4, 0);
        if (clipped) {
            if (n == 1) index(morph_end, 4, 1);
            if (n == 2) set(src, data);
            if (n == 3) set(simple_end, i[simple_end] + data);
            if (n == 4 || n == 5) next(n == 4 ? pos : uv, src);
        } else {
            if (n == 1 || n == 2) load(n == 1 ? pos : uv, data + n - 1);
            if (n == 3) set(src, data + 2);
            if (n == 4) set(simple_end, i[simple_end] + data);
        }
        const int start = morph - 20;
        if (pc == start - 1) unpack(pos, pos);
        if (pc < start) return;
        const int pass = (pc - start) / 5, phase = (pc - start) % 5;
        const int load_bank = (pass + 1) % 3, save_bank = (pass + 2) % 3;
        if (phase < 2) {
            next((phase ? uv : pos) + load_bank, src);
            texcoord(uv + pass % 3, phase);
        }
        if (pass && phase == 2) store(i[src] - 5, uv + save_bank);
        if (phase == 3 && (test(src) == test(simple_end)) != (pass == 3)) jump(pass == 3 ? start + 5 : morph);
        if (phase == 4) {
            if (pass) store(i[src] - 6, pos + save_bank);
            else if (!clipped) index(morph_end, 4, 1);
            unpack(pos + load_bank, pos + load_bank);
        }
    }
    static constexpr int component(int n, int bank) { return (n == 0 ? 9 : n == 1 ? pos : uv) + bank; }
    VUN_INLINE void unpack_morph(int pc) {
        const int n = pc - morph;
        if (!n) set(src, i[src] - 4);
        if (n == 1) set(morph_end, i[morph_end] + i[src]);
        if (n == 2) set(dst, i[src]);
        if (n < 3) return;
        const int warmup = clipped ? 7 : 6;
        const int pass = n < 3 + 2 * warmup ? (n - 3) / warmup : 2 + (n - 3 - 2 * warmup) / 7;
        const int phase = n - 3 - (pass < 2 ? pass * warmup : 2 * warmup + (pass - 2) * 7);
        const int last = pass < 2 ? warmup - 1 : 6;
        const int bank = pass % 3;
        if (phase < 3) {
            next(component(phase, bank), src);
            if (pass) {
                const int prev = (pass + 2) % 3;
                if (!phase) unpack(pos + prev, pos + prev);
                else texcoord(uv + prev, phase == 1);
            }
        }
        if (pass >= 2 && (phase == 3 || phase == 4 || phase == 6))
            append(dst, component(phase == 6 ? 2 : phase - 3, (pass + 1) % 3));
        if (phase == last - 1 && (test(src) == test(morph_end)) != (pass == 4)) jump(pass == 4 ? ranges - 21 : ranges);
        if (phase == last) unpack(9 + bank, 9 + bank);
    }

    VUN_INLINE void lists(int n) {
        if (n < 2) index(n ? 14 : 5, 2, n);
        if (n >= 2 && n <= 5) index(n == 2 ? 4 : n + 3, 3, n - 2);
        if (n == 6) set(15, 0);
        if (n == 7) index(3, bases, 0);
        if (n == 8) set(2, data);
        if (clipped && n == 9) kick(i[1]);
        if (n == 9 + clipped) rotate(buffer, buffer);
        if (n == 10 + clipped) stop();
        if (n >= 10 + clipped) v[bias].s[n == 10 + clipped ? 1 : 3] = 0;
    }

    VUN_INLINE void swap(int n) {
        if (n < 2) index(n ? 12 : 1, bias, n ? 3 : 1);
        if (n == 2) rotate(bases, bases);
        if (n == 3) set(2, data);
        if (n == 4) set(1, i[1] + i[15]);
        if (n == 5) v[bias].s[1] = i[12];
        if (n == 6) index(3, bases, 0);
        if (n == 5 || n == 7) stop();
    }

    // Four consecutive vertices share a qword of palette indices. The
    // unclipped path can reuse each transformed position two vertices later.
    struct Vertex {
        int bank, point, tint, st, clip, screen;
        constexpr explicit Vertex(int k)
            : bank(k & 3), point(5 + bank), tint((clipped ? 13 : 11) + bank), st(tint + 4), clip(9 + (clipped ? bank : bank & 1)),
              screen(clipped ? clip : 19 + (bank & 1)) {}
    };
    static constexpr int stream = 2, palette = 3, slot = 12, extra = 13;
    static constexpr int lead = clipped ? 0x18 : 0;
    static constexpr int submit_start = 0x3bc + lead;
    static constexpr int primary = 0xaf + lead, duplicate = 0x144 + lead, blend = 0x219 + lead;
    VUN_INLINE void translation() { mul(acc, 4, one()); }
    VUN_INLINE void axis(Vertex a, int n) { madd(n == 2 ? a.clip : acc, n + 1, lane(a.point, n)); }
    VUN_INLINE void transform(Vertex a, int n) {
        if (n == 0) translation();
        if (n >= 1 && n <= 3) axis(a, n - 1);
    }
    VUN_INLINE void address(int r) { add(r, r, lane(buffer, 0), w); }
    VUN_INLINE void perspective(Vertex a) {
        if (!clipped) project(a.clip, a.clip);
    }
    VUN_INLINE void texture_q(Vertex a) { project(a.st, a.st); }
    VUN_INLINE void convert(Vertex a) {
        if (!clipped) pack(a.screen, a.clip, 16, xyz);
    }
    VUN_INLINE void rgba(Vertex a) { load(a.tint, i[9] + 838); }
    VUN_INLINE void write_vertex(Vertex a, int part, int out = slot) {
        if (part >= 0 && part < 3) store(i[out] + part, part == 0 ? a.st : part == 1 ? a.tint : a.screen);
    }

    VUN_INLINE void prepare(int pc) {
        const Vertex a(0), b(1), c(2);
        const int n = pc - instance;
        if (n == 0) next(a.point, stream);
        if (n == 1) load(24, i[palette] + 6);
        if (n >= 2 && n <= 5) load(n == 2 ? 4 : n - 2, i[palette] + (n == 2 ? 3 : n - 3));
        if (n == 6) index(9, 24, 0);
        if (n == 7) next(a.st, stream);
        if (n == 8) load(27, i[palette] + 4);
        if (n == 9 && !clipped) read(1, i[palette] + 5);
        if (n == 10) rgba(a);
        transform(a, n - 7);
        if (n == 11) next(b.point, stream);
        if (!clipped && n == 12) load(19, i[palette] + 5);
        if (n == 13 - clipped) set(palette, i[palette] + 7);
        if (!clipped && n == 14) word(971, 0, i[1]);

        const int k = pc - (primary - 17);
        if (k == 0) {
            index(9, 24, 1);
            if (!clipped) add(20, 19, lane(0, 0), w);
        }
        transform(b, k - 1);
        if (k == 1) reciprocal(a.clip);
        if (k == 2) next(b.st, stream);
        if (k == 3) index(1, buffer, 0);
        if (k == 4) rgba(b);
        if (!clipped && (k == 5 || k == 6)) pack(14 + k, 14 + k, 16, w);
        if (k == 5) set(1, i[1] - i[15]);
        if (k == 6 || k == 7 || k == 12 || k == 13 || k == 16) {
            const int r = k == 6 ? 4 : k == 7 ? 6 : k == 16 ? 15 : k - 5;
            set(r, i[r] + i[1]);
        }
        if (k == 8) {
            next(c.point, stream);
            perspective(a);
        }
        if (k == 9) {
            reciprocal(b.clip);
            texture_q(a);
        }
        if (k == 10) {
            index(9, 24, 2);
            address(a.point);
        }
        if (k == 11) next(c.st, stream);
        if (k >= 11 && k <= 13) transform(c, k - 11);
        if (k == 14) {
            rgba(c);
            convert(a);
        }
        if (k == 15) {
            if (test(slot) == test(4)) jump(submit_start);
            axis(c, 2);
        }
    }

    // One point fetched, another transformed, a third divided by W and
    // the oldest vertex sent to the packet. Refill the palette every four.
    VUN_INLINE void single_slot(int n) {
        if (n == 10) return next(24, palette);
        const int t = n - (n > 10);
        const int k = t / 10, phase = t % 10;
        const Vertex out(k), q(k + 1), prev(k + 2), input(k + 3);
        if (!phase) index(slot, out.point);
        if (phase == 1) {
            next(input.point, stream);
            perspective(q);
        }
        if (phase == 2) {
            reciprocal(prev.clip);
            texture_q(q);
        }
        if (phase == 3) {
            index(9, 24, input.bank);
            address(q.point);
        }
        if (phase == 4) next(input.st, stream);
        if (phase >= 4 && phase < 7) transform(input, phase - 4);
        if (phase == 5 || phase == 6 || phase == 9) write_vertex(out, phase == 9 ? 2 : phase - 5);
        if (phase == 7) {
            rgba(input);
            convert(q);
        }
        if (phase == 8) {
            axis(input, 2);
            if (k == 3) {
                if (test(slot) != test(4)) jump(primary);
            } else if (test(slot) == test(4)) {
                jump(lead + (k == 0 ? 0x129 : k == 1 ? 0x10f : 0xf4));
            }
        }
    }

    // Change from a single destination to two. Four ways into the same
    // pipeline, according to where we exhausted the previous colour group.
    VUN_INLINE void split(int pc) {
        if (pc == 0x129) return next(24, palette);
        const int k = pc < 0xf4 ? 0 : pc < 0x10f ? 3 : pc < 0x129 ? 2 : 1;
        const int n = pc - (k == 0 ? 0xd8 : k == 3 ? 0xf4 : k == 2 ? 0x10f : 0x12a);
        const Vertex a(k), b(k + 1), c(k + 2), d(k + 3);
        if (n == 0) index(slot, a.point);
        if (n == 1) {
            if (test(5)) jump(lead + 0x1cd + 19 * ((k + 3) % 4));
            perspective(b);
        }
        if (n == 2) {
            next(d.point, stream);
            texture_q(b);
        }
        if (n == 3) {
            reciprocal(c.clip);
            address(b.point);
        }
        if (n == 4) {
            index(9, 24, d.bank);
            translation();
        }
        if (k == 0 && n == 5) next(24, palette);
        const int t = n - (k == 0);
        if (n >= 5 && t <= 10) {
            if (t == 5 || t == 6 || t == 10) write_vertex(a, t == 10 ? 2 : t - 5);
            if (n == 6 && k == 0) address(c.point);
            const int axis_phase = t + (k == 1);
            if (axis_phase == 6 || axis_phase == 7 || axis_phase == 9) axis(d, axis_phase == 9 ? 2 : axis_phase - 6);
            if (t == 7) next(d.st, stream);
            if (t == 8) rgba(d);
            if (axis_phase == 8) convert(b);
            if (t == 9) next(a.point, stream);
            if (k == 1 && t == 9) address(c.point);
            if (t == 10) perspective(c);
        }
        if (t == 11) {
            index(slot, b.point);
            texture_q(c);
        }
        if (t == 12) translation();
        if (n == (k == 1 ? 13 : 14)) index(9, 24, a.bank);
        if (n == (k == 0 ? 16 : k == 1 ? 12 : 13)) reciprocal(d.clip);
        if (n == (k == 1 ? 14 : 12 + (k == 0))) next(a.st, stream);
        if ((k == 2 || k == 3) && n == 14) address(c.point);
        if (k == 3 && n == 15) next(24, palette);
        const int u = n + (k == 1 || k == 2) - (k == 0);
        if (t == 13) axis(a, 0);
        if (n == (k == 3 ? 16 : k == 1 ? 14 : 15)) axis(a, 1);
        if (u == 16 - (k == 0) + (k >= 2)) convert(c);
        if (u == 17 - (k == 0) + (k >= 2)) axis(a, 2);
        write_vertex(b, u - 16);
        if (u == 19) index(slot, c.point);
        if (u == 20) {
            rgba(a);
            address(d.point);
        }
        if (u == (k == 2 ? 22 : 21)) reciprocal(a.clip);
        if (u == 21) perspective(d);
        if (u == 22) texture_q(d);
        if (u == 23) address(d.st);
        if (u == (k == 2 ? 21 : 22)) write_vertex(c, 0);
        if (u == 23 || u == 24) write_vertex(c, u - 22);
        if (u == 25) {
            convert(d);
            jump(lead + 0x144 + 14 * k + (k == 3));
        }
        if (u == 26) index(slot, d.point);
    }

    static constexpr int double_tail = 0x17d, single_tail = 0x1cd;
    static constexpr int morph_one = 0x2d0, morph_change = 0x310, morph_two = 0x36c;

    VUN_INLINE void both(Vertex a, int n) {
        write_vertex(a, n);
        write_vertex(a, n - 3, extra);
    }
    VUN_INLINE void two_slots(int n) {
        if (n == 30) return next(24, palette);
        const int t = n - (n > 30);
        const int k = t / 14, phase = t % 14;
        const Vertex out(k - 1), q(k), input(k + 1);
        if (!phase) next(input.point, stream);
        if (phase == 1) index(9, 24, input.bank);
        if (phase == 2) {
            index(extra, out.st);
            translation();
        }
        write_vertex(out, phase - 3);
        if (phase == 3) address(q.point);
        if (phase >= 4 && phase < 7) axis(input, phase - 4);
        if (phase == 6) next(input.st, stream);
        if (phase == 7) {
            rgba(input);
            perspective(q);
        }
        write_vertex(out, phase - 8, extra);
        if (phase == 8) texture_q(q);
        if (phase == 9) address(q.st);
        if (phase == 11) reciprocal(input.clip);
        if (phase == 12) {
            convert(q);
            const bool last = test(slot) == test(6);
            if (k == 3 && !last) jump(duplicate);
            if (k < 3 && last) jump(lead + double_tail + 20 * (k + 1));
        }
        if (phase == 13) index(slot, q.point);
    }

    static constexpr int blend_start(int k) { return blend + 46 * k - (k != 0); }
    VUN_INLINE void tail_pair(int offset) {
        const int k = offset / 20, n = offset % 20;
        const Vertex a(k - 1), b(k);
        if (n == 2) index(extra, a.st);
        both(a, n - 3);
        if (n == 3) address(b.point);
        if (n == 4) address(b.st);
        if (n == 5) perspective(b);
        if (n == 6) texture_q(b);
        if (n == 9) {
            index(slot, b.point);
            convert(b);
        }
        if (n == 10) index(extra, b.st);
        if (n != 16) both(b, n - 11 - (n > 16));
        if (n == 16 && !test(14)) jump(blend_start((k + 1) % 4));
        if (n == 18) jump(submit_start);
    }
    VUN_INLINE void tail_single(int offset) {
        const int k = offset / 19, n = offset % 19;
        const Vertex a(k + 1), b(k + 2), c(k + 3);
        if (!n) {
            reciprocal(c.clip);
            address(b.point);
        }
        if (n == 1) address(c.point);
        write_vertex(a, n - 1);
        if (n == 4) {
            set(stream, i[stream] - 1);
            convert(b);
        }
        if (n == 7) perspective(c);
        if (n == 8) {
            index(slot, b.point);
            texture_q(c);
        }
        if (n == 9) index(extra, c.point);
        write_vertex(b, n - 10);
        if (n == 12) convert(c);
        if (n != 15) write_vertex(c, n - 13 - (n > 15), extra);
        if (n == 15 && !test(14)) jump(blend_start(k));
        if (n == 17) jump(submit_start);
    }

    // Morph records have a delta, a base position and UVs. Their colour
    // transitions between one palette entry and the mean of two others.
    VUN_INLINE void record(Vertex a, int n) {
        if (n == 0) next(a.point, stream);
        if (n == 1) next(28, stream, xyz);
        if (n == 2) next(a.st, stream);
    }
    VUN_INLINE void indices(int n) {
        if (n >= 0 && n < 3) index(9 + n, 24, n);
    }
    VUN_INLINE void colours(Vertex a, int n) {
        if (n >= 0 && n < 3) load(n ? 28 + n : a.tint, i[9 + n] + 838);
    }
    VUN_INLINE void delta(Vertex a) { mul(a.point, a.point, lane(27, 0), xyz); }
    VUN_INLINE void base_point(Vertex a) { add(a.point, a.point, vec(28)); }
    VUN_INLINE void average(int n) {
        if (!n) mul(acc, 29, lane(27, 1));
        if (n == 1) madd(29, 30, lane(27, 1));
    }
    VUN_INLINE void shade(Vertex a, int n) {
        if (!n) mul(acc, 29, lane(27, 3));
        if (n == 1) madd(a.tint, a.tint, lane(27, 2));
    }
    VUN_INLINE void blended_q(Vertex a) {
        if (!clipped) project(a.screen, a.clip);
    }
    VUN_INLINE void blended_pack(Vertex a) {
        if (!clipped) pack(a.screen, a.screen, 16, xyz);
    }

    VUN_INLINE void blend_prime(int pc) {
        const int k = (pc - blend + 1) / 46;
        const int t = pc - blend_start(k);
        const Vertex first(k);
        if (t == 0) next(first.point, stream);
        if (t == 1) {
            if (k) next(24, palette);
            sub(28, 0, one(), w);
        }
        if (t == 1 + (k != 0)) s.i = draw::parameters.morph[clipped][k];
        if (t == 5) address(28);
        if (k && t < 3) return;
        const int stage = (t - (k != 0)) / 15, n = (t - (k != 0)) % 15;
        const Vertex a(k + stage), prev(k + stage - 1);
        if (!stage) {
            if (n == 2) add(27, 0, vun::vq(s.i), 2);
            if (n >= 2) record(a, n - 1);
        } else {
            record(a, n);
            transform(prev, n);
            if (n == 4) shade(prev, 0);
            if (n == 5 + (stage == 2)) shade(prev, 1);
            if (n == 11) reciprocal(prev.clip);
        }
        indices(n - 4);
        if (n == 6 - (stage == 2)) delta(a);
        colours(a, n - 8);
        if (n == 9) base_point(a);
        if (stage == 2) {
            if (n == 7) blended_q(first);
            if (n == 8) texture_q(first);
            if (n == 11) blended_pack(first);
            if (n == 13) jump(lead + morph_one + k * 16);
        }
        average(n - 13);
        if (n == 14) next(24, palette);
    }

    VUN_INLINE void blended_single(int off) {
        const int k = off / 16, n = off % 16;
        const Vertex out(k), q(k + 1), a(k + 2), b(k + 3);
        record(b, n);
        transform(a, n);
        if (n == 3) index(slot, out.point);
        indices(n - 4);
        shade(a, n - 4);
        if (n == (k == 3 ? 8 : 6)) delta(b);
        if (n == 7) write_vertex(out, 0);
        if (n == 7 - (k == 3)) blended_q(q);
        if (n == 8 - (k == 3)) texture_q(q);
        colours(b, n - 8);
        if (n == 11) {
            reciprocal(a.clip);
            blended_pack(q);
        }
        if (n == 12) {
            write_vertex(out, 1);
            base_point(b);
        }
        if (n == 13) {
            next(24, palette);
            average(0);
        }
        if (n == 14) {
            const bool last = test(slot) == test(7);
            if (k == 3 && !last) jump(lead + morph_one);
            if (k < 3 && last) jump(lead + morph_change + 23 * (k + 1));
        }
        if (n == 15) {
            write_vertex(out, 2);
            average(1);
        }
    }

    VUN_INLINE void blended_double(int off, bool first) {
        const int k = off / (first ? 23 : 20) + !first, phase = off % (first ? 23 : 20);
        const Vertex out(k), q(k + 1), a(k + 2), b(k + 3);
        const int n = phase - first;
        if (first) {
            if (phase == 0) {
                index(slot, out.point);
                address(out.st);
            }
            transform(a, n);
            if (phase == 5) texture_q(q);
            if (phase == 6) perspective(q);
            if (phase == 8) address(a.st);
            if (phase == 10) convert(q);
            if (phase == 14) address(q.st);
            if (phase == 19 && test(slot) != test(8)) jump(lead + morph_two + 20 * k);
            if (phase == 21) jump(submit_start);
        } else {
            if (n < 2) axis(a, n + 1);
            if (n == 2) texture_q(q);
            if (n == 3) perspective(q);
            average(n - 4);
            if (n == 7) convert(q);
            if (n == 9) address(a.st);
            if (n == 18) {
                const bool last = test(slot) == test(8);
                if (k == 4 && !last) jump(lead + morph_two);
                if (k != 4 && last) jump(submit_start);
            }
        }
        record(b, n);
        if (n == 3) index(extra, out.st);
        indices(n - 4);
        if (n == 7) write_vertex(out, 1);
        if (n == 8) {
            reciprocal(a.clip);
            delta(b);
        }
        if (n == 9 || n == 10) write_vertex(out, n == 9 ? 0 : 2);
        shade(a, n - 10);
        write_vertex(out, n - 11, extra);
        if (n == 12) base_point(b);
        colours(b, n - 14);
        if (n == 15) translation();
        if (n == 17) next(24, palette);
        if (n == 19) {
            index(slot, q.point);
            axis(b, 0);
        }
    }
    VUN_INLINE void submit(int n) {
        if (n < 2) read(n ? 12 : 1, 971, n);
        if (n >= 2 && n <= 4) load(n + 3, 970 + n);
        if (n == 5 && test(1) == test(12)) jump(submit_start + 13);
        if (n == 6) store(976, 5);
        if (n == 7 && test(1)) jump(submit_start + 10);
        if (n == 8 || n == 9) store(977, n == 8 ? 7 : 6);
        if (n == 10) set(2, 976);
        if (n == 11) word(971, 1, i[1]);
        if (n == 12) kick(i[2]);
        if (n == 13) index(1, buffer, 0);
        if (n == 14) index(12, bias);
        if (n == 15) rotate(bases, bases);
        if (n == 16) set(2, data);
        if (n == 17) v[bias].s[1] = i[0];
        if (n == 18) {
            stop();
            kick(i[1]);
        }
        if (n == 19) index(3, bases, 0);
    }
    // The clipping pass traverses the finished strip by signed strides.
    // Preserve the instance cursor and palette registers across that walk.
    static constexpr int save = 0x3d4, walk = 0x400, restart = 0x421, restore = 0x496;
    static constexpr int crossing = 0x4a9, final_face = 0x589, polygon = 0x5dd;
    static constexpr int planes = 0x64f, last_edge = 0x6a4, distance = 0x6d7, lerp = 0x6e3;
    static constexpr int links = 1022;
    VUN_INLINE void cursors(int n, bool saving) {
        const int r = n + 4 + (n >= 8), reg = 29 + n / 4;
        if (saving) v[reg].s[n % 4] = i[r];
        else index(r, reg, n % 4);
    }
    VUN_INLINE void finish_clip(int n) {
        if (n < 11) cursors(n, false);
        else if (n < 16) submit(n + 2);
        else if (n == 16) kick(i[1]);
        else if (n == 17) {
            stop();
            index(3, bases, 0);
        }
    }
    struct Corner {
        int base, pos, uv, xyzw, stride;
        constexpr explicit Corner(int k)
            : base(3 + (k & 3)), pos(base + 2), uv(base + 6), xyzw(base - 2), stride((k & 1) ? 8 : 2) {}
    };
    VUN_INLINE void scaled(Corner a) {
        load(a.uv, i[a.base], xyz);
        mul(a.xyzw, a.pos, vec(14), xyz);
    }
    VUN_INLINE void screen_q(Corner a) { mul(a.xyzw, a.xyzw, lane(a.uv, 2), xyz); }
    VUN_INLINE void adc(int r, bool skip) {
        if (skip) add(r, 0, lane(0, 0), w);
        else sub(r, 0, one(), w);
    }
    VUN_INLINE void offset(Corner a, bool skip = false) { add(a.xyzw, a.xyzw, vec(skip ? 15 : 16)); }
    VUN_INLINE void store_position(Corner a) { store(i[a.base] + 2, a.xyzw); }
    VUN_INLINE void outside() { i[1] = (flags.clip_visible & ((1u << 18) - 1)) != 0; }
    VUN_INLINE void prime_strip(int pc) {
        const Corner a(0), b(1);
        if (pc < 0x3df) return cursors(pc - save, true);
        const int n = pc - 0x3df;
        if (n == 0) {
            load(13, 30);
            sub(27, bias, lane(buffer, 0), 1);
        }
        if (n == 1) index(12, bases, 0);
        if (n == 2) index(1, buffer, 0);
        if (n == 3) set(7, 31);
        if (n == 4) {
            load(16, 973);
            sub(27, 27, lane(buffer, 1), 1);
        }
        if (n == 5) index(2, 13, 0);
        if (n == 6) load(16, i[12] + 5, w);
        if (n == 7) load(14, 974);
        if (n == 8) set(a.base, i[1] + i[2]);
        if (n == 9) index(8, 13, 1);
        if (n == 10) load(a.pos, i[a.base] + 2);
        if (n == 11) {
            index(9, 27, 0);
            add(15, 16, lane(0, 0));
        }
        if (n == 12) set(1, i[1] + 1);
        if (n == 13 || n == 14) word(links, n - 12, i[n - 13]);
        if (n == 15) {
            flags.clipflag = 0;
            adc(a.uv, true);
        }
        if (n == 16) scaled(a);
        if (n == 17) {
            clip(a.pos);
            s.i = draw::parameters.clip_depth;
        }
        if (n == 18) {
            set(b.base, i[a.base] + i[8]);
            add(15, 15, vun::vq(s.i), w);
        }
        if (n == 19) {
            index(2, 13, 2);
            adc(b.uv, true);
        }
        if (n == 20) load(b.pos, i[b.base] + 2);
        if (n == 21) {
            load(17, 975);
            screen_q(a);
        }
        if (n == 22) adc(a.xyzw, false);
        if (n == 23) {
            if (test(2) <= 0) jump(0x48e);
            adc(11, false);
        }
        if (n == 24) scaled(b);
        if (n >= 25) initial_edge(n - 25, false);
    }
    VUN_INLINE void initial_edge(int n, bool start) {
        if (!n) {
            set(1, 0);
            clip(6);
        }
        if (n == 1) set(5, i[4] + (start ? -i[2] : i[2]));
        if (n == 2) {
            index(8, 13);
            offset(Corner(0));
        }
        if (n == 3) {
            load(7, i[5] + 2);
            adc(12, false);
        }
        if (n == 4) {
            outside();
            screen_q(Corner(1));
        }
        if (n == 5) {
            next(13, 7);
            adc(2, false);
        }
        if (n == 6) {
            if (start) jump(walk);
            else if (test(8) <= 0) jump(restart);
            pack(1, 1);
        }
        if (n == 7) scaled(Corner(2));
    }

    static constexpr int strip_break(int k) { return restart + k * 27; }
    static constexpr int resume(int k) { return walk + 8 * ((k + 1) & 3); }
    VUN_INLINE void face(int pc, bool start) {
        const int t = pc - (start ? restart : walk);
        const int k = t / (start ? 27 : 8) - (t == (start ? 108 : 32));
        const int phase = t - k * (start ? 27 : 8);
        const Corner a(k), b(k + 1), c(k + 2), d(k + 3);
        if (phase == 0) {
            if (test(1)) jump(crossing + 28 * (((k + 1) & 3) + 4 * start) + 3);
            clip(c.pos);
        }
        if (phase == 1) index(a.stride, 13, k);
        if (phase == 2) {
            set(d.base, i[c.base] + (start ? -i[b.stride] : i[b.stride]));
            if (start) adc(d.uv, true);
            else offset(b);
        }
        if (phase == 3) {
            load(d.pos, i[d.base] + 2);
            if (start) offset(b);
            else adc(a.uv, false);
        }
        if (phase == 4) {
            outside();
            screen_q(c);
        }
        if (phase == 5) {
            store_position(a);
            adc(c.xyzw, false);
        }
        if (phase < 6) return;
        if (k == 3 && phase == 6) return next(13, 7);
        const int n = phase - (k == 3);
        if (!start) {
            if (n == 6) {
                if (k == 3 && test(a.stride) > 0) jump(walk);
                if (k < 3 && test(a.stride) <= 0) jump(strip_break(k + 1));
                pack(b.xyzw, b.xyzw);
            }
            if (n == 7) scaled(d);
            return;
        }
        if (n == 6) set(10, i[b.stride] + 10);
        if (n == 7) {
            flags.clipflag = 0;
            adc(a.uv, true);
        }
        if (n == 8) {
            if (test(10)) jump(resume(k));
            pack(b.xyzw, b.xyzw);
        }
        if (n == 9) scaled(d);
        if (n == 10 && !test(a.stride)) jump(strip_break(k) + 16 + (k == 3));
        if (n == 11) set(11, i[d.base] - 6);
        if (n == 12) read(10, links, 2);
        if (n == 13) word(links, 2, i[11]);
        if (n == 14) jump(resume(k));
        if (n == 15) word(links, 3, i[10]);
        if (n == 16 && test(1)) jump(final_face + 21 * ((k + 2) & 3));
        if (n == 18) offset(c);
        if (n == 21) store_position(b);
        if (n == 22) pack(c.xyzw, c.xyzw);
        if (n == 25) jump(restore);
        if (n == 26) store(i[c.base] + 2, k == 2 ? b.xyzw : c.xyzw);
    }
    VUN_INLINE void sign(int r) { i[r] = flags.status_visible & 2; }
    // Test the three vertices against the guard band. A common outcode
    // discards the whole triangle. Only crossings need the polygon path.
    VUN_INLINE void outcodes(int k, int n, bool tail) {
        const Corner a(k + 2), b(k + 3), c(k), d(k + 1);
        if (n >= 0 && n < 3) mul(18 + n, Corner(k + 2 + n).pos, vec(17));
        if (n == 1) set(13, (1 << 6) - 1);
        if (n >= 4 && n < 7) clip(18 + n - 4);
        if (n >= 5 && n < 8) v[18 + n - 5] = v[Corner(k + 2 + n - 5).pos];
        if (n >= 8 && n < 11) i[10 + n - 8] = flags.clip_visible & 0xfff;
        if (n == 8 || n == 11 || n == 13) {
            const int j = n == 8 ? 0 : n == 11 ? 1 : 2;
            add(24 + j, Corner(k + 2 + j).uv, lane(0, 0), xyz);
        }
        if (n >= 12 && n < 15) set(10, i[10] & i[n - 1]);
        if (!tail && (n == 9 || n == 10 || n == 12)) clip(n == 9 ? b.pos : n == 10 ? c.pos : d.pos);
    }
    VUN_INLINE void guard(int pc) {
        const bool tail = pc >= final_face;
        const int off = pc - (tail ? final_face : crossing);
        const int k = off / (tail ? 21 : 28);
        const int phase = off % (tail ? 21 : 28);
        const int n = phase - (tail ? 0 : 4);
        const Corner a(k + 2), b(k + 3), c(k), d(k + 1);
        const int restart_at = strip_break((k + 3) % 4) + (k % 4 == 0);
        const int ret = tail     ? strip_break((k + 2) % 4) + 22 + (k == 1)
                        : k >= 4 ? restart_at + 6 - (k == 4)
                                 : walk + 8 * ((k + 3) & 3) + 6;
        if (!tail) {
            if (phase == 0 || n == 16) screen_q(d);
            if (phase == 0 || n == 19) outside();
            if (phase == 1 || n == 18) {
                adc(d.xyzw, false);
                if (phase == 1 || test(10)) jump(ret);
            }
            if (phase == 2 || n == 13) load(a.pos, i[a.base] + 2);
            if (n == 2) set(a.base, i[d.base] + (k >= 4 ? -i[c.stride] : i[c.stride]));
            if (phase == 3) sub(0, c.uv, one(), w);
            if (n == 3) sign(10);
            if (n == 4) {
                if (!test(10)) jump(crossing + k * 28);
                offset(c, true);
            }
            if (n == 5) adc(k < 4 ? b.uv : a.uv, k >= 4);
        } else {
            if (n == 3) offset(c, true);
            if (n == 16 && test(10)) jump(ret);
        }
        if (n == (tail ? 3 : 0)) set(14, i[a.base]);
        if (n == (tail ? 11 : 5)) store_position(b);
        if (tail || n < 3 || n >= 6) outcodes(k, n - (!tail && n >= 6) * 2, tail);
        const int end_phase = phase - (tail ? 17 : 24);
        if (end_phase == 0 || end_phase == 1) set(10 + end_phase, i[end_phase ? c.base : b.base]);
        if (end_phase == 2) jump(polygon);
        if (end_phase == 3) set(15, ret);
    }

    static constexpr int scratch_reg(int n) { return n < 7 ? n + 2 : n == 7 ? 1 : 15; }
    static constexpr int temporary(int n) { return n < 3 ? 18 + n : 24; }
    VUN_INLINE void save_strip(int pc) {
        const int n = pc - polygon;
        if (n < 9) word(i[9] + 44 + n / 4, n % 4, i[scratch_reg(n)]);
        if (n == 9) read(2, links, 2);
        if (n == 10) read(1, links, 1);
        if (n == 11 || n == 12) set(n - 8, i[n - 1]);
        if (n == 13 || n == 15) read(n == 13 ? 10 : 11, i[14] + 1, n == 15);
        if (n == 14 && test(2) == test(1)) jump(0x607);
        if (n == 16) set(1, i[2] - i[14]);
        if (n == 18 && test(1) <= 0) jump(0x5f2);
        if (n == 20) read(2, links, 3);

        // A new material needs a copy of the texture packet header.
        const int t = pc - 0x5f2;
        if (t >= 0 && t < 4) store(i[9] + 47 + t, temporary(t));
        if (t == 4) load(27, 966);
        if (t >= 5 && t <= 8) load(temporary(t - 5), i[2] + t - 5);
        if (t == 9) store(i[9], 27);
        if (t == 10) store(i[9] + 1, 18);
        if (t == 11) load(18, i[2] + 4);
        if (t >= 12 && t <= 15) store(i[9] + t - 10, temporary((t - 11) % 4));
        if (t >= 16 && t < 20) load(temporary(t - 16), i[9] + 47 + t - 16);
        if (t == 20) word(links, 1, i[2]);
    }
    VUN_INLINE void face_data(int pc) {
        const int n = pc - 0x607;
        if (n < 2) read(12 + n, i[14] + 1, n + 2);
        if (n >= 1 && n <= 3) mul(23 + n, 23 + n, lane(17 + n, 3), xyz);
        if (n >= 2 && n < 6) v[27].s[n - 2] = i[8 + n];
        if (n >= 6 && n < 24) {
            const int k = (n - 6) / 9, j = (n - 6) % 9;
            if (j < 4) read(10 + j, i[3 + k] + 1, j);
            else if (j < 8) v[28 - k].s[j - 4] = i[6 + j];
            else store(i[9] + 35 + 3 * k, 27 + k);
        }
        if (n == 9 || n == 18 || n == 27) {
            const int r = n == 18 ? 28 : 27;
            unpack(r, r);
        }
        if (n == 24) load(28, 968);
        if (n >= 25 && n < 31) {
            const int k = (n - 25) / 2;
            const bool uv = (n - 25) % 2;
            store(i[9] + 34 + 3 * k + uv * 2, (uv ? 24 : 18) + k);
        }
        if (n == 31) store(i[9] + 41, 27);
        if (n == 32) store(i[9] + 43, 29);
        if (n == 33) store(i[9] + 6, 28);
        if (n == 34) branch_link(15, pc, planes);
    }
    VUN_INLINE void return_strip(int n) {
        if (n == 0 && !test(2)) jump(0x630);
        if (n == 2 || n == 4) kick(i[n == 2 ? 9 : 10]);
        if (n == 3) set(10, 969);
        if (n == 5) load(29, i[9] + 43);
        if (n == 6) read(15, i[9] + 46);
        if (n == 14) jump(i[15] & 0x7ff);
        const int k = n - 7 - (n > 14);
        if (n >= 7 && n != 14) read(scratch_reg(k), i[9] + 44 + k / 4, k % 4);
    }
    VUN_INLINE void start_faces(int n) {
        if (!n) set(12, i[9] + 7);
        if (n == 1) word(links, 0, i[15]);
        if (n == 2) set(2, 0);
        if (n >= 3 && n < 9) {
            if (n % 2) branch_link(15, planes + n, 0x65a);
            else set(4, i[9] + 34 + 3 * ((n - 4) / 2));
        }
        if (n == 9) jump(last_edge);
    }

    static constexpr Layout layout{false};
    VUN_INLINE void emit(int n) {
        if (n < 3) load(n == 0 ? 18 : n == 1 ? 27 : 24, i[4] + n, n == 2 ? xyz : all);
        if (n == 3) set(2, i[2] + 1);
        if (n == 5) {
            reciprocal(18);
            mul(18, 18, vec(14), xyz);
        }
        if (n == 6) pack(27, 27, 1);
        if (n == 7) adc(18, false);
        if (n == 8) set(12, i[12] + 3);
        if (n == 9) {
            wait_q();
            project(24, 24);
        }
        if (n == 10) {
            store(i[12] - 2, 27);
            project(18, 18);
        }
        if (n == 11) add(18, 18, vec(16));
        if (n == 12) {
            store(i[12] - 3, 24, xyz);
            pack(18, 18);
        }
        if (n == 13) store(i[12] - 1, 18);
        pop_edge(n - 14, layout);
    }
    VUN_INLINE void close_polygon(int pc) {
        close_edges(pc, layout);
        if (pc == 0x6d2) read(15, links);
        if (pc == 0x6d5) jump(i[15] & 0x7ff);
        if (pc == 0x6d6) word(i[9] + 6, 0, i[2]);
    }
    template <int pc> VUN_INLINE void clip_pass() {
        if constexpr (pc < 0x3f8) prime_strip(pc);
        else if constexpr (pc < walk) initial_edge(pc - 0x3f8, false);
        else if constexpr (pc < restart) face(pc, false);
        else if constexpr (pc < 0x48e) face(pc, true);
        else if constexpr (pc < restore) initial_edge(pc - 0x48e, true);
        else if constexpr (pc < crossing) finish_clip(pc - restore);
        else if constexpr (pc < polygon) guard(pc);
        else if constexpr (pc < 0x607) save_strip(pc);
        else if constexpr (pc < 0x62b) face_data(pc);
        else if constexpr (pc < 0x63b) return_strip(pc - 0x62b);
        else if constexpr (pc < reset) cursors(pc - 0x63b, false);
        else if constexpr (pc < planes) swap(pc - reset);
        else if constexpr (pc < 0x65a) start_faces(pc - planes);
        else if constexpr (pc < 0x68e) clip_plane(pc, layout);
        else if constexpr (pc < last_edge) emit(pc - 0x68e);
        else if constexpr (pc < distance) close_polygon(pc);
        else if constexpr (pc < lerp) plane_distance(pc - distance, layout);
        else interpolate_edge(pc - lerp, layout);
    }
    static constexpr unsigned end = clipped ? 0x6ec : 0x3d9;
    static constexpr bool clip_history(int pc) { return clipped && pc >= 0x3d0; }
    static constexpr bool status_history(int pc) { return clipped && pc >= 0x490; }
    // Entry points, fallthroughs after delay slots and loop heads. The
    // unrolled vertex banks repeat at fixed intervals.
    static constexpr auto boundaries() {
        draw::Boundaries<end> b;
        b.add({0,
               2,
               4,
               6,
               8,
               setup,
               textures,
               textures + 22,
               textures + 30,
               textures + 41,
               morph - 15,
               morph - 10,
               morph - 5,
               morph,
               morph + 9 + clipped,
               ranges - 21,
               ranges - 14,
               ranges - 7,
               ranges,
               instance,
               primary});
        b.add({0xb9, 0xc4, 0xce, 0xd8, 0xdb, 0xf4, 0xf7, 0x10f, 0x112, 0x129, 0x12d, 0x144, 0x152, 0x160, 0x16f}, lead);
        for (int k = 0; k < 4; ++k) {
            b.add({0, 18}, lead + double_tail + k * 20);
            b.add({0, 17}, lead + single_tail + k * 19);
            b.add({blend_start(k), lead + morph_one + k * 16, lead + morph_two + k * 20});
            b.add({0, 21}, lead + morph_change + k * 23);
        }
        b.add({submit_start, reset, reset + 7, int(end)});
        if constexpr (!clipped) {
            b.add({7, 9, 10, 13}, submit_start);
        } else {
            b.add({0x3f8, 0x41e, 0x48e, restore});
            for (int k = 0; k < 4; ++k) {
                b.add({0, 2, 6}, walk + k * 8);
                b.add({0, 2, 6}, strip_break(k));
                b.add({10, 12, 16, 18, 22}, strip_break(k) + (k == 3));
                b.add({0, 18}, final_face + k * 21);
            }
            for (int k = 0; k < 8; ++k) b.add({0, 3, 10, 24}, crossing + k * 28);
            b.add({polygon, 0x5ed, 0x5f1, 0x5f2, 0x607, 0x62b, 0x62d, 0x630,     0x63b, planes, 0x654, 0x656, 0x658,
                   0x65a,   0x65b, 0x65c, 0x660, 0x664, 0x666, 0x66c, 0x66e,     0x670, 0x676,  0x678, 0x67a, 0x67c,
                   0x681,   0x683, 0x685, 0x68e, 0x69c, 0x69e, 0x6a2, last_edge, 0x6a5, 0x6ab,  0x6ad, 0x6af, 0x6b5,
                   0x6b7,   0x6b9, 0x6c0, 0x6c2, 0x6c4, 0x6cb, 0x6cc, 0x6d1,     0x6d3, 0x6d5,  lerp});
            for (int k = 0; k < 6; ++k) b.add({distance + 2 * k});
        }
        return b;
    }
    template <int pc> VUN_INLINE void stage() {
        if constexpr (pc < setup) begin(pc);
        else if constexpr (pc < textures) header(pc - setup);
        else if constexpr (pc < textures + 22) texture(pc - textures);
        else if constexpr (pc < simple) strip(pc - textures - 22);
        else if constexpr (pc < morph) unpack_simple(pc);
        else if constexpr (pc < ranges) unpack_morph(pc);
        else if constexpr (pc < instance) lists(pc - ranges);
        else if constexpr (pc < primary) prepare(pc);
        else if constexpr (pc < 0xd8 + lead) single_slot(pc - primary);
        else if constexpr (pc < duplicate) split(pc - lead);
        else if constexpr (pc < double_tail + lead) two_slots(pc - duplicate);
        else if constexpr (pc < single_tail + lead) tail_pair(pc - double_tail - lead);
        else if constexpr (pc < blend) tail_single(pc - single_tail - lead);
        else if constexpr (pc < morph_one + lead) blend_prime(pc);
        else if constexpr (pc < morph_change + lead) blended_single(pc - morph_one - lead);
        else if constexpr (pc < morph_two + lead) blended_double(pc - morph_change - lead, true);
        else if constexpr (pc < submit_start) blended_double(pc - morph_two - lead, false);
        else if constexpr (pc >= reset && pc < reset + 9) swap(pc - reset);
        else if constexpr (!clipped) submit(pc - submit_start);
        else clip_pass<pc>();
    }
};
} // namespace
bool world_tie_a_step(VUState& s, VuPipe& p) {
    return draw::step<Tie<false>>(s, p);
}
bool world_tie_b_step(VUState& s, VuPipe& p) {
    return draw::step<Tie<true>>(s, p);
}
bool world_tie_a_fast(VUState& s, VuPipe& p) {
    return draw::batch<Tie<false>>(s, p);
}
bool world_tie_b_fast(VUState& s, VuPipe& p) {
    return draw::batch<Tie<true>>(s, p);
}
} // namespace rac1
