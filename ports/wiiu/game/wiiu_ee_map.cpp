// The EE's memory at a fixed place of the console's address space (wiiu_ee_map.h): the PS2's address a is the console's a + 0x38000000
// (RAC_PS2_EE_DIRECT_BASE), so that an access of the game is one load or store, nothing tested before it.
//   the PS2's                       the console's
//   0x00000000..0x10000000  RAM     0x38000000..0x48000000  MEM2 the program's heap leaves out (wiiu_heap.cpp): 256 MB, of
//                                   which the game uses 64 - all of it while a custom level's session is on (ee_session_memory)
//   0x70000000..0x70004000  scratchpad  0xa8000000..0xa8020000  a page of the physical memory nobody has, mapped there (OSMapMemory)
//   0x20000000.., 0x30000000.., 0x80000000.., 0xa0000000..  the RAM's mirrors: no memory there, a page fault each
//   anything else (registers, a stray pointer)  a page fault, but for 0x10000000..0x11fa0000 (0x48000000.. here: the 64 KB past the RAM,
//                                   nobody's, then the heap's end) and 0xd8000000 and up (0x10000000.. here: the heap): those reach memory
//                                   that is not theirs. The game has no such address; before, each threw (ee_ram_ptr_slow).
// A page fault (a DSI exception) would stop the console: the handler does the instruction in the processor's place - a mirror's on the RAM
// it is the mirror of, any other reads 0 and writes nothing - keeps who made it, and the thread goes on after it. A misaligned float (an
// alignment exception: the FPU's loads and stores want words) is done the same way.
// Without the direct form (RAC_KNOB_EE_DIRECT_BASE 0: the accessors look each address up) no memory is laid out here and only the last
// part is left: a fault of the program's own - a null pointer, a jump to no code - is an exception thrown where it happened, so that the
// game ends in the Wii U Menu with the place on the log, not in a stopped console.
#include "wiiu_ee_map.h"
#include "wiiu_exit_guard.h"
#include "wiiu_heap.h"

#include <coreinit/context.h>
#include <coreinit/core.h>
#include <coreinit/debug.h>
#include <coreinit/exception.h>
#include <coreinit/memexpheap.h>
#include <coreinit/memory.h>
#include <coreinit/memorymap.h>
#include <coreinit/thread.h>

#include <cerrno>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <reent.h>
#include <unistd.h>

#include <rac/platform/platform.h>
#include <rac/ps2/ee_memory.h>

namespace {
#if defined(RAC_PS2_EE_DIRECT) && RAC_PS2_EE_DIRECT
constexpr bool kDirect = true;
constexpr std::uint32_t kBase = RAC_PS2_EE_DIRECT_BASE;
#else
constexpr bool kDirect = false;
constexpr std::uint32_t kBase = 0x38000000u;
#endif
constexpr std::uint32_t kRam = kBase, kRamEnd = kBase + 0x10010000u;  // (the RAM as large as a session may grow it, and 64 KB)
constexpr std::uint32_t kSpr = kBase + rac1::SPR_BASE;
static_assert(kBase == 0x38000000u && kSpr == 0xa8000000u, "the places this file is written for");

void (*g_say)(const char*) = nullptr;
template <typename... A>
void say(const char* format, A... a) {
    char line[400];
    std::snprintf(line, sizeof line, format, a...);
    if (g_say != nullptr) g_say(line);
    else std::fprintf(stderr, "%s\n", line);
}

}  // namespace

