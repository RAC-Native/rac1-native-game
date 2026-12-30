// The game's sound on the Wii U (src/host/orig_main.cpp's audio_out_*, as audio_out.cpp's on the PC): two AX voices,
// the left and the right channel on the TV and the GamePad, play two looping LPCM16 buffers. What fills them, as on the
// PC (ADR 0013): the IOP's mirror on a thread of its own, which replays the game's recorded IOP vsync by vsync and, while
// the game's thread is late (a load, a long frame), plays on alone a game frame at a time (those frames are then not owed
// by the game: audio_out_alone_total). With RAC1_IOP_MIRROR=0 the game's thread pushes its IOP's output. The writer stays
// ~3 game frames (50 ms) ahead of the voices, by playing a little faster or slower what is made (wiiu_audio_writer.h).
// What could not be played as made - a gap, frames filled in or left out - is counted, and said once a minute. Host code.
#include "wiiu_audio_writer.h"
#include "wiiu_stacks.h"
#include <game/net/mp_page.h>
#include <runtime/iop/snd989_iop.h>
#include <runtime/ipu/movie_hw.h>

#include <coreinit/cache.h>
#include <coreinit/core.h>
#include <coreinit/debug.h>
#include <coreinit/thread.h>
#include <coreinit/time.h>
#include <sndcore2/core.h>
#include <sndcore2/device.h>
#include <sndcore2/voice.h>

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {
using wiiu_audio::kFrame;
using wiiu_audio::kRing;
constexpr int kAhead = 2400;         // the writer's lead before a game frame is written: 3 of them (50 ms)
constexpr int kMost = kAhead + 5 * kFrame;  // past it the vsyncs queued wait (a burst: several game frames run in one of the host's)
constexpr int kLow = 900;            // nothing queued and no more than this left to play: a game frame filled in by the mirror alone
int16_t* g_buf[2] = {};              // the left and right channels' buffers (the DSP reads them: flushed after each write)
AXVoice* g_voice[2] = {};
wiiu_audio::Writer g_writer;         // (the mirror's thread's, or the game's)
bool g_on = false;

// what was not played as made, since the start: said at the end, and each minute that had some (a line each for the first ones of it)
struct Counts {
    uint64_t gaps = 0, filled = 0, runs = 0, left_out = 0;  // (the voices ran dry; the mirror's frames alone and their runs; vsyncs run and not played)
    double gap_ms = 0.0;
    int least = 1 << 30;  // (the fewest samples left to play before a write)
};
Counts g_n, g_said;
double g_said_ms = 0.0;
int g_lines = 0, g_least = 1 << 30;  // (the minutes' before this one)

// AX's own frames, 3 ms each: how many there were and the ones that came late (its interrupt held off: the console repeats what it last played)
std::atomic<uint32_t> g_ax_frames{0}, g_ax_late{0}, g_ax_longest{0};
OSTime g_ax_first = 0, g_ax_last = 0;
int g_ax_core = -1;                        // where they are made: the core AX was started on
std::atomic<uint32_t> g_picture_tick{0};   // (the host's last picture's start)
struct Late {
    uint32_t at, len, picture;  // (ticks: when, how long since the one before, since the picture's start)
    uint32_t pc, lr[12];        // (where the core's main thread was stopped by it: what had held it off)
};
Late g_late[400];
void ax_frame() {
    const OSTime t = OSGetSystemTime();
    if (g_ax_last != 0) {
        const uint32_t d = static_cast<uint32_t>(t - g_ax_last);
        if (d > static_cast<uint32_t>(OSMicrosecondsToTicks(4500))) {
            const uint32_t k = g_ax_late.load(std::memory_order_relaxed);
            if (k < sizeof g_late / sizeof g_late[0]) {
                Late& l = g_late[k];
                l = {static_cast<uint32_t>(t - g_ax_first), d, static_cast<uint32_t>(t) - g_picture_tick.load(std::memory_order_relaxed), 0, {}};
                if (const OSThread* const th = OSGetDefaultThread(OSGetCoreId()); th != nullptr) {
                    l.pc = th->context.srr0;
                    l.lr[0] = th->context.lr;
                    uint32_t sp = th->context.gpr[1];
                    const uint32_t top = reinterpret_cast<uint32_t>(th->stackStart), end = reinterpret_cast<uint32_t>(th->stackEnd);
                    for (int n = 1; n < 12 && sp >= end && sp + 8 <= top && (sp & 3) == 0; ++n) {
                        const uint32_t up = *reinterpret_cast<const uint32_t*>(sp);
                        if (up <= sp || up + 8 > top) break;
                        l.lr[n] = *reinterpret_cast<const uint32_t*>(up + 4);
                        sp = up;
                    }
                }
            }
            g_ax_late.store(k + 1, std::memory_order_relaxed);
        }
        if (d > g_ax_longest.load(std::memory_order_relaxed)) g_ax_longest.store(d, std::memory_order_relaxed);
    } else {
        g_ax_first = t;
        g_ax_core = static_cast<int>(OSGetCoreId());
    }
    g_ax_last = t;
    g_ax_frames.store(g_ax_frames.load(std::memory_order_relaxed) + 1, std::memory_order_relaxed);
}

// the mirror's thread
OSThread g_iop;
int g_iop_core = 0;
alignas(16) unsigned char g_iop_stack[256 * 1024];
std::atomic<bool> g_iop_run{false};
std::atomic<bool> g_alone_ok{true};
std::atomic<bool> g_slowed{false};  // (the game runs fewer vsyncs a second than the voices play: audio_out_set_slowed)
std::atomic<uint64_t> g_alone_total{0};
std::atomic<double> g_step_t0_ms{0.0};  // (the game step the game's thread is in: its start, 0 between steps)
std::atomic<double> g_unheard_ms{0.0};  // (the game's last vsync without sound of its own: audio_out_vsync_unheard)

double now_ms() { return static_cast<double>(OSTicksToMicroseconds(OSGetSystemTime())) / 1000.0; }

uint32_t play_pos() {
    AXVoiceOffsets o{};
    AXGetVoiceOffsets(g_voice[0], &o);
    return o.currentOffset % static_cast<uint32_t>(kRing);
}
void written(int ch, uint32_t from, uint32_t n) { DCFlushRange(g_buf[ch] + from, n * 2); }

void say_counts(const char* what, const Counts& n, const Counts& before) {
    std::printf("[audio] %s: %llu gaps (%.0f ms), %llu game frames filled in in %llu runs, %llu left out; the least left to play %.1f ms; %.5f made for one played\n", what,
                static_cast<unsigned long long>(n.gaps - before.gaps), n.gap_ms - before.gap_ms, static_cast<unsigned long long>(n.filled - before.filled),
                static_cast<unsigned long long>(n.runs - before.runs), static_cast<unsigned long long>(n.left_out - before.left_out), n.least / 48.0, g_writer.step());
}
// once a minute, when there is something to say
void say_minute(double t) {
    if (t - g_said_ms < 60000.0) return;
    if (g_n.gaps != g_said.gaps || g_n.filled != g_said.filled || g_n.left_out != g_said.left_out) say_counts("the last minute", g_n, g_said);
    g_said = g_n;
    g_least = std::min(g_least, g_n.least);
    g_n.least = 1 << 30;
    g_said_ms = t;
    g_lines = 0;
}

// a game frame's stereo samples (interleaved) after the ones written last, or, behind the voices, kAhead past where they play: `why` it was late
void write_frame(const int16_t* pcm, const char* why) {
    const uint32_t pos = play_pos();
    const int left = g_writer.ahead(pos);
    static bool first = true;
    if (!first && left < g_n.least) g_n.least = left;
    if (g_writer.put(pcm, pos, kAhead, written) && !first) {
        ++g_n.gaps;
        g_n.gap_ms += (kAhead - left) / 48.0;
        if (++g_lines <= 5) std::printf("[audio] a gap of %.0f ms at %.1f s: %s\n", (kAhead - left) / 48.0, now_ms() / 1000.0, why);
    }
    first = false;
}

// orig: (host) the IOP's own processor (audio_out.cpp's iop_loop): the mirror's frames written as the game's vsyncs come;
// alone while the game's thread is late (inside a step for over 20 ms since its last vsync, or no vsync for 34 ms) or has
// lost steps, and the voices are about to run dry
int iop_main(int, const char**) {
    static int16_t buf[kFrame * 2];
    double last = 0.0;
    int run = 0;
    // a backlog of the game's vsyncs that stays (built up once, after a stall whose frames the mirror had played and the game ran as well) is
    // sound played late, 16.7 ms each. Past this many game frames more than kAhead, the oldest are run (the IOP's state goes on) and left out,
    // the next one joined to what was played (Veldin: 15 queued, ~250 ms behind the picture). RAC1_WIIU_AUDIO_QUEUE_MAX=<n> (0: off, the
    // backlog played)
    const char* const qe = std::getenv("RAC1_WIIU_AUDIO_QUEUE_MAX");
    const int queue_max = qe != nullptr ? std::atoi(qe) : 4;
    // (testing, RAC1_WIIU_AUDIO_STATS=1: every 60 game frames written, what was left to play before each - the sound's delay behind the game -
    // and the vsyncs still queued)
    const bool stats = std::getenv("RAC1_WIIU_AUDIO_STATS") != nullptr;
    // (testing) RAC1_IOP_VERIFY: the mirror never alone, so that each of its vsyncs can be compared with the game's IOP's mix
    const bool verify = std::getenv("RAC1_IOP_VERIFY") != nullptr;
    int written_n = 0, most_queued = 0, least = 1 << 30, most = 0;
    g_said_ms = now_ms();
    while (g_iop_run.load(std::memory_order_relaxed)) {
        const int left = g_writer.ahead(play_pos());
        if (left < 0) g_writer.quiet(written);
        const int queued = rac1::snd989_mirror_queued();
        if (left > kMost && queued < 16) {
            OSSleepTicks(OSMillisecondsToTicks(2));
            continue;
        }
        const bool alone_ok = g_alone_ok.load(std::memory_order_relaxed), movie_open = rac1::movie_hw_is_open();
        if (queued > 0) {
            if (queue_max > 0) {
                int over = (std::max(left, 0) + (queued - 1) * kFrame - kAhead) / kFrame;
                if (over > queue_max)
                    for (int k = queued - 1; over > 0 && k > 0 && rac1::snd989_mirror_next(buf, nullptr, 2); --over, --k) {
                        g_writer.skip(buf);
                        ++g_n.left_out;
                    }
            }
            if (rac1::snd989_mirror_next(buf, nullptr, 2)) {
                rac1::mp::mix_menu_audio(buf, nullptr, 2, kFrame);  // (the multiplayer's pages': as audio_out.cpp's)
                write_frame(buf, movie_open ? "a movie's picture came late" : alone_ok ? "the game was late" : "the game was held (a scene, a level's start, a pause)");
                last = now_ms();
                if (run != 0) {
                    ++g_n.runs;
                    run = 0;
                }
                say_minute(last);
                if (stats) {
                    least = std::min(least, left);
                    most = std::max(most, left);
                    most_queued = std::max(most_queued, queued);
                    if (++written_n % 60 == 0) {
                        std::printf("[audio] left to play %.1f ms (%.1f .. %.1f), queued %d at most, %.5f made for one played; gaps %llu, filled in %llu, left out %llu; AX: %u frames, %u late\n",
                                    g_writer.average() / 48.0, least / 48.0, most / 48.0, most_queued, g_writer.step(), static_cast<unsigned long long>(g_n.gaps),
                                    static_cast<unsigned long long>(g_n.filled), static_cast<unsigned long long>(g_n.left_out), g_ax_frames.load(std::memory_order_relaxed),
                                    g_ax_late.load(std::memory_order_relaxed));
                        least = 1 << 30;
                        most = most_queued = 0;
                    }
                }
                continue;
            }
        }
        const double t = now_ms(), step_t0 = g_step_t0_ms.load(std::memory_order_relaxed);
        // While a .pss movie is open (30 fps: 2 vsyncs every 33.3 ms, with movie_hw_audio_take samples recorded per vsync for
        // snd989_mirror_next), do not trigger the 20 ms stall heuristic in the middle of a movie frame decode.
        // Between steps (a load's host work: step_t0 0) after 34 ms without a vsync - two frames; the voices hold kAhead, 50 ms: at
        // 100 ms they ran dry (the sound stalled right before a load, a landing's); with a movie open still 100 ms
        const double seen = std::max(last, g_unheard_ms.load(std::memory_order_relaxed));  // (a vsync without sound: the game is not late)
        const bool stalled = (!movie_open && step_t0 != 0.0 && t - step_t0 > 20.0 && t - seen > 20.0) || t - seen > (movie_open ? 100.0 : 34.0);
        // slowed (Options > Display > Game Speed): not a stall, but every gap filled up to the voices' target: the music and the voices at
        // their own speed. Neither, and little left to play: steps the game has lost (more owed than it runs in a picture) - their sound
        // will not come, and one at a time they used the lead up, down to a gap
        const bool slowed = g_slowed.load(std::memory_order_relaxed);
        const int fill_at = slowed ? kAhead : stalled ? kFrame + kFrame / 2 : movie_open ? 0 : kLow;
        if (alone_ok && !verify && last != 0.0 && left < fill_at) {
            ++run;
            rac1::snd989_mirror_alone(buf, nullptr, 2);
            rac1::mp::mix_menu_audio(buf, nullptr, 2, kFrame);
            write_frame(buf, "the mirror came late");
            ++g_n.filled;
            g_alone_total.fetch_add(1, std::memory_order_relaxed);
            continue;
        }
        rac1::snd989_mirror_wait(2.0);
    }
    return 0;
}
}  // namespace

