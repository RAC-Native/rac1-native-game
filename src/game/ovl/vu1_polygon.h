// The tie and terrain clippers use the same streaming polygon algorithm.
// Each plane retains the first and most recent vertex of its input.
// When an edge enters the volume, save the other output on a small stack.
// The register allocation and packet layouts differ between the passes.
#pragma once
#include <game/ovl/vu1_draw.h>

namespace rac1::draw {

struct Polygon : Pipeline {
    struct Layout {
        bool terrain;
        int cursor, previous, plane, stack, count;
        int position, colour, st, height, return_reg, negative, sign_b, plane_reg;
        int buffers, start, close, interpolate;
        constexpr explicit Layout(bool t)
            : terrain(t), cursor(t ? 6 : 4), previous(cursor + 1), plane(cursor + 2), stack(cursor + 3), count(t ? 4 : 2),
              position(t ? 12 : 18), colour(t ? 20 : 27), st(t ? 16 : 24), height(t ? 29 : 24), return_reg(t ? 10 : 8),
              negative(t ? 1 : 10), sign_b(t ? 13 : 11), plane_reg(t ? 5 : 3), buffers(t ? 974 : 976), start(t ? 0x2e7 : 0x65a),
              close(t ? 0x333 : 0x6a4), interpolate(t ? 0x37f : 0x6e3) {}
        constexpr int mask() const { return terrain ? all : xyz; }
        constexpr int vertex(int channel) const { return channel == 0 ? position : channel == 1 ? colour : st; }
    };
    VUN_INLINE void branch_link(int r, int pc, int to) {
        i[r] = pc + 2;
        jump(to & 0x7ff);
    }
    VUN_INLINE void plane_distance(int n, Layout m) {
        const int r = m.position + n % 2, dst = m.height + n % 2;
        if (!(n % 2)) jump(i[m.return_reg] & 0x7ff);
        if (n & 2) sub(dst, r, lane(r, n / 4), w);
        else add(dst, r, lane(r, n / 4), w);
    }
    VUN_INLINE void interpolate_edge(int n, Layout m) {
        const int j = n % 3, a = m.vertex(j), mask = j == 2 ? m.mask() : all;
        if (n < 3) sub(a + 2, a + 1, vec(a), mask);
        else if (n < 6) {
            if (n == 3) wait_q();
            project(a + 2, a + 2, mask);
        } else add(a + 2, a, vec(a + 2), mask);
        if (n == 7) jump(i[m.return_reg] & 0x7ff);
    }
    VUN_INLINE void edge(int n, bool closing, Layout m) {
        const int a = closing ? m.cursor : m.previous, b = closing ? m.previous : m.cursor;
        if (n == 0) branch_link(m.return_reg, closing ? m.close + 9 : m.start + 20, i[m.plane_reg]);
        if (n == 1) load(m.colour, i[a] + 1);
        if (n == 2) load(m.colour + 1, i[b] + 1);
        if (n == 3) load(m.st, i[a] + 2, m.mask());
        if (n == 4 || n == 5) i[n == 4 ? m.negative : m.sign_b] = flags.status_visible & 2;
        if (n == 5) sub(m.height + 1, m.height, lane(m.height + 1, 3), w);
        if (n == 6) {
            if (closing && test(m.negative) == test(m.sign_b)) jump(m.close + 40);
            if (!closing && test(m.negative)) jump(m.start + 39);
        }
        if (n == 7) load(m.st + 1, i[b] + 2, m.mask());
        if (n == 8) {
            if (closing && !test(m.negative)) jump(m.close + 30);
            if (!closing && test(m.sign_b)) jump(m.start + 32);
        }
        if (n == 9) divide(m.height, 3, m.height + 1, 3);
    }
    VUN_INLINE void intersection(int n, int off, Layout m) {
        if (n >= 0 && n < 3) store(i[m.plane] + off + n, m.vertex(n) + 2, n == 2 ? m.mask() : all);
    }
    VUN_INLINE void next_plane(int n, Layout m) {
        if (n == 0) jump(m.start + 2);
        if (n == 1) set(m.plane, i[m.plane] + 7);
    }
    VUN_INLINE void clip_plane(int pc, Layout m) {
        const int n = pc - m.start, plane = m.plane, stack = m.stack;
        const int limit = m.buffers + 42, pop = m.close - 8;
        if (n == 0) set(plane, m.buffers);
        if (n == 1) set(stack, 0);
        if (n == 2) set(1, i[plane] - limit);
        if (n == 3) read(m.previous, i[plane], 1);
        if (n == 4 && !test(1)) jump(m.start + 52);
        if (n == 5) read(m.plane_reg, i[plane], 2);
        if (n == 6 || n == 7) load(m.position + (n == 6), i[n == 6 ? m.cursor : m.previous]);
        if (n == 8 && test(m.previous)) jump(m.start + 20);
        if (n == 9 || n == 11) word(i[plane], n == 9, i[m.cursor]);
        if (n == 10) branch_link(m.return_reg, pc, i[m.plane_reg]);
        if (n == 15) i[m.sign_b] = flags.status_visible & 2;
        if (n == 16 && test(m.sign_b)) jump(pop);
        next_plane(n - 18, m);
        edge(n - 20, false, m);
        next_plane(n - 30, m);
        if (n == 32 || n == 41) branch_link(m.return_reg, pc, m.interpolate);
        if (n == 33) set(m.cursor, i[plane] + 1);
        intersection(n - 34, 1, m);
        next_plane(n - 37, m);
        if (n == 39 && test(m.sign_b)) jump(pop);
        if (n == 40) divide(m.height, 3, m.height + 1, 3);
        intersection(n - 43, 4, m);
        if (n == 46) set(plane, i[plane] + 7);
        if (n == 47 || n == 48) word(i[stack] + limit, n - 47, i[n == 47 ? plane : m.cursor]);
        if (n == 49) set(stack, i[stack] + 1);
        if (n == 50) jump(m.start + 2);
        if (n == 51) set(m.cursor, i[plane] - 3);
    }
    VUN_INLINE void pop_edge(int n, Layout m) {
        if (n == 0 && test(m.stack) <= 0) jump(m.close - 2);
        if (n == 2 || n == 3) read(n == 2 ? m.plane : m.cursor, i[m.stack] + m.buffers + 41, n - 2);
        if (n == 4) jump(m.start + 2);
        if (n == 5) set(m.stack, i[m.stack] - 1);
        if (n == 6) jump(i[15] & 0x7ff);
    }
    VUN_INLINE void close_edges(int pc, Layout m) {
        const int n = pc - m.close, plane = m.plane, saved = m.terrain ? 12 : 13;
        if (n == 0) set(plane, m.buffers);
        if (n >= 1 && n <= 3) read(plane - n, i[plane], n - 1);
        if (n == 5 && !test(m.previous)) jump(m.close + 40);
        if (n == 6 || n == 8) load(m.position + (n == 8), i[n == 6 ? m.cursor : m.previous]);
        if (n == 7 && test(m.previous) == test(m.cursor)) jump(m.close + 40);
        edge(n - 9, true, m);
        if (n >= 19 && n < 40) {
            const bool leaving = n >= 30;
            const int phase = n - (leaving ? 30 : 19);
            const int off = leaving ? 1 : 4;
            if (!phase) branch_link(m.return_reg, pc, m.interpolate);
            intersection(phase - 2, off, m);
            if (phase == 5) set(m.cursor, i[plane] + off);
            if (phase == 6) set(saved, i[plane]);
            if (phase == 7) branch_link(15, pc, m.start + 1);
            if (phase == 8) set(plane, i[plane] + 7);
            if (phase == 9 && !leaving) jump(m.close + 40);
            if (phase == 10 - leaving) set(plane, i[saved]);
        }
        const int j = n - 40;
        if (j == 0) set(1, i[plane] - (m.buffers + 35));
        if (j == 1 || j == 2) word(i[plane], j - 1, i[0]);
        if (j == 3 && test(1) < 0) jump(m.close + 1);
        if (j == 4) set(plane, i[plane] + 7);
        if (j == 5 && !test(m.count)) jump(m.close + 49 + m.terrain);
        if (j == 7 || j == 8) set(m.count, i[m.count] + (1 << 14));
    }
};
} // namespace rac1::draw