// The floats' instructions (below): the thread itself, sent here with a frame on its own stack
struct alignas(32) FloatFrame {
    std::uint32_t link, callee_lr;  // (the stack's chain, and the called function's place for the return address)
    std::uint32_t op, ea, there;    // the instruction, its address, 1 where there is memory (a misaligned one)
    std::uint32_t gpr[32], cr, lr, ctr, xer, pc;
    alignas(8) std::uint32_t fpr[32][2];  // the doubles
    std::uint32_t psf[32][2];             // the pairs' two singles
};
static_assert(offsetof(FloatFrame, fpr) == 0xa8 && offsetof(FloatFrame, psf) == 0x1a8, "wiiu_ee_float's offsets");
extern "C" void wiiu_ee_float();
extern "C" void wiiu_ee_float_back();
asm(R"(
    .section .text.wiiu_ee_float,"ax",@progbits
    .globl wiiu_ee_float
    .type wiiu_ee_float,@function
wiiu_ee_float:
    .set n,0
    .rept 32
    stfd n,0xa8+8*n(1)
    psq_st n,0x1a8+8*n(1),0,0
    .set n,n+1
    .endr
    mr 3,1
    bl wiiu_ee_float_do
    .set n,0
    .rept 32
    psq_l n,0x1a8+8*n(1),0,0
    lfd n,0xa8+8*n(1)
    .set n,n+1
    .endr
    .globl wiiu_ee_float_back
wiiu_ee_float_back:
    lwz 0,0(0)
    b wiiu_ee_float_back
    .size wiiu_ee_float,.-wiiu_ee_float
    .previous
)");

