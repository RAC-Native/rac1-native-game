// malloc's memory in two parts, so that a large block still finds a place after an hour of play (2026-12-26: a quarter of an hour on
// Kerwan, then a custom level: 181 MB free, and neither its 44 MB of classes nor a 32 MB read had one).
//
// newlib's malloc is one heap growing from one end. A level's textures, meshes and files - hundreds of blocks from 64 KB to tens of MB - lie
// in it among the thousands of small ones the game keeps (strings, maps, the renderers' tables): when the level goes, its memory comes back
// in pieces with a small block that stays between each two, and the next level's large blocks fit in none. Here a block of 64 KB or more
// (RAC1_WIIU_BIG_KB; 0: none) is taken in whole 4 KB pages from the memory's other end, downwards; newlib's heap keeps the small ones and
// grows upwards; the space between the two is whoever's comes first. The large blocks of a level go together and leave one piece.
//
//   heap's start | small blocks -> |      the gap      | <- large blocks, the free runs between them | the EE's RAM | large blocks | its end
//
// (the EE's RAM: only with it at its fixed place, wiiu_ee_map.h; the piece past it is the large blocks' alone)
//
// A part that is full takes from the other: a small block with no gap left gets pages of its own, a large one with no run and no gap a
// chunk of newlib's. Which part a block is of is told by its address: newlib's are all below its break, the large ones all above.
// The lock is newlib's own (__malloc_lock, recursive). -Wl,--wrap of the functions below: CMakeLists.txt.
#include "wiiu_heap.h"

#include "wiiu_page_runs.h"

#include <coreinit/debug.h>
#include <coreinit/memexpheap.h>
#include <coreinit/memory.h>
#include <coreinit/thread.h>
#include <coreinit/time.h>

#include <malloc.h>
#include <reent.h>
#include <unistd.h>

#include <cerrno>
#include <cstdarg>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include <rac/ps2/ee_memory.h>

extern "C" {
void* __real__malloc_r(struct _reent*, std::size_t);
void __real__free_r(struct _reent*, void*);
void* __real__memalign_r(struct _reent*, std::size_t, std::size_t);
std::size_t __real__malloc_usable_size_r(struct _reent*, void*);
struct mallinfo __real__mallinfo_r(struct _reent*);
void* __real___wut_sbrk_r(struct _reent*, std::ptrdiff_t);
void __malloc_lock(struct _reent*);
void __malloc_unlock(struct _reent*);
extern char* __malloc_sbrk_base;  // (newlib's: its heap's first chunk, and its bins: [2] the top chunk)
extern void* __malloc_av_[];
void* __wrap__malloc_r(struct _reent*, std::size_t);
void __wrap__free_r(struct _reent*, void*);
std::size_t __wrap__malloc_usable_size_r(struct _reent*, void*);
}

