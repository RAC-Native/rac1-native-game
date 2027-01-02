// The priority of a thread the engine makes for itself (2026-12-28). A std::thread on the Wii U is wut's: on any core, at 16, the priority of the
// program's own threads, so that one at work keeps the game's update or the picture waiting for its core. One made while rac1_wiiu_threads_low(true)
// holds, by the same thread, gets the time the others leave: it runs where a core has nothing else to do and gives it back at once.
// For the reader of the others' screens (rac/net/screen_share.h, some milliseconds a picture): net_play.cpp's screens_take_low.
#include <coreinit/thread.h>

#include <cstddef>

namespace {
constexpr int kLow = 28;  // (0 the first .. 31; the log's sender is at 30)
OSThread* g_low_for = nullptr;
}  // namespace

void rac1_wiiu_threads_low(bool on) { g_low_for = on ? OSGetCurrentThread() : nullptr; }

extern "C" {
struct __pthread_t;
int __real___syscall_thread_create(__pthread_t** thread, void* (*fn)(void*), void* arg, void* stack, std::size_t size);
int __wrap___syscall_thread_create(__pthread_t** thread, void* (*fn)(void*), void* arg, void* stack, std::size_t size) {  // (its handle is the OSThread)
    const int rc = __real___syscall_thread_create(thread, fn, arg, stack, size);
    if (rc == 0 && g_low_for != nullptr && g_low_for == OSGetCurrentThread()) OSSetThreadPriority(reinterpret_cast<OSThread*>(*thread), kLow);
    return rc;
}
}