namespace {
// ---- The faults: called by the system on the thread that made one, stopped at the instruction, its registers in `c`; on a stack of the
// system's, so nothing of the system's is used: no lock, no print. Integer code alone: the thread's floats are not in `c` (the console,
// 2026-12-26: `c`'s are those of its last switch) but still in the processor. An instruction of the FPU is therefore done by the thread
// itself: its registers kept in a frame on its own stack, it goes on at wiiu_ee_float, which puts the FPU's there too, has
// wiiu_ee_float_do do the instruction on the frame, takes the FPU's back and returns by a fault of its own (the null page read at
// wiiu_ee_float_back): the frame's registers given back, the instruction after. ----
struct Site {  // (a place in the code, its first fault)
    std::uint32_t pc, lr, at, op, type, n;
};
struct alignas(32) CoreFaults {
    volatile std::uint32_t n;      // (the faults carried out)
    volatile std::uint32_t sites;  // (the places kept: the first 16)
    Site site[16];
    std::uint32_t lost_pc, lost_lr, lost_at, lost_op, lost_type;  // (the one not carried out)
};
CoreFaults g_faults[3];
std::uint32_t g_said_n[3], g_said_sites[3];
std::uint32_t g_mem2 = 0, g_mem2_size = 0;
void (*g_end)() = nullptr;
// (a loop over no memory that never ends: some seconds of faults)
constexpr std::uint32_t kTooMany = 4000000u;

// The host's place of one piece of an access at `ea`: `ea` itself where there is memory (`there`: a misaligned one), else the RAM a mirror
// folds to, nullptr for nothing there
inline std::uint8_t* place(std::uint32_t ea, bool there) {
    if (there) return reinterpret_cast<std::uint8_t*>(ea);
#if defined(RAC_PS2_EE_DIRECT) && RAC_PS2_EE_DIRECT
    return rac1::ee_direct_fold(ea - kBase);
#else
    return nullptr;
#endif
}
// (volatile: each its own load or store, never the FPU's)
inline std::uint32_t get(std::uint32_t ea, unsigned size, bool there) {
    const volatile std::uint8_t* p = place(ea, there);
    if (p == nullptr) return 0;
    std::uint32_t v = 0;
    for (unsigned i = 0; i < size; ++i) v = v << 8 | p[i];
    return v;
}
inline void put(std::uint32_t ea, unsigned size, std::uint32_t v, bool there) {
    volatile std::uint8_t* p = place(ea, there);
    if (p == nullptr) return;
    for (unsigned i = size; i-- != 0; v >>= 8) p[i] = static_cast<std::uint8_t>(v);
}
// lfs's and stfs's bits, single to double and back
inline void to_double(std::uint32_t w, std::uint32_t* d) {
    std::uint32_t e = w >> 23 & 0xffu, m = w & 0x7fffffu;
    if (e == 0xffu) e = 0x7ffu;
    else if (e != 0) e += 896u;
    else if (m != 0) {  // (a denormal: a normal double)
        const unsigned z = static_cast<unsigned>(__builtin_clz(m)) - 8u;
        m = m << z & 0x7fffffu;
        e = 897u - z;
    }
    d[0] = (w & 0x80000000u) | e << 20 | m >> 3;
    d[1] = m << 29;
}
inline std::uint32_t to_single(const std::uint32_t* d, bool paired) {  // (paired: psq_st's, a denormal single stored as 0)
    const std::uint32_t h = d[0], l = d[1], e = h >> 20 & 0x7ffu;
    if (paired && e <= 896u) return h & 0x80000000u;
    if (e >= 874u && e <= 896u) return (h & 0x80000000u) | (0x800000u | (h & 0xfffffu) << 3 | l >> 29) >> (897u - e);
    return (h & 0xc0000000u) | (h << 3 & 0x3ffffff8u) | l >> 29;  // (under the singles' range too: the bits the processor stores)
}

// The instructions: the D forms' opcodes from 32 (lwz, lwzu, lbz, lbzu, stw, .. stfd, stfdu: their places from there the `kind`, 1 its update
// bit, 16 and up the floats'), the indexed forms in the same order, the paired singles'
constexpr std::uint32_t kPaired = 24u;
struct Form {
    std::uint32_t kind, ea;
    bool update;
};
// false: none of them
inline bool form_of(const OSContext* c, std::uint32_t op, Form* f) {
    const std::uint32_t a = op >> 16 & 31u, major = op >> 26, x = op >> 1 & 63u;
    const std::uint32_t ra = a != 0 ? c->gpr[a] : 0u, rb = c->gpr[op >> 11 & 31u];
    if (major >= 32u && major <= 55u) {
        *f = {major - 32u, ra + static_cast<std::uint32_t>(static_cast<std::int32_t>(static_cast<std::int16_t>(op & 0xffffu))), (major & 1u) != 0};
        if (f->kind == 14u || f->kind == 15u) f->update = false;  // (lmw, stmw)
        return true;
    }
    if (major == 31u && (op >> 1 & 31u) == 23u && (op >> 6 & 31u) <= 23u && (op >> 6 & 30u) != 14u) {
        *f = {op >> 6 & 31u, ra + rb, (op >> 6 & 1u) != 0};
        return true;
    }
    const bool indexed = major == 4u && (x == 6u || x == 7u || x == 38u || x == 39u);
    if (!indexed && major != 56u && major != 57u && major != 60u && major != 61u) return false;
    // (as floats only: GQR0's, or a GQR set so)
    const std::uint32_t q = indexed ? op >> 7 & 7u : op >> 12 & 7u;
    const bool store = indexed ? (x & 1u) != 0 : major >= 60u;
    if (q != 0 && (store ? c->gqr[q] & 7u : c->gqr[q] >> 16 & 7u) != 0) return false;
    *f = {kPaired, ra + (indexed ? rb : static_cast<std::uint32_t>(static_cast<std::int32_t>(op << 20) >> 20)), indexed ? (x & 32u) != 0 : (major & 1u) != 0};
    return true;
}
// (a misaligned access of the integer unit's, lmw's or dcbz's, is done where the fault stopped: only where this is sure of the memory, as
// a fault in there has nobody to go to; a float's is done by the thread)
inline bool sure(std::uint32_t ea) { return ea - g_mem2 < g_mem2_size || (kDirect && ea - kSpr < OS_PAGE_SIZE); }
enum class Did { kNo, kYes, kFloat };  // (kFloat: one of the FPU's, all but the access itself done)
// The instruction done on `c`'s registers; kNo when it is no load or store this knows
Did carry_out(OSContext* c, std::uint32_t op, bool there, std::uint32_t* at) {
    const std::uint32_t d = op >> 21 & 31u, a = op >> 16 & 31u, b = op >> 11 & 31u, xo = op >> 1 & 1023u;
    std::uint32_t* const r = c->gpr;
    Form f;
    if (form_of(c, op, &f)) {
        std::uint32_t ea = *at = f.ea;
        if (there && f.kind < 16u && !sure(ea)) return Did::kNo;
        switch (f.kind & ~1u) {
            case 0u: r[d] = get(ea, 4, there); break;                                                                                 // lwz
            case 2u: r[d] = get(ea, 1, there); break;                                                                                 // lbz
            case 4u: put(ea, 4, r[d], there); break;                                                                                  // stw
            case 6u: put(ea, 1, r[d] & 0xffu, there); break;                                                                          // stb
            case 8u: r[d] = get(ea, 2, there); break;                                                                                 // lhz
            case 10u: r[d] = static_cast<std::uint32_t>(static_cast<std::int32_t>(static_cast<std::int16_t>(get(ea, 2, there)))); break;  // lha
            case 12u: put(ea, 2, r[d] & 0xffffu, there); break;                                                                       // sth
            case 14u:                                                                                                                 // lmw, stmw
                for (std::uint32_t n = d; n < 32u; ++n, ea += 4u) {
                    if (f.kind == 15u) put(ea, 4, r[n], there);
                    else r[n] = get(ea, 4, there);
                }
                break;
            default: break;
        }
        if (f.update) r[a] = f.ea;
        return f.kind < 16u ? Did::kYes : Did::kFloat;
    }
    if (op >> 26 != 31u && !(op >> 26 == 4u && xo == 1014u)) return Did::kNo;
    const std::uint32_t ea = *at = (a != 0 ? r[a] : 0u) + (xo == 597u || xo == 725u ? 0u : r[b]);
    if (there && xo != 983u && !sure(ea)) return Did::kNo;
    if (xo == 534u) r[d] = __builtin_bswap32(get(ea, 4, there));                      // lwbrx
    else if (xo == 662u) put(ea, 4, __builtin_bswap32(r[d]), there);                  // stwbrx
    else if (xo == 790u) r[d] = __builtin_bswap32(get(ea, 2, there)) >> 16;           // lhbrx
    else if (xo == 918u) put(ea, 2, __builtin_bswap32(r[d]) >> 16, there);            // sthbrx
    else if (xo == 983u) return Did::kFloat;                                          // stfiwx
    else if (xo == 20u) r[d] = get(ea, 4, there);                                     // lwarx (no reservation: its stwcx. fails)
    else if (xo == 150u) c->cr = (c->cr & 0x0fffffffu) | (c->xer >> 31) << 28;        // stwcx.
    else if (xo == 1014u) {                                                           // dcbz, dcbz_l
        for (unsigned i = 0; i < 32; i += 4) put((ea & ~31u) + i, 4, 0, there);
    } else if (xo == 597u || xo == 725u || xo == 533u || xo == 661u) {                // lswi, stswi, lswx, stswx
        const std::uint32_t n = xo == 533u || xo == 661u ? c->xer & 127u : b != 0 ? b : 32u;
        for (std::uint32_t i = 0; i < n; ++i) {
            std::uint32_t& w = r[(d + i / 4u) & 31u];
            const unsigned s = 24u - 8u * (i & 3u);
            if (xo == 725u || xo == 661u) put(ea + i, 1, w >> s & 0xffu, there);
            else w = ((i & 3u) == 0 ? 0u : w) | get(ea + i, 1, there) << s;
        }
    } else if (xo != 54u && xo != 86u && xo != 982u && xo != 470u) return Did::kNo;   // (dcbst, dcbf, icbi, dcbi: nothing to do)
    return Did::kYes;
}
}  // namespace