namespace {
using std::size_t;
using u32 = std::uint32_t;

constexpr u32 kPage = 4096;
constexpr u32 kMem2 = 0x10000000u, kMem2End = 0x50000000u;  // (where MEM2 can be)
#if defined(RAC_PS2_EE_DIRECT) && RAC_PS2_EE_DIRECT
constexpr u32 kHole = RAC_PS2_EE_DIRECT_BASE, kHoleEnd = kHole + 0x10010000u;  // (wiiu_ee_map.cpp's kRam, kRamEnd)
#else
constexpr u32 kHole = 0, kHoleEnd = 0;
#endif

u32 g_big_min = 64u << 10;                // the smallest large block
u32 g_heap = 0, g_heap_end = 0;           // MEM2 as wut takes it whole (__init_wut_sbrk_heap: one block of the system's heap)
volatile u32 g_brk = 0;                   // the small blocks' end
// (constinit: malloc is called before the static constructors, and one that ran here would forget what it had given by then)
constinit rac1::PageRuns<8192> g_runs{};  // the large blocks' free pages, by their number (address / kPage)
std::uint16_t g_len[(kMem2End - kMem2) / kPage + 1];  // each large block's pages, at its first page: below 0x8000, or 0x8000 and the high bits, the low 15 at the next page
u32 g_used = 0, g_most = 0, g_blocks = 0;  // the large blocks' pages, the most ever, their number
// Peak reserved arena (mallinfo.arena), including holes in newlib's small heap.
// Only sbrk and the large page allocator can increase it. Both hold malloc's lock.
u32 g_arena_peak = 0;
void note_arena() {
    const u32 now = g_brk - g_heap + g_used * kPage;
    if (now > g_arena_peak) g_arena_peak = now;
}
u32 g_color = 0;
volatile int g_plain = 0;  // (newlib's memalign at work under the lock: what it asks malloc for must be a chunk of newlib's)

u32 len_of(u32 page) {
    const u32 i = page - kMem2 / kPage, v = g_len[i];
    return v < 0x8000u ? v : (v & 0x7fffu) << 15 | g_len[i + 1];
}
void set_len(u32 page, u32 was, u32 pages) {
    const u32 i = page - kMem2 / kPage;
    if (was >= 0x8000u) g_len[i + 1] = 0;
    if (pages < 0x8000u) {
        g_len[i] = static_cast<std::uint16_t>(pages);
        return;
    }
    g_len[i] = static_cast<std::uint16_t>(0x8000u | pages >> 15);
    g_len[i + 1] = static_cast<std::uint16_t>(pages & 0x7fffu);
}

// The small blocks in use, by their headers, kept as they come and go: mallinfo finds it by a walk through all the free ones, with the lock
// held. On Kerwan that is 6 to 9 ms with the interrupts off, on the core that asks and on any that wants a block meanwhile: the sound
// missed two or three of its 3 ms frames each time, every other second (found 2026-12-30), and the picture was late
u32 g_small = 0;  // (under the lock)
inline u32 chunk_of(const void* p) { return static_cast<const u32*>(p)[-1] & ~7u; }
void* small_malloc(struct _reent* r, size_t n) {
    __malloc_lock(r);
    void* const p = __real__malloc_r(r, n);
    if (p != nullptr) g_small += chunk_of(p);
    __malloc_unlock(r);
    return p;
}
void small_free(struct _reent* r, void* p) {
    __malloc_lock(r);
    g_small -= chunk_of(p);
    __real__free_r(r, p);
    __malloc_unlock(r);
}

// (under the lock)
bool heap_start(struct _reent* r) {
    if (g_heap != 0) return true;
    void* const h = __real___wut_sbrk_r(r, 0);
    if (h == nullptr || h == reinterpret_cast<void*>(-1)) return false;  // (no heap yet)
    const u32 at = reinterpret_cast<u32>(h), end = at + MEMGetSizeForMBlockExpHeap(h);
    const bool holed = kHole != 0 && at < kHole && end > kHoleEnd;
    g_runs.start((holed ? kHole : end) / kPage);
    if (holed) g_runs.give((kHoleEnd + kPage - 1) / kPage, end / kPage - (kHoleEnd + kPage - 1) / kPage);
    g_heap_end = end;
    g_brk = at;
    g_heap = at;
    return true;
}

// This thread is in newlib's memalign (any other waits for the lock and then finds it done)
bool plain(struct _reent* r) {
    if (g_plain == 0) return false;
    __malloc_lock(r);
    const bool mine = g_plain != 0;
    __malloc_unlock(r);
    return mine;
}

// ---- testing, RAC1_WIIU_HEAP_CHECK=1 (2 as well: a new block filled with 0xcd) ------------------------------------------
// Each block with a tail past what was asked for: 0xa5 up to it, who asked (six return addresses), its place and its size. Looked at when
// the block is freed and, with malloc's own links, for all of them once a frame (wiiu_heap_check): a write past a block's end is told with
// the block's owner, not met an hour later in malloc's lists. What is freed is filled with 0xdd: a large block's pages must hold it still
// when they are given again
constinit int g_check = 0;
constexpr u32 kTail = 32, kTailPlace = 0x51ab1e55u, kTailSize = 0x7a11ed00u;
u32 g_old[2048];  // (the blocks there before the check began: no tail)
u32 g_old_n = 0, g_old_top = 0, g_told = 0;
char g_text[24576];  // (what is told, kept while the lock is held: nothing may wait then; tell_out prints it)
u32 g_text_n = 0;
__attribute__((format(printf, 1, 2))) void tell(const char* fmt, ...) {
    va_list a;
    va_start(a, fmt);
    const int n = std::vsnprintf(g_text + g_text_n, sizeof g_text - g_text_n, fmt, a);
    va_end(a);
    if (n > 0) g_text_n = g_text_n + static_cast<u32>(n) < sizeof g_text ? g_text_n + static_cast<u32>(n) : sizeof g_text - 1;
}
void tell_out(struct _reent* r) {
    static volatile bool in = false;
    if (g_text_n == 0 || in) return;
    in = true;
    static char line[sizeof g_text];
    __malloc_lock(r);
    std::memcpy(line, g_text, g_text_n);
    line[g_text_n] = 0;
    g_text_n = 0;
    __malloc_unlock(r);
    std::fputs(line, stdout);
    std::fflush(stdout);
    in = false;
}
std::uint8_t g_dead[(kMem2End - kMem2) / kPage / 8];  // (the pages filled with 0xdd)
struct Freed {
    u32 at, pages, was[6], by[6];
};
Freed g_freed[512];
u32 g_freed_n = 0;

// the callers' return addresses, `skip` of the nearest left out
__attribute__((noinline)) void callers(u32* out, u32 n, u32 skip) {
    u32 sp;
    __asm__ volatile("mr %0,1" : "=r"(sp));
    for (u32 i = 0; i < n; ++i) out[i] = 0;
    for (u32 i = 0; i < n + skip; ++i) {
        const u32 up = *reinterpret_cast<const u32*>(sp);
        if (up <= sp || up - sp > (4u << 20) || (up & 3) != 0) return;
        if (i >= skip) out[i - skip] = reinterpret_cast<const u32*>(up)[1];
        sp = up;
    }
}
__attribute__((noinline)) void tail_put(void* p, u32 usable, u32 n) {
    auto* b = static_cast<std::uint8_t*>(p);
    auto* e = reinterpret_cast<u32*>(b + usable);
    e[-1] = n ^ kTailSize;
    e[-2] = reinterpret_cast<u32>(p) ^ kTailPlace;
    callers(e - 8, 6, 3);
    for (u32 i = n; i < usable - kTail; ++i) b[i] = 0xa5;
}
bool old_block(u32 p, bool drop) {
    if (p > g_old_top) return false;
    for (u32 i = 0; i < g_old_n; ++i)
        if (g_old[i] == p) {
            if (drop) g_old[i] = g_old[--g_old_n];
            return true;
        }
    return false;
}
void tell_callers(const char* what, const u32* a) {
    tell("[heap check]   %s", what);
    for (int i = 0; i < 6; ++i) tell(" %08x", a[i]);
    tell("\n");
}
// the block's tail as it was written; not: told (`where`)
bool tail_look(const void* p, u32 usable, const char* where) {
    const auto* b = static_cast<const std::uint8_t*>(p);
    const auto* e = reinterpret_cast<const u32*>(b + usable);
    const u32 n = e[-1] ^ kTailSize;
    const bool place = e[-2] == (reinterpret_cast<u32>(p) ^ kTailPlace), size = usable >= kTail && n <= usable - kTail;
    u32 at = n;
    if (place && size)
        while (at < usable - kTail && b[at] == 0xa5) ++at;
    if (place && size && at == usable - kTail) return true;
    if (g_told++ < 40) {
        tell("[heap check] %s: the block %p of %u bytes (%u with its room) written past its end%s, first at +%u\n", where, p, n, usable,
                    place && size ? "" : ", its tail too", place && size ? at : usable - kTail);
        tell_callers("asked for by", e - 8);
        for (u32 i = usable - kTail - (usable >= kTail + 64 ? 64 : 0); i + 16 <= usable; i += 16) {
            const auto* w = reinterpret_cast<const u32*>(b + i);
            tell("[heap check]   +%u: %08x %08x %08x %08x\n", i, w[0], w[1], w[2], w[3]);
        }
    }
    return false;
}
// (under the lock) a large block's pages given: still as they were left when they were freed
void pages_look(u32 at, u32 pages) {
    for (u32 k = at; k < at + pages; ++k) {
        const u32 i = k - kMem2 / kPage;
        if ((g_dead[i / 8] & (1u << (i & 7))) == 0) continue;
        g_dead[i / 8] &= static_cast<std::uint8_t>(~(1u << (i & 7)));
        const auto* w = reinterpret_cast<const u32*>(k * kPage);
        u32 j = 0;
        while (j < kPage / 4 && w[j] == 0xddddddddu) ++j;
        if (j == kPage / 4 || g_told++ >= 40) continue;
        tell("[heap check] the page %08x written after it was freed, first at +%u: %08x %08x %08x %08x\n", k * kPage, j * 4, w[j], w[j + 1 < 1024 ? j + 1 : j],
                    w[j + 2 < 1024 ? j + 2 : j], w[j + 3 < 1024 ? j + 3 : j]);
        for (u32 f = 0; f < g_freed_n && f < 512; ++f) {
            const Freed& x = g_freed[(g_freed_n - 1 - f) & 511];
            if (k < x.at || k >= x.at + x.pages) continue;
            tell("[heap check]   of the block %08x, %u pages\n", x.at * kPage, x.pages);
            tell_callers("asked for by", x.was);
            tell_callers("freed by", x.by);
            break;
        }
    }
}

__attribute__((noinline)) void tell_callers_now(const char* what) {
    u32 a[6];
    callers(a, 6, 3);
    tell_callers(what, a);
}

bool is_big(const void* p) { return g_heap != 0 && reinterpret_cast<u32>(p) >= g_brk && reinterpret_cast<u32>(p) < g_heap_end; }

void* big_alloc(struct _reent* r, size_t n, size_t align, size_t room = 0) {
    void* p = nullptr;
    const u32 asked = static_cast<u32>(n);
    if (g_check != 0) n += kTail;
    if (n <= 0x40000000u) {
        const u32 pages = n == 0 ? 1 : static_cast<u32>((n + room + kPage - 1) / kPage);
        __malloc_lock(r);
        if (heap_start(r)) {
            const u32 at = g_runs.take(pages, align <= kPage ? 1 : static_cast<u32>(align / kPage), (g_brk + kPage - 1) / kPage);
            if (at != 0) {
                set_len(at, 0, pages);
                g_used += pages;
                note_arena();
                ++g_blocks;
                if (g_used > g_most) g_most = g_used;
                // (arrays read side by side must not all start at the same place of the caches: a block's start moved by what its last page has over)
                u32 color = 0;
                if (align <= 8) {
                    const u32 over = pages * kPage - static_cast<u32>(n);
                    g_color = (g_color + 5) & 15;
                    color = g_color * 256;
                    if (color > over) color = over & ~31u;
                    if (color >= kPage) color = 0;
                }
                p = reinterpret_cast<void*>(at * kPage + color);
                if (g_check != 0) {
                    pages_look(at, pages);
                    if (g_check == 2) std::memset(p, 0xcd, asked);
                    tail_put(p, pages * kPage - color, asked);
                }
            }
        }
        __malloc_unlock(r);
    }
    return p;
}

void big_free(struct _reent* r, void* p) {
    const u32 at = reinterpret_cast<u32>(p) / kPage;
    __malloc_lock(r);
    const u32 pages = len_of(at);
    if (pages != 0 && g_check != 0) {
        const u32 usable = pages * kPage - (reinterpret_cast<u32>(p) & (kPage - 1));
        Freed& f = g_freed[g_freed_n++ & 511];
        f = {at, pages, {}, {}};
        if (!old_block(reinterpret_cast<u32>(p), true)) {
            tail_look(p, usable, "freed");
            std::memcpy(f.was, reinterpret_cast<const u32*>(static_cast<const std::uint8_t*>(p) + usable) - 8, sizeof f.was);
        }
        callers(f.by, 6, 3);
        std::memset(reinterpret_cast<void*>(at * kPage), 0xdd, pages * kPage);
        for (u32 k = at; k < at + pages; ++k) g_dead[(k - kMem2 / kPage) / 8] |= static_cast<std::uint8_t>(1u << ((k - kMem2 / kPage) & 7));
    }
    if (pages != 0) {
        set_len(at, pages, 0);
        g_used -= pages;
        --g_blocks;
        g_runs.give(at, pages);
    }
    __malloc_unlock(r);
    if (g_check != 0) tell_out(r);
    if (pages == 0) std::fprintf(stderr, "[heap] free(%p): no block starts there\n", p);
}

// ---- the game's thread's own small blocks -------------------------------------------------------------------------------
// A step asks for a few hundred small blocks and gives them back before it ends (vectors, the network's queues). Each of the two takes
// malloc's lock, a spin lock with the interrupts off, and looks through its bins: 0.5 ms a step with two players. A block of 8 KB at most
// that this thread frees waits in the list of its size instead, and the next one asked for of that size is it. Only this thread touches the
// lists, so there is no lock; for newlib the block stays in use. (RAC1_WIIU_HEAP_OWN=0: none)
// wut's malloc wants 64 bytes or more at the start of a line of the caches and asks memalign for them, which takes the lock three times and
// cuts the block from a larger one: those have lists of their own (a block that starts a line; of its size, or 8 bytes more, as memalign
// leaves it when what is over makes no block)
constexpr u32 kOwnTop = 8200;          // the largest kept: newlib's size of it, with the word before it
constexpr u32 kOwnBytes = 256u << 10;  // the bytes kept at most
constexpr u32 kLine = 64;
OSThread* g_own_thread = nullptr;
const char* volatile g_own_name = nullptr;  // (its name, from when it is made to its own first block)
void *g_own[kOwnTop / 8 + 1], *g_own_line[kOwnTop / 8 + 2];  // (by size / 8; own_take_line looks one past the last; the next one's address in a block's first word)
u32 g_own_bytes = 0, g_own_hits = 0, g_own_asked = 0;
__attribute__((noinline)) bool own_find() {
    OSThread* const t = OSGetCurrentThread();
    const char *const name = OSGetThreadName(t), *const want = g_own_name;
    if (name == nullptr || want == nullptr || std::strcmp(name, want) != 0) return false;
    g_own_thread = t;
    g_own_name = nullptr;
    return true;
}
inline bool own_thread() { return g_own_thread != nullptr ? g_own_thread == OSGetCurrentThread() : g_own_name != nullptr && own_find(); }
inline u32 own_size(size_t n) { return n <= 12 ? 16 : (static_cast<u32>(n) + 11) & ~7u; }  // (newlib's request2size)
inline void* own_from(void*& list, u32 size) {
    void* const p = list;
    if (p != nullptr) {
        list = *static_cast<void**>(p);
        g_own_bytes -= size;
        ++g_own_hits;
    }
    return p;
}
inline void* own_take(size_t n) {
    const u32 size = own_size(n);
    ++g_own_asked;
    return own_from(g_own[size / 8], size);
}
inline void* own_take_line(size_t n) {
    const u32 size = own_size(n);
    ++g_own_asked;
    void* const p = own_from(g_own_line[size / 8], size);
    return p != nullptr ? p : own_from(g_own_line[size / 8 + 1], size + 8);
}
// Too much kept: 16 KB given back, from the lists in turn, so that what nobody asks for any more does not fill them for good
u32 g_own_hand = 0;
__attribute__((noinline)) void own_room(struct _reent* r) {
    constexpr u32 kLists = kOwnTop / 8 + 1;
    for (u32 i = 0; i < 2 * kLists && g_own_bytes > kOwnBytes - (16u << 10); ++i) {
        g_own_hand = g_own_hand + 1 < 2 * kLists ? g_own_hand + 1 : 0;
        void*& list = g_own_hand < kLists ? g_own[g_own_hand] : g_own_line[g_own_hand - kLists];
        while (list != nullptr && g_own_bytes > kOwnBytes - (16u << 10)) {
            void* const p = list;
            list = *static_cast<void**>(p);
            g_own_bytes -= static_cast<const u32*>(p)[-1] & ~7u;
            small_free(r, p);
        }
    }
}
inline bool own_keep(struct _reent* r, void* p) {
    const u32 size = static_cast<const u32*>(p)[-1] & ~7u;
    if (size > kOwnTop) return false;
    if (g_own_bytes + size > kOwnBytes) own_room(r);
    void*& list = size > kLine && (reinterpret_cast<u32>(p) & (kLine - 1)) == 0 ? g_own_line[size / 8] : g_own[size / 8];
    *static_cast<void**>(p) = list;
    list = p;
    g_own_bytes += size;
    return true;
}

const bool g_log = std::getenv("RAC1_WIIU_HEAP_LOG") != nullptr && std::atoi(std::getenv("RAC1_WIIU_HEAP_LOG")) != 0;
[[maybe_unused]] const bool g_set = [] {  // (the settings are there before the static constructors: wiiu_main.cpp's __wrap___init)
    if (const char* e = std::getenv("RAC1_WIIU_BIG_KB"); e != nullptr && *e != 0) {
        const int kb = std::atoi(e);
        g_big_min = kb <= 0 ? 0xffffffffu : static_cast<u32>(kb < 4 ? 4 : kb) << 10;
    }
    return true;
}();
}  // namespace