static bool start_here();
static void stop_here();
// AX's interrupts and its own thread belong to the core that starts it, and it is to be ended there: `fn` on core `core`, waited for
static int on_core_main(int argc, const char** argv) {
    reinterpret_cast<void (*)(void*)>(argc)(argv);
    return 0;
}
static void on_core(int core, void (*fn)(void*), void* arg) {
    static OSThread th;
    alignas(16) static unsigned char stack[32 * 1024];
    if (OSCreateThread(&th, on_core_main, static_cast<int>(reinterpret_cast<uintptr_t>(fn)), static_cast<char*>(arg), stack + sizeof stack, sizeof stack, 10,
                       static_cast<OSThreadAttributes>(OS_THREAD_ATTRIB_AFFINITY_CPU0 << core))) {
        OSSetThreadName(&th, "rac1 AX start");
        OSResumeThread(&th);
        OSJoinThread(&th, nullptr);
    }
}
// RAC1_WIIU_AX_CORE=<0..2>: the core of AX
static int ax_core() {
    const char* const e = std::getenv("RAC1_WIIU_AX_CORE");
    const int c = e != nullptr ? std::atoi(e) : 1;
    return c >= 0 && c <= 2 ? c : 1;
}
bool audio_out_start(int, bool) {  // (stereo s16 alone: the high-precision mix not offered here)
    if (g_on) return true;
    bool ok = false;
    on_core(ax_core(), [](void* p) { *static_cast<bool*>(p) = start_here(); }, &ok);
    return ok;
}
static bool start_here() {
    AXInitParams p{};
    p.renderer = AX_INIT_RENDERER_48KHZ;
    const char* const se = std::getenv("RAC1_WIIU_AX_STAGES");
    p.pipeline = se != nullptr && std::atoi(se) == 4 ? AX_INIT_PIPELINE_FOUR_STAGE : AX_INIT_PIPELINE_SINGLE;
    AXInitWithParams(&p);
    for (int c = 0; c < 2; ++c) {
        g_buf[c] = static_cast<int16_t*>(std::aligned_alloc(0x40, kRing * 2));
        if (g_buf[c] == nullptr) return false;
        std::memset(g_buf[c], 0, kRing * 2);
        DCFlushRange(g_buf[c], kRing * 2);
        g_voice[c] = AXAcquireVoice(31, nullptr, nullptr);
        if (g_voice[c] == nullptr) return false;
    }
    for (int c = 0; c < 2; ++c) {
        AXVoice* v = g_voice[c];
        AXVoiceBegin(v);
        AXSetVoiceType(v, 0);
        AXVoiceVeData ve{0x8000, 0};
        AXSetVoiceVe(v, &ve);
        AXVoiceDeviceMixData mix[6] = {};
        mix[c].bus[0].volume = 0x8000;  // (channel c of the device: left 0, right 1)
        AXSetVoiceDeviceMix(v, AX_DEVICE_TYPE_TV, 0, mix);
        AXSetVoiceDeviceMix(v, AX_DEVICE_TYPE_DRC, 0, mix);
        AXSetVoiceSrcType(v, AX_VOICE_SRC_TYPE_NONE);
        AXSetVoiceSrcRatio(v, 1.0f);
        AXVoiceOffsets o{};
        o.dataType = AX_VOICE_FORMAT_LPCM16;
        o.loopingEnabled = AX_VOICE_LOOP_ENABLED;
        o.loopOffset = 0;
        o.endOffset = kRing - 1;
        o.currentOffset = 0;
        o.data = g_buf[c];
        AXSetVoiceOffsets(v, &o);
        AXVoiceEnd(v);
    }
    g_writer.begin(g_buf[0], g_buf[1]);
    AXRegisterAppFrameCallback(ax_frame);
    for (int c = 0; c < 2; ++c) AXSetVoiceState(g_voice[c], AX_VOICE_STATE_PLAYING);
    g_on = true;
    if (rac1::snd989_mirror_enabled()) {
        g_iop_run.store(true);
        // (its core: RAC1_WIIU_IOP_CORE, default 0 - the workers' core, idle most of a frame; 2 was the game thread's, 13% of it on
        // Kerwan)
        const char* ce = std::getenv("RAC1_WIIU_IOP_CORE");
        g_iop_core = ce != nullptr ? std::atoi(ce) : 0;
        if (g_iop_core < 0 || g_iop_core > 2) g_iop_core = 0;
        // ((2026-12-30) its priority there, RAC1_WIIU_IOP_PRIO: under what a picture or the game's step waits for on that core - a few ms at a time, and the
        // voices hold 50 -, over every longer work (16 and on). It was 10, above all but the network)
        const char* const pe = std::getenv("RAC1_WIIU_IOP_PRIO");
        const int prio = pe != nullptr ? std::clamp(std::atoi(pe), 4, 28) : 15;
        if (OSCreateThread(&g_iop, iop_main, 0, nullptr, g_iop_stack + sizeof g_iop_stack, sizeof g_iop_stack, prio,
                           static_cast<OSThreadAttributes>(OS_THREAD_ATTRIB_AFFINITY_CPU0 << g_iop_core))) {
            OSSetThreadName(&g_iop, "rac1 IOP mirror");
            wiiu_stack_watch("rac1 IOP mirror", g_iop_stack, sizeof g_iop_stack);
            OSResumeThread(&g_iop);
        } else {
            g_iop_run.store(false);
        }
    }
    if (g_iop_run.load())
        std::printf("[wiiu] audio: AX at 48 kHz, two voices, %d samples ahead; the IOP's mirror on core %d\n", kAhead, g_iop_core);
    else
        std::printf("[wiiu] audio: AX at 48 kHz, two voices, %d samples ahead; the game's thread pushes its IOP's output\n", kAhead);
    return true;
}