// The thread, from wiiu_ee_float: its float's instruction done on the frame's registers
extern "C" [[gnu::used]] void wiiu_ee_float_do(FloatFrame* f) {
    const std::uint32_t op = f->op, ea = f->ea, major = op >> 26;
    const bool there = f->there != 0;
    std::uint32_t* const fpr = f->fpr[op >> 21 & 31u];
    std::uint32_t* const psf = f->psf[op >> 21 & 31u];
    if (major == 31u && (op >> 1 & 1023u) == 983u) {  // stfiwx
        put(ea, 4, fpr[1], there);
    } else if (major == 4u || major >= 56u) {  // the paired singles'
        const bool store = major == 4u ? (op >> 1 & 1u) != 0 : major >= 60u, one = (major == 4u ? op >> 10 & 1u : op >> 15 & 1u) != 0;
        if (store) {
            put(ea, 4, to_single(fpr, true), there);
            if (!one) put(ea + 4u, 4, psf[1], there);
        } else {
            const std::uint32_t w0 = get(ea, 4, there), w1 = one ? 0x3f800000u : get(ea + 4u, 4, there);
            to_double(w0, fpr);
            psf[0] = w0;
            psf[1] = w1;
        }
    } else {
        switch ((major == 31u ? op >> 6 & 31u : major - 32u) & ~1u) {
            case 16u: {  // lfs (both singles of the pair)
                const std::uint32_t w = get(ea, 4, there);
                to_double(w, fpr);
                psf[0] = psf[1] = w;
                break;
            }
            case 18u: {  // lfd
                const std::uint32_t h = get(ea, 4, there), l = get(ea + 4u, 4, there);
                fpr[0] = h;
                fpr[1] = l;
                break;
            }
            case 20u: put(ea, 4, to_single(fpr, false), there); break;  // stfs
            case 22u:                                                   // stfd
                put(ea, 4, fpr[0], there);
                put(ea + 4u, 4, fpr[1], there);
                break;
            default: break;
        }
    }
}