extern "C" {
void* __wrap___wut_sbrk_r(struct _reent* r, std::ptrdiff_t by) {  // (malloc's lock is its lock)
    if (!heap_start(r)) return __real___wut_sbrk_r(r, by);
    const u32 at = g_brk, end = at + static_cast<u32>(by);
    if (by > 0 ? end < at || end > g_runs.lo * kPage : end < g_heap || end > at) {
        r->_errno = ENOMEM;
        return reinterpret_cast<void*>(-1);
    }
    g_brk = end;
    note_arena();
    if (g_check != 0 && by > 0)
        for (u32 k = at / kPage; k <= (end - 1) / kPage; ++k) g_dead[(k - kMem2 / kPage) / 8] &= static_cast<std::uint8_t>(~(1u << ((k - kMem2 / kPage) & 7)));
    return reinterpret_cast<void*>(at);
}

// (asked by the program itself, not by malloc - which has the one above: how much of MEM2 malloc has not got to, as MEM2's end less this.
// The engine's memory_left adds newlib's own free bytes to it, mallinfo's)
void* __wrap_sbrk(std::ptrdiff_t by) {
    if (by != 0) {
        errno = ENOMEM;
        return reinterpret_cast<void*>(-1);
    }
    u32 m2 = 0, m2_size = 0;
    OSGetMemBound(OS_MEM2, &m2, &m2_size);
    const WiiuHeap h = wiiu_heap();
    return reinterpret_cast<void*>(m2 + m2_size - (h.gap + h.big_free));
}

void* __wrap__malloc_r(struct _reent* r, size_t n) {
    if (n <= kOwnTop - 8 && own_thread())
        if (void* const p = own_take(n)) return p;
    const bool big = n >= g_big_min && !plain(r);
    if (big)
        if (void* p = big_alloc(r, n, 8)) return p;
    if (g_check != 0 && !plain(r)) {
        __malloc_lock(r);
        void* const q = small_malloc(r, n + kTail);
        if (q != nullptr) {
            if (g_check == 2) std::memset(q, 0xcd, n);
            tail_put(q, static_cast<u32>(__real__malloc_usable_size_r(r, q)), static_cast<u32>(n));
        }
        __malloc_unlock(r);
        return q != nullptr || big ? q : big_alloc(r, n, 8);
    }
    void* p = small_malloc(r, n);  // (a large one: a chunk between the small blocks, if one is as large)
    return p != nullptr || big || plain(r) ? p : big_alloc(r, n, 8);
}

void __wrap__free_r(struct _reent* r, void* p) {
    if (p == nullptr) return;
    if (is_big(p)) {
        big_free(r, p);
        return;
    }
    if (own_thread() && own_keep(r, p)) return;
    if (g_check != 0 && !plain(r)) {
        __malloc_lock(r);
        const u32 usable = static_cast<u32>(__real__malloc_usable_size_r(r, p));
        if (!old_block(reinterpret_cast<u32>(p), true)) {
            if (tail_look(p, usable, "freed")) std::memset(p, 0xdd, usable);
            else tell_callers_now("freed by");
        }
        small_free(r, p);
        __malloc_unlock(r);
        tell_out(r);
        return;
    }
    small_free(r, p);
}

// (newlib's own looks at the header before the block, which a large one has not; and it does not clear what comes fresh from the break)
void* __wrap__calloc_r(struct _reent* r, size_t n, size_t size) {
    if (size != 0 && n > 0x7fffffffu / size) {
        r->_errno = ENOMEM;
        return nullptr;
    }
    void* p = __wrap__malloc_r(r, n * size);
    if (p != nullptr) std::memset(p, 0, n * size);
    return p;
}

void* __wrap__memalign_r(struct _reent* r, size_t align, size_t n) {
    if (align <= 8) return __wrap__malloc_r(r, n);
    if (align == kLine && n >= kLine && n <= kOwnTop - 8 && own_thread())
        if (void* const p = own_take_line(n)) return p;
    const bool big = n >= g_big_min || (g_big_min != 0xffffffffu && align + n + 64 >= g_big_min);  // (newlib's asks malloc for that much)
    if (big)
        if (void* p = big_alloc(r, n, align)) return p;
    __malloc_lock(r);
    g_plain = g_plain + 1;
    void* p = __real__memalign_r(r, align, g_check != 0 ? n + kTail : n);
    g_plain = g_plain - 1;
    if (p != nullptr && g_check != 0) tail_put(p, static_cast<u32>(__real__malloc_usable_size_r(r, p)), static_cast<u32>(n));
    __malloc_unlock(r);
    return p != nullptr || big ? p : big_alloc(r, n, align);
}

size_t __wrap__malloc_usable_size_r(struct _reent* r, void* p) {
    if (p == nullptr) return 0;
    const size_t tail = g_check != 0 && !old_block(reinterpret_cast<u32>(p), false) ? kTail : 0;
    if (!is_big(p)) return __real__malloc_usable_size_r(r, p) - tail;
    __malloc_lock(r);
    const u32 pages = len_of(reinterpret_cast<u32>(p) / kPage);
    __malloc_unlock(r);
    return pages * kPage - (reinterpret_cast<u32>(p) & (kPage - 1)) - tail;
}

void* __wrap__realloc_r(struct _reent* r, void* p, size_t n) {
    if (p == nullptr) return __wrap__malloc_r(r, n);
    if (g_check != 0) {  // (moved, always)
        const size_t had = __wrap__malloc_usable_size_r(r, p);
        void* const q = __wrap__malloc_r(r, n);
        if (q == nullptr) return nullptr;
        std::memcpy(q, p, had < n ? had : n);
        __wrap__free_r(r, p);
        return q;
    }
    if (!is_big(p)) {  // (kept if it is large enough and half used, else moved: newlib's grows it in place and cuts it, which g_small would not see)
        const size_t have = __real__malloc_usable_size_r(r, p);
        if (n != 0 && n <= have && (have <= kLine || n >= have / 2)) return p;
        void* q = n != 0 ? __wrap__malloc_r(r, n) : nullptr;
        if (q == nullptr && n != 0) return nullptr;
        if (q != nullptr) std::memcpy(q, p, have < n ? have : n);
        __wrap__free_r(r, p);
        return q;
    }
    if (n > 0x40000000u) {
        r->_errno = ENOMEM;
        return nullptr;
    }
    const u32 at = reinterpret_cast<u32>(p) / kPage, off = reinterpret_cast<u32>(p) & (kPage - 1);
    const u32 want = static_cast<u32>((off + n + kPage - 1) / kPage);
    __malloc_lock(r);
    const u32 have = len_of(at);
    const bool stay = n >= g_big_min / 2 && ((want <= have && have - want <= want / 4) || g_runs.resize(at, have, want));
    if (stay && !(want <= have && have - want <= want / 4)) {
        set_len(at, have, want);
        g_used += want - have;
        note_arena();
        if (g_used > g_most) g_most = g_used;
    }
    __malloc_unlock(r);
    if (stay) return p;
    const size_t held = static_cast<size_t>(have) * kPage - off;
    void* q = n >= g_big_min ? big_alloc(r, n, 8, n > held ? n / 8 : 0) : nullptr;  // (one that grows: with room to grow again)
    if (q == nullptr) q = __wrap__malloc_r(r, n);
    if (q == nullptr) return n <= held ? p : nullptr;
    std::memcpy(q, p, held < n ? held : n);
    big_free(r, p);
    return q;
}

struct mallinfo __wrap__mallinfo_r(struct _reent* r) {  // (fordblks: the small blocks' part alone; the rest is __wrap_sbrk's)
    struct mallinfo mi {};
    __malloc_lock(r);
    heap_start(r);
    mi.arena = g_brk - g_heap + g_used * kPage;
    mi.uordblks = g_small + g_used * kPage;
    mi.fordblks = g_brk - g_heap - g_small;
    __malloc_unlock(r);
    return mi;
}
}  // extern "C"