void audio_out_push(const int16_t* pcm, const int16_t*, int frames, int, const float*, const float*) {
    if (!g_on || frames != kFrame || g_iop_run.load(std::memory_order_relaxed)) return;
    if (g_writer.ahead(play_pos()) > kMost) return g_writer.skip(pcm);
    write_frame(pcm, "the game was late");
}

// (Options > Sound's Mix: the Wii U's output is the s16 mix alone - High Precision changes nothing here)
bool audio_out_hp() { return false; }
void audio_out_set_hp(bool) {}

void audio_out_set_channels(int) {}
void audio_out_set_alone(bool ok) { g_alone_ok.store(ok, std::memory_order_relaxed); }
void audio_out_set_slowed(bool on) { g_slowed.store(on, std::memory_order_relaxed); }
// orig: (host) the player's Game Speed over 100%: a vsync that makes no sound of its own (its commands go with the next one's)
void audio_out_vsync_unheard() { g_unheard_ms.store(now_ms(), std::memory_order_relaxed); }
void audio_out_watch() { g_picture_tick.store(static_cast<uint32_t>(OSGetSystemTime()), std::memory_order_relaxed); }  // (once a picture; the console's sound is never unplugged)
void audio_out_step(bool in_step) { g_step_t0_ms.store(in_step ? now_ms() : 0.0, std::memory_order_relaxed); }
int audio_out_channels() { return 2; }
uint64_t audio_out_alone_total() { return g_alone_total.load(std::memory_order_relaxed); }

