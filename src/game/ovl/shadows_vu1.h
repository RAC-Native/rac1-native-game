// The VU1 shadow-mesh program (588 instructions at micro address 0, uploaded by MPG from the boot
// ELF's 0x10e810 by the shadows' set-up 0x1fc740; the render frame's program 7): at 0 its
// start-up (the two view matrices, the clipped fans' GIF tag, the screen constants), at 0xc one
// batch of a textured triangle strip projected and kicked to the GS, at 0xe the same with each
// triangle that crosses the view's sides or near plane disabled in the strip (ADC) and drawn
// instead as a fan clipped in clip space.
#ifndef RAC1_GAME_OVL_SHADOWS_VU1_H
#define RAC1_GAME_OVL_SHADOWS_VU1_H
#if defined(__WIIU__) || defined(RAC1_WIIU_VIEW_PC)
#include <game/render/wiiu_view.h>
#endif

#include <runtime/vu/vu_interpreter.h>

#include <cstdint>
#include <functional>
#if RAC1_WIIU_VIEW
#include <vector>
#endif

namespace rac1 {

// orig: 0x0010e818
void shadows_vu1(VUState& vu, uint32_t start, const std::function<void(uint32_t)>& kick);
// Registers it with the VU1 backend (by the hash of its code: runtime/vu/vu1.h).
void shadows_vu1_register();

#if RAC1_WIIU_VIEW
// (host, the Wii U's chain reader; RAC1_WIIU_VU7_HOST) A batch the reader keeps (the MRP draws it from its input) needs from the
// program only its strip's ADC flags and the GS state its kicks leave. With a request set on the calling thread, the thread's
// next start at 0xc / 0xe (the fast rules on):
// - mode 1: the flags made on the host (0xe: each vertex's clip-space position and CLIP, the FCAND of its triangle; 0xc: none
//   disabled), and the program run on the batch's last vertices alone (0xe three, 0xc four or five), for the GS state and the registers it leaves;
// - mode 2 (check): the flags made on the host and the whole program run as before, the reader comparing the two.
// `done` says the request was taken, `replaced` that the program ran on the last `tail` vertices only (the reader then takes
// `flags` as the batch's). Not taken (the fog's range past what the flags assume, too few vertices): the program runs.
struct Vu7HostRequest {
    int mode = 0;
    std::vector<uint8_t> flags;
    bool done = false, replaced = false;
    uint32_t tail = 0;  // (replaced: how many vertices the program ran on)
};
void shadows_vu1_host_request(Vu7HostRequest* r);
#endif
}  // namespace rac1

#endif