void wiiu_heap_own(const char* name) {
    static const bool on = std::getenv("RAC1_WIIU_HEAP_OWN") == nullptr || std::atoi(std::getenv("RAC1_WIIU_HEAP_OWN")) != 0;
    if (on && g_check == 0) g_own_name = name;
}

WiiuHeap wiiu_heap() {
    WiiuHeap h{};
    __malloc_lock(_REENT);
    heap_start(_REENT);
    h.arena_peak = g_arena_peak;
    h.small_used = g_small;
    h.small_free = g_brk - g_heap - g_small;
    h.small_end = g_brk;
    h.big_used = g_used * kPage;
    h.big_blocks = g_blocks;
    h.big_most = g_most * kPage;
    h.big_free = g_runs.free_pages() * kPage;
    h.big_largest = g_runs.largest() * kPage;
    h.gap = g_runs.lo * kPage - g_brk;
    __malloc_unlock(_REENT);
    return h;
}

void wiiu_heap_verify() {
    const OSTime t0 = OSGetSystemTime();
    __malloc_lock(_REENT);
    const struct mallinfo mi = __real__mallinfo_r(_REENT);
    const u32 used = g_small, free = g_brk - g_heap - g_small;
    __malloc_unlock(_REENT);
    const double ms = static_cast<double>(OSTicksToMicroseconds(OSGetSystemTime() - t0)) / 1000.0;
    std::printf("[heap] the small blocks: %u bytes in use and %u free by the count, %u and %u by malloc's walk (%u pieces, %.2f ms)\n", used, free, static_cast<u32>(mi.uordblks),
                static_cast<u32>(mi.fordblks), static_cast<u32>(mi.ordblks), ms);
}