void audio_out_stop() {
    if (!g_on) return;
    if (g_iop_run.exchange(false)) {
        int rc = 0;
        OSJoinThread(&g_iop, &rc);
        rac1::snd989_mirror_report();
    }
    on_core(ax_core(), [](void*) { stop_here(); }, nullptr);
    if (std::getenv("RAC1_WIIU_AUDIO_LOG") != nullptr)  // (testing: each of AX's late frames)
        for (uint32_t k = 0; k < std::min<uint32_t>(g_ax_late.load(), sizeof g_late / sizeof g_late[0]); ++k)
        {
            const Late& l = g_late[k];
            char name[80] = "", from[80] = "";
            OSGetSymbolName(l.pc, name, sizeof name);
            OSGetSymbolName(l.lr[0], from, sizeof from);
            std::printf("[ax] late at %.3f s: %.2f ms, %.2f ms after the picture's start; pc %08x %s; lr %08x %s;", static_cast<double>(OSTicksToMicroseconds(static_cast<OSTime>(l.at))) / 1e6,
                        static_cast<double>(OSTicksToMicroseconds(static_cast<OSTime>(l.len))) / 1000.0, static_cast<double>(OSTicksToMicroseconds(static_cast<OSTime>(l.picture))) / 1000.0,
                        l.pc, name, l.lr[0], from);
            for (int n = 1; n < 12 && l.lr[n] != 0; ++n) std::printf(" %08x", l.lr[n]);
            std::printf("\n");
        }
}
static void stop_here() {
    for (int c = 0; c < 2; ++c) {
        AXSetVoiceState(g_voice[c], AX_VOICE_STATE_STOPPED);
        AXFreeVoice(g_voice[c]);
    }
    AXDeregisterAppFrameCallback(ax_frame);
    AXQuit();
    g_on = false;
    g_n.least = std::min(g_least, g_n.least);
    say_counts("in all", g_n, Counts{});
    const uint32_t frames = g_ax_frames.load();
    const double secs = static_cast<double>(OSTicksToMicroseconds(g_ax_last - g_ax_first)) / 1e6;
    std::printf("[wiiu] audio: AX's frames, on core %d: %u, %.2f a second, %u of them late, the longest %.2f ms\n", g_ax_core, frames, secs > 0.0 ? (frames - 1) / secs : 0.0, g_ax_late.load(),
                static_cast<double>(OSTicksToMicroseconds(static_cast<OSTime>(g_ax_longest.load()))) / 1000.0);
}