namespace {
// (the 32 registers one by one: never a call of memcpy, the port's is the FPU's)
inline void copy_gprs(volatile std::uint32_t* to, const volatile std::uint32_t* from) {
    for (unsigned i = 0; i < 32; ++i) to[i] = from[i];
}
// `c`'s thread sent to wiiu_ee_float for `op` at `ea`; false: no room on its stack
bool send_float(OSContext* c, std::uint32_t op, std::uint32_t ea, bool there) {
    const OSThread* const t = OSGetCurrentThread();
    const std::uint32_t sp = c->gpr[1], at = (sp - sizeof(FloatFrame)) & ~31u;
    if (t == nullptr) return false;
    std::uintptr_t low = reinterpret_cast<std::uintptr_t>(t->stackEnd), high = reinterpret_cast<std::uintptr_t>(t->stackStart);
    // (the game's frames run on the EE thread's coroutine, ADR 0012: a stack of its own, not the thread's)
#if defined(RAC_PS2_EE_DIRECT) && RAC_PS2_EE_DIRECT
    std::uintptr_t co_low = 0, co_high = 0;
    if (rac::platform::coroutine_stack(co_low, co_high) && sp > co_low && sp <= co_high) low = co_low, high = co_high;
#endif
    if (sp > high || at < low + 512u) return false;
    FloatFrame& f = *reinterpret_cast<FloatFrame*>(at);
    f.link = sp;
    f.op = op;
    f.ea = ea;
    f.there = there ? 1u : 0u;
    copy_gprs(f.gpr, c->gpr);
    f.cr = c->cr;
    f.lr = c->lr;
    f.ctr = c->ctr;
    f.xer = c->xer;
    f.pc = c->srr0;
    c->gpr[1] = at;
    c->srr0 = reinterpret_cast<std::uint32_t>(&wiiu_ee_float);
    return true;
}
BOOL float_done(OSContext* c) {
    const FloatFrame& f = *reinterpret_cast<const FloatFrame*>(c->gpr[1]);
    c->cr = f.cr;
    c->lr = f.lr;
    c->ctr = f.ctr;
    c->xer = f.xer;
    c->srr0 = f.pc;
    copy_gprs(c->gpr, f.gpr);  // (`f` is found by the first of them: r1 is not read again)
    return TRUE;
}

// The thread a fault ended, from here on in its place, as if the instruction had called it: said, then g_end, or an exception - the game's
// thread and the main one have who catches it: the menu -, or abort() (wiiu_main.cpp's) for a fault met on the way up from another
BOOL on_dsi(OSContext* c);
[[noreturn]] void ended() {
    static volatile std::uint32_t before[3] = {0u, 0u, 0u};  // (per core: the thread of its last)
    const std::uint32_t core = OSGetCoreId();
    const CoreFaults& f = g_faults[core];
    static const char* const kinds[] = {"", "", "no memory", "no code", "", "misaligned", "a bad instruction"};
    if (kDirect)
        say("[ee map] %s: pc %08x lr %08x address %08x (the PS2's %08x) instruction %08x: the thread cannot go on", f.lost_type < 7u ? kinds[f.lost_type] : "", f.lost_pc,
            f.lost_lr, f.lost_at, f.lost_at - kBase, f.lost_op);
    else
        say("[fault] %s: pc %08x lr %08x address %08x instruction %08x (on_dsi is at %p): the thread cannot go on", f.lost_type < 7u ? kinds[f.lost_type] : "", f.lost_pc,
            f.lost_lr, f.lost_at, f.lost_op, reinterpret_cast<const void*>(&on_dsi));
    wiiu_exit_note("a fault (%s): pc %08x lr %08x address %08x instruction %08x (on_dsi is at %p)", f.lost_type < 7u ? kinds[f.lost_type] : "", static_cast<unsigned>(f.lost_pc),
                   static_cast<unsigned>(f.lost_lr), static_cast<unsigned>(f.lost_at), static_cast<unsigned>(f.lost_op), reinterpret_cast<const void*>(&on_dsi));
    wiiu_ee_faults_log();
    if (g_end != nullptr) g_end();
    const std::uint32_t self = reinterpret_cast<std::uint32_t>(OSGetCurrentThread());
    if (before[core] != self) {
        before[core] = self;
        char what[96];
        std::snprintf(what, sizeof what, "a fault at pc %08x (lr %08x, address %08x)", static_cast<unsigned>(f.lost_pc), static_cast<unsigned>(f.lost_lr),
                      static_cast<unsigned>(f.lost_at));
        throw std::runtime_error(what);
    }
    std::abort();
}
BOOL lose(OSContext* c, OSExceptionType type, std::uint32_t at, std::uint32_t op) {
    CoreFaults& f = g_faults[OSGetCoreId()];
    f.lost_pc = c->srr0;
    f.lost_lr = c->lr;
    f.lost_at = at;
    f.lost_op = op;
    f.lost_type = type;
    // (the way up from here is read from the stack: a function that has its frame but has called nothing yet still has its own return
    // address in LR, and it is the caller that goes on from there - its frame then, the one before)
    const std::uint32_t sp = c->gpr[1];
    if (type != OS_EXCEPTION_TYPE_ISI && (sp & 7u) == 0 && sure(sp)) {
        const std::uint32_t before = *reinterpret_cast<const std::uint32_t*>(sp);
        if (before > sp && before - sp < 0x10000u && (before & 7u) == 0 && sure(before) && reinterpret_cast<const std::uint32_t*>(before)[1] == c->lr) c->gpr[1] = before;
    }
    c->srr0 = reinterpret_cast<std::uint32_t>(&ended);
    return TRUE;
}
BOOL fault(OSContext* c, OSExceptionType type) {
    const std::uint32_t pc = c->srr0;
    if (pc == reinterpret_cast<std::uint32_t>(&wiiu_ee_float_back)) return float_done(c);
    const std::uint32_t op = *reinterpret_cast<const std::uint32_t*>(pc);
    std::uint32_t at = c->dar;
    // (the host's own null or a write into its code: below 0x10000000 nothing is the EE's)
    const bool there = type == OS_EXCEPTION_TYPE_ALIGNMENT;
    if (!there && (!kDirect || at < 0x10000000u || at - g_mem2 < g_mem2_size)) return lose(c, type, at, op);
    CoreFaults& f = g_faults[OSGetCoreId()];
    if (f.n >= kTooMany) return lose(c, type, at, op);
    const Did did = carry_out(c, op, there, &at);
    c->srr0 = pc + 4u;
    if (did == Did::kNo || (did == Did::kFloat && !send_float(c, op, at, there))) {
        c->srr0 = pc;
        return lose(c, type, at, op);
    }
    f.n = f.n + 1u;
    std::uint32_t i = 0;
    while (i < f.sites && f.site[i].pc != pc) ++i;
    if (i < f.sites) {
        ++f.site[i].n;
    } else if (i < 16u) {
        f.site[i] = {pc, c->lr, at, op, static_cast<std::uint32_t>(type), 1u};
        f.sites = i + 1u;
    }
    return TRUE;
}
BOOL on_dsi(OSContext* c) { return fault(c, OS_EXCEPTION_TYPE_DSI); }
BOOL on_alignment(OSContext* c) { return fault(c, OS_EXCEPTION_TYPE_ALIGNMENT); }
BOOL on_isi(OSContext* c) { return lose(c, OS_EXCEPTION_TYPE_ISI, c->srr0, 0u); }
BOOL on_program(OSContext* c) { return lose(c, OS_EXCEPTION_TYPE_PROGRAM, c->srr0, *reinterpret_cast<const std::uint32_t*>(c->srr0)); }

bool g_up = false;
}  // namespace