void wiiu_heap_line(char* out, std::uint32_t size) {
    const WiiuHeap h = wiiu_heap();
    std::snprintf(out, size, "small blocks %u KB, %u KB free between them; %u large blocks %u KB (%u at most), %u KB free between them, the largest piece %u KB; %u KB between the two; the game's thread: %u small blocks asked for, %u of its own (%u KB kept)",
                  h.small_used >> 10, h.small_free >> 10, h.big_blocks, h.big_used >> 10, h.big_most >> 10, h.big_free >> 10, h.big_largest >> 10, h.gap >> 10, g_own_asked, g_own_hits, g_own_bytes >> 10);
}

bool wiiu_heap_leaves(std::uint32_t from, std::uint32_t to) {
    __malloc_lock(_REENT);
    const bool ok = heap_start(_REENT) && kHole == from && kHoleEnd == to && g_heap < from && g_heap_end > to && g_brk <= from;
    __malloc_unlock(_REENT);
    return ok;
}

void wiiu_heap_log() {
    if (!g_log) return;
    struct Size {
        u32 used, used_n, free, free_n;
    };
    static Size s[32], b[32];
    std::memset(s, 0, sizeof s);
    std::memset(b, 0, sizeof b);
    auto of = [](u32 n) { return 31 - __builtin_clz(n | 1); };
    __malloc_lock(_REENT);
    // newlib's chunks: {the size of the one before, its own size | 1 when the one before is in use}, one after the other up to the top one
    const u32 top = reinterpret_cast<u32>(__malloc_av_[2]);
    for (u32 c = (reinterpret_cast<u32>(__malloc_sbrk_base) + 7) & ~7u; c >= g_heap && c < top;) {
        const u32 n = reinterpret_cast<const u32*>(c)[1] & ~7u;
        if (n < 16 || c + n > top) break;
        Size& z = s[of(n)];
        if ((reinterpret_cast<const u32*>(c + n)[1] & 1) != 0) z.used += n, ++z.used_n;
        else z.free += n, ++z.free_n;
        c += n;
    }
    for (u32 p = g_runs.lo; p < g_heap_end / kPage; ++p) {
        const u32 n = len_of(p);
        if (n == 0) continue;
        Size& z = b[of(n * kPage)];
        z.used += n * kPage, ++z.used_n;
        p += n - 1;
    }
    for (u32 i = 0; i < g_runs.n; ++i) {
        const u32 n = (g_runs.run[i].end - g_runs.run[i].at) * kPage;
        Size& z = b[of(n)];
        z.free += n, ++z.free_n;
    }
    __malloc_unlock(_REENT);
    char line[256];
    wiiu_heap_line(line, sizeof line);
    std::printf("[heap] %s\n", line);
    for (int part = 0; part < 2; ++part)
        for (int i = 0; i < 32; ++i) {
            const Size& z = part == 0 ? s[i] : b[i];
            if (z.used_n + z.free_n == 0) continue;
            std::printf("[heap]   %s of %8u bytes and more: %6u in use (%7u KB), %5u free (%7u KB)\n", part == 0 ? "small" : "large", 1u << i, z.used_n, z.used >> 10, z.free_n, z.free >> 10);
        }
}

