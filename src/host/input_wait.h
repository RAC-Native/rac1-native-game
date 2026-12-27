#pragma once
// The loop's wait for the display, before it reads the pad (V-Sync on: the picture of what was pressed is then the next one in the
// swapchain's queue, not behind the ones that fill it). The engine's rac/platform/frame_wait.h, its docs/input-delay.md.
// RAC1_FRAME_QUEUE=0: no wait; RAC1_LATENCY=1: the delay measured, a line every 10 s.
#if __has_include(<rac/vk/frame_wait_display.h>)
#include <rac/vk/frame_wait_display.h>

namespace rac1 {
using InputWait = rac::platform::FrameWait<rac::vk::FrameWaitDisplay>;
}
#else  // (engine/ is pinned to a release before it: nothing waits; this half goes with the pin's next move)
namespace rac1 {
struct InputWait {
    explicit InputWait(const char*) {}
    static double now() { return 0.0; }
    void before_input(bool, double, double, int, int) {}
    void before_present(double) {}
    void after_present() {}
    int queued() const { return 0; }
};
}
#endif