bool wiiu_ee_map_start(void (*to)(const char*)) {
    if (g_up) return true;
    g_say = to;
#if defined(RAC_PS2_EE_DIRECT) && RAC_PS2_EE_DIRECT
    if (!wiiu_heap_leaves(kRam, kRamEnd)) {
        say("[ee map] the RAM's place %08x..%08x is not free: the small blocks' end %08x", kRam, kRamEnd, wiiu_heap().small_end);
        return false;
    }
    OSGetMemBound(OS_MEM2, &g_mem2, &g_mem2_size);
    std::uint32_t phys = 0, phys_size = 0;
    OSGetAvailPhysAddrRange(&phys, &phys_size);
    const std::uint32_t page = (phys + OS_PAGE_SIZE - 1u) & ~(OS_PAGE_SIZE - 1u);
    if (page + OS_PAGE_SIZE > phys + phys_size) {
        say("[ee map] no page of physical memory for the scratchpad (%08x, %x bytes)", phys, phys_size);
        return false;
    }
    // (RAC1_WIIU_CEMU, any value: Cemu 2.6 takes no wish for a place nor an alignment there - it stops -, and gives from 0xa0000000 up: the
    // range up to the scratchpad's place and that place)
    const bool cemu = std::getenv("RAC1_WIIU_CEMU") != nullptr;
    std::uint32_t at = cemu ? OSAllocVirtAddr(0, kSpr - 0xa0000000u + OS_PAGE_SIZE, 0) : OSAllocVirtAddr(kSpr, OS_PAGE_SIZE, OS_PAGE_SIZE);
    if (cemu && at == 0xa0000000u) at = kSpr;
    if (at != kSpr || !OSMapMemory(kSpr, page, OS_PAGE_SIZE, OS_MAP_MEMORY_READ_WRITE)) {
        if (at != 0) OSFreeVirtAddr(at, OS_PAGE_SIZE);
        say("[ee map] the scratchpad's place %08x could not be had (%08x given, the page %08x)", kSpr, at, page);
        return false;
    }
#else
    OSGetMemBound(OS_MEM2, &g_mem2, &g_mem2_size);
#endif
    OSSetExceptionCallbackEx(OS_EXCEPTION_MODE_GLOBAL_ALL_CORES, OS_EXCEPTION_TYPE_DSI, &on_dsi);
    OSSetExceptionCallbackEx(OS_EXCEPTION_MODE_GLOBAL_ALL_CORES, OS_EXCEPTION_TYPE_ALIGNMENT, &on_alignment);
    OSSetExceptionCallbackEx(OS_EXCEPTION_MODE_GLOBAL_ALL_CORES, OS_EXCEPTION_TYPE_ISI, &on_isi);
    OSSetExceptionCallbackEx(OS_EXCEPTION_MODE_GLOBAL_ALL_CORES, OS_EXCEPTION_TYPE_PROGRAM, &on_program);
#if defined(RAC_PS2_EE_DIRECT) && RAC_PS2_EE_DIRECT
    // (the page's first use after them: one that is no memory after all reads 0 here instead of stopping the console)
    std::memset(reinterpret_cast<void*>(kSpr), 0, OS_PAGE_SIZE);
    volatile std::uint32_t* const word = reinterpret_cast<volatile std::uint32_t*>(kSpr);
    *word = kSpr;
    const bool memory = *word == kSpr;
    *word = 0;
    if (!memory) {
        OSUnmapMemory(kSpr, OS_PAGE_SIZE);
        OSFreeVirtAddr(kSpr, OS_PAGE_SIZE);
        say("[ee map] the scratchpad's place %08x is mapped (the page %08x) and is no memory", kSpr, page);
        return false;
    }
    char heap[200];
    wiiu_heap_line(heap, sizeof heap);
    say("[ee map] the RAM at %08x, the scratchpad at %08x (the page %08x); malloc's memory around it: %s", kRam, kSpr, page, heap);
#endif
    g_up = true;
    return true;
}