// (see the header) every block in use by who asked for it: the tails' six return addresses, the most bytes first
void wiiu_heap_who(const char* where) {
    if (g_check == 0) return;
    struct Who {
        u32 a[6], bytes, n;
    };
    constexpr u32 kWho = 8192;
    static Who* const w = static_cast<Who*>(std::malloc(kWho * (sizeof(Who) + sizeof(u32))));  // (testing alone: made at the first list)
    if (w == nullptr) return;
    u32* const top_of = reinterpret_cast<u32*>(w + kWho);
    std::memset(w, 0, kWho * sizeof(Who));
    u32 kinds = 0, lost = 0, old_n = 0, old_bytes = 0, small_n = 0, small_bytes = 0, large_n = 0, large_bytes = 0;
    const auto add = [&](const u32* a, u32 bytes) {
        u32 h = 2166136261u;
        for (int i = 0; i < 6; ++i) h = (h ^ a[i]) * 16777619u;
        h ^= h >> 15;
        for (u32 k = 0; k < kWho; ++k) {
            Who& x = w[(h + k) & (kWho - 1)];
            if (x.n == 0) {
                if (kinds >= kWho - 64) break;
                ++kinds;
                std::memcpy(x.a, a, sizeof x.a);
            } else if (std::memcmp(x.a, a, sizeof x.a) != 0) {
                continue;
            }
            x.bytes += bytes;
            ++x.n;
            return;
        }
        lost += bytes;
    };
    __malloc_lock(_REENT);
    const u32 top = reinterpret_cast<u32>(__malloc_av_[2]);
    for (u32 c = (reinterpret_cast<u32>(__malloc_sbrk_base) + 7) & ~7u; c >= g_heap && c < top;) {
        const u32 n = reinterpret_cast<const u32*>(c)[1] & ~7u;
        if (n < 16 || c + n > top) break;
        if ((reinterpret_cast<const u32*>(c + n)[1] & 1) != 0) {
            ++small_n, small_bytes += n;
            const auto* e = reinterpret_cast<const u32*>(c + 8 + n - 4);
            if ((e[-2] ^ kTailPlace) == c + 8) add(e - 8, n);
            else ++old_n, old_bytes += n;  // (there before the check, or asked for with an alignment: its chunk starts before it)
        }
        c += n;
    }
    for (u32 p = g_runs.lo; p < g_heap_end / kPage; ++p) {
        const u32 n = len_of(p);
        if (n == 0) continue;
        ++large_n, large_bytes += n * kPage;
        const auto* e = reinterpret_cast<const u32*>((p + n) * kPage);
        if ((e[-2] ^ kTailPlace) / kPage == p) add(e - 8, n * kPage);
        else ++old_n, old_bytes += n * kPage;
        p += n - 1;
    }
    __malloc_unlock(_REENT);
    u32 m = 0;
    for (u32 i = 0; i < kWho; ++i)
        if (w[i].n != 0) top_of[m++] = i;
    for (u32 i = 0; i < m && i < 160; ++i) {  // (the first ones in order: few of them)
        u32 best = i;
        for (u32 k = i + 1; k < m; ++k)
            if (w[top_of[k]].bytes > w[top_of[best]].bytes) best = k;
        const u32 t = top_of[i];
        top_of[i] = top_of[best];
        top_of[best] = t;
    }
    std::printf("[who] %s: %u small blocks %u KB, %u large %u KB; %u askers, %u KB of blocks with none (%u), %u KB not counted\n", where, small_n, small_bytes >> 10, large_n, large_bytes >> 10, m,
                old_bytes >> 10, old_n, lost >> 10);
    for (u32 i = 0; i < m && i < 160; ++i) {
        const Who& x = w[top_of[i]];
        std::printf("[who] %s: %u %u %08x %08x %08x %08x %08x %08x\n", where, x.bytes >> 10, x.n, x.a[0], x.a[1], x.a[2], x.a[3], x.a[4], x.a[5]);
        if (i % 16 == 15) OSSleepTicks(OSMillisecondsToTicks(30));  // (the log's)
    }
}

