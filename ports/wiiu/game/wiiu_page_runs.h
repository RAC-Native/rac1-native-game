// The free pages of the large blocks' part of the memory (wiiu_heap.cpp), and which of them a block gets. Numbers alone, no memory of the
// blocks touched: the same code runs in the check on the PC (tests: wiiu_page_runs_check in ports/wiiu/game/wiiu_heap.cpp's notes).
//
//   small blocks -> |        the gap         |        large blocks and the free runs between them        |  (a hole)  |  another piece
//                 floor                      lo
//
// The large blocks go downwards from the memory's end, the small ones' heap upwards from its start; the gap between the two is whoever's
// comes first. A block is put where the smallest run that holds it leaves the least (the highest of equal ones), at that run's upper end;
// from the gap only when no run holds it. A run given back joins its neighbours, and the lowest one the gap.
#pragma once
#include <cstdint>
#include <cstring>

namespace rac1 {

template <std::uint32_t kMax>
struct PageRuns {
    struct Run {
        std::uint32_t at, end;  // pages, [at, end)
    };
    Run run[kMax];           // by address
    std::uint32_t n = 0;     // their number
    std::uint32_t lo = 0;    // the gap's end
    std::uint32_t lost = 0;  // (pages no run could be kept for: the table full)

    void start(std::uint32_t end) {
        n = lost = 0;
        lo = end;
    }
    // the first run past page p
    std::uint32_t past(std::uint32_t p) const {
        std::uint32_t a = 0, b = n;
        while (a < b) {
            const std::uint32_t m = (a + b) / 2;
            if (run[m].at > p) b = m;
            else a = m + 1;
        }
        return a;
    }
    void erase(std::uint32_t i) {
        std::memmove(&run[i], &run[i + 1], (n - i - 1) * sizeof(Run));
        --n;
    }
    void insert(std::uint32_t i, std::uint32_t at, std::uint32_t end) {
        if (n == kMax) {
            lost += end - at;
            return;
        }
        std::memmove(&run[i + 1], &run[i], (n - i) * sizeof(Run));
        run[i] = {at, end};
        ++n;
    }
    // `pages` pages, the first a multiple of `align` (a power of two): 0 when neither a run nor the gap down to page `floor` holds them
    std::uint32_t take(std::uint32_t pages, std::uint32_t align, std::uint32_t floor) {
        std::uint32_t best = kMax, best_left = 0xffffffffu, best_at = 0;
        for (std::uint32_t i = 0; i < n; ++i) {
            const std::uint32_t size = run[i].end - run[i].at;
            if (size < pages || size - pages > best_left) continue;
            const std::uint32_t at = (run[i].end - pages) & ~(align - 1);
            if (at < run[i].at) continue;
            best = i;
            best_left = size - pages;
            best_at = at;
        }
        if (best != kMax) {
            const Run r = run[best];
            const std::uint32_t end = best_at + pages;
            if (r.at == best_at && r.end == end) {
                erase(best);
            } else if (r.at == best_at) {
                run[best].at = end;
            } else {
                run[best].end = best_at;
                if (r.end != end) insert(best + 1, end, r.end);
            }
            return best_at;
        }
        if (lo < pages) return 0;
        const std::uint32_t at = (lo - pages) & ~(align - 1);
        if (at < floor || at == 0) return 0;
        if (at + pages != lo) insert(0, at + pages, lo);
        lo = at;
        return at;
    }
    void give(std::uint32_t at, std::uint32_t pages) {
        std::uint32_t end = at + pages;
        std::uint32_t i = past(at);
        const bool before = i > 0 && run[i - 1].end == at, after = i < n && run[i].at == end;
        if (before && after) {
            run[i - 1].end = run[i].end;
            erase(i);
            --i;
        } else if (before) {
            run[--i].end = end;
        } else if (after) {
            run[i].at = at;
        } else if (at == lo) {  // (the lowest block, alone: the gap's)
            lo = end;
            return;
        } else {
            insert(i, at, end);
            return;
        }
        if (i == 0 && run[0].at == lo) {
            lo = run[0].end;
            erase(0);
        }
    }
    // the block at `at` made `to` pages from `from`, where it is; false: it cannot grow there
    bool resize(std::uint32_t at, std::uint32_t from, std::uint32_t to) {
        if (to == from) return true;
        if (to < from) {
            give(at + to, from - to);
            return true;
        }
        const std::uint32_t i = past(at);
        if (i == n || run[i].at != at + from || run[i].end - run[i].at < to - from) return false;
        run[i].at += to - from;
        if (run[i].at == run[i].end) erase(i);
        return true;
    }
    std::uint32_t free_pages() const {
        std::uint32_t s = 0;
        for (std::uint32_t i = 0; i < n; ++i) s += run[i].end - run[i].at;
        return s;
    }
    std::uint32_t largest() const {
        std::uint32_t s = 0;
        for (std::uint32_t i = 0; i < n; ++i)
            if (run[i].end - run[i].at > s) s = run[i].end - run[i].at;
        return s;
    }
};

}  // namespace rac1