void wiiu_ee_map_stop() {  // (the faults' handler left on, for what still runs on the way out: a scratchpad read gives 0 from here on)
    if (!g_up) return;
    wiiu_ee_faults_log();
    g_up = false;
#if defined(RAC_PS2_EE_DIRECT) && RAC_PS2_EE_DIRECT
    OSUnmapMemory(kSpr, OS_PAGE_SIZE);
    OSFreeVirtAddr(kSpr, OS_PAGE_SIZE);
#endif
}

void wiiu_ee_faults_log() {
    for (unsigned k = 0; k < 3; ++k) {
        const CoreFaults& f = g_faults[k];
        const std::uint32_t n = f.n, sites = f.sites;
        if (n == g_said_n[k]) continue;
        for (std::uint32_t i = g_said_sites[k]; i < sites; ++i) {
            const Site& s = f.site[i];
            const bool there = s.type == OS_EXCEPTION_TYPE_ALIGNMENT;
            say("[ee map] core %u: %s, the PS2's %08x (instruction %08x at pc %08x, lr %08x; on_dsi is at %p): %s", k,
                there ? "a misaligned access" : "an access outside the EE's memory", s.at - kBase, s.op, s.pc, s.lr, reinterpret_cast<const void*>(&on_dsi),
                place(s.at, there) != nullptr ? there ? "done" : "done on the RAM it mirrors" : "0 read, or the write lost");
        }
        // (the count once more each time it has doubled)
        if (sites != g_said_sites[k] || n >= 2u * g_said_n[k]) {
            say("[ee map] core %u: %u such accesses so far, from %u places%s", k, n, sites, sites == 16u ? " or more" : "");
            g_said_n[k] = n;
        }
        g_said_sites[k] = sites;
    }
}

void wiiu_ee_fault_end(void (*fn)()) { g_end = fn; }

#if defined(RAC_PS2_EE_DIRECT) && RAC_PS2_EE_DIRECT
namespace rac1 {
// orig: (host) see rac/ps2/ee_memory.h
u8* ee_direct_ram(size_t bytes) { return g_up && bytes <= kRamEnd - kRam ? reinterpret_cast<u8*>(kRam) : nullptr; }
u8* ee_direct_spr(size_t bytes) { return g_up && bytes <= OS_PAGE_SIZE ? reinterpret_cast<u8*>(kSpr) : nullptr; }
}  // namespace rac1
#endif