// (see the header) the check begun: the blocks there already have no tail
void wiiu_heap_check_start(int mode) {
    if (mode == 0 || g_check != 0) return;
    g_own_thread = nullptr;  // (each block looked at as it goes)
    g_own_name = nullptr;
    __malloc_lock(_REENT);
    if (heap_start(_REENT)) {
        const u32 top = reinterpret_cast<u32>(__malloc_av_[2]);
        bool all = true;
        auto add = [&all](u32 p) { 
            if (g_old_n == 2048) all = false;
            else g_old[g_old_n++] = p, g_old_top = p > g_old_top ? p : g_old_top;
        };
        for (u32 c = (reinterpret_cast<u32>(__malloc_sbrk_base) + 7) & ~7u; c >= g_heap && c < top;) {
            const u32 n = reinterpret_cast<const u32*>(c)[1] & ~7u;
            if (n < 16 || c + n > top) break;
            if ((reinterpret_cast<const u32*>(c + n)[1] & 1) != 0) add(c + 8);
            c += n;
        }
        for (u32 p = g_runs.lo; p < g_heap_end / kPage; ++p)
            if (const u32 n = len_of(p); n != 0) all = false, p += n - 1;  // (a large one: its start in its page is not kept)
        if (all) g_check = mode;
    }
    __malloc_unlock(_REENT);
    OSReport("[heap check] %s, %u blocks before it\n", g_check != 0 ? "on" : "not on", g_old_n);
}

// (see the header)
void wiiu_heap_check(const char* where) {
    if (g_check == 0) return;
    static u32 looks = 0;
    // (RAC1_WIIU_HEAP_CHECK_EVERY=<n>: every n-th frame alone; the blocks freed are looked at all the same)
    static const u32 every = std::getenv("RAC1_WIIU_HEAP_CHECK_EVERY") != nullptr && std::atoi(std::getenv("RAC1_WIIU_HEAP_CHECK_EVERY")) > 1 ? static_cast<u32>(std::atoi(std::getenv("RAC1_WIIU_HEAP_CHECK_EVERY"))) : 1u;
    static u32 frame = 0;
    if (frame++ % every != 0) return;
    __malloc_lock(_REENT);
    const u32 top = reinterpret_cast<u32>(__malloc_av_[2]);
    u32 before = 0, blocks = 0, large = 0;
    for (u32 c = (reinterpret_cast<u32>(__malloc_sbrk_base) + 7) & ~7u; c != top;) {
        const u32 n = c >= g_heap && c < top ? reinterpret_cast<const u32*>(c)[1] & ~7u : 0;
        if (n < 16 || c + n > top) {
            if (g_told++ < 40) {
                tell("[heap check] %s: malloc's chunk %08x is broken (%u bytes; the last one %08x); the one before it %08x\n", where, c, n, top, before);
                if (before != 0) {
                    const u32 bn = reinterpret_cast<const u32*>(before)[1] & ~7u;
                    tell_callers("... asked for by", reinterpret_cast<const u32*>(before + 8 + bn - 4) - 8);
                    for (u32 a = c > 64 ? c - 64 : c; a < c + 32; a += 16) {
                        const auto* w = reinterpret_cast<const u32*>(a);
                        tell("[heap check]   %08x: %08x %08x %08x %08x\n", a, w[0], w[1], w[2], w[3]);
                    }
                }
            }
            break;
        }
        if ((reinterpret_cast<const u32*>(c + n)[1] & 1) != 0) {
            ++blocks;
            if (!old_block(c + 8, false)) tail_look(reinterpret_cast<const void*>(c + 8), n - 4, where);
        } else {
            const u32 fd = reinterpret_cast<const u32*>(c)[2], bk = reinterpret_cast<const u32*>(c)[3];
            const auto there = [&](u32 a) { return (a >= g_heap && a < g_heap_end) || (a >= reinterpret_cast<u32>(__malloc_av_) - 64 && a < reinterpret_cast<u32>(__malloc_av_) + 1100); };
            if ((!there(fd) || !there(bk) || reinterpret_cast<const u32*>(fd)[3] != c || reinterpret_cast<const u32*>(bk)[2] != c) && g_told++ < 40)
                tell("[heap check] %s: the free chunk %08x (%u bytes) has broken links: %08x %08x\n", where, c, n, fd, bk);
        }
        before = c;
        c += n;
    }
    for (u32 p = g_runs.lo; p < g_heap_end / kPage; ++p) {
        const u32 n = len_of(p);
        if (n == 0) continue;
        ++large;
        // (its start in its first page: the tail tells it)
        const u32 place = reinterpret_cast<const u32*>((p + n) * kPage)[-2] ^ kTailPlace;
        if (place / kPage == p) tail_look(reinterpret_cast<const void*>(place), n * kPage - (place & (kPage - 1)), where);
        else if (g_told++ < 40) {
            tell("[heap check] %s: the large block at %08x, %u pages: its tail is gone\n", where, p * kPage, n);
            tell_callers("asked for by", reinterpret_cast<const u32*>((p + n) * kPage) - 8);
        }
        p += n - 1;
    }
    __malloc_unlock(_REENT);
    tell_out(_REENT);
    if (looks++ % 600 == 0) std::printf("[heap check] look %u (%s): %u small blocks, %u large, %u faults told\n", looks - 1, where, blocks, large, g_told);
}
