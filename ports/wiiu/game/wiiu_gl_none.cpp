// The OpenGL entry points on the Wii U. There is no OpenGL there: the PC's renderers keep their GL code, and every path of the Wii
// U's leaves before it. A call that slips through - code taken over from the PC's side, as the skins' texture arrays did (2026-12-26:
// every level closed the game) - was a jump to address 0. Here each entry point (glad's pointers) is a stand-in that does nothing and
// returns 0; the place it was called from goes to the log, once, so that it is found (powerpc-eabi-addr2line on the build's elf).
#include <glad/glad.h>

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace {
std::atomic<uint32_t> g_from[32];  // (the places seen: past these, silent)

extern "C" int rac1_wiiu_gl_call() {
    const uint32_t from = reinterpret_cast<uint32_t>(__builtin_return_address(0));
    for (std::atomic<uint32_t>& f : g_from) {
        uint32_t seen = f.load(std::memory_order_relaxed);
        if (seen == 0 && f.compare_exchange_strong(seen, from)) {
            std::printf("[gl] an OpenGL call from %08x: there is no OpenGL here, nothing done\n", static_cast<unsigned>(from));
            std::fflush(stdout);
            return 0;
        }
        if (seen == from) return 0;
    }
    return 0;
}
const GLubyte* gl_string(GLenum) { return reinterpret_cast<const GLubyte*>("3.3 none"); }
}  // namespace

// At the start, before the game's host
void rac1_wiiu_gl_none() {
    gladLoadGLLoader([](const char* name) -> void* {
        return std::strcmp(name, "glGetString") == 0 ? reinterpret_cast<void*>(gl_string) : reinterpret_cast<void*>(rac1_wiiu_gl_call);
    });
}
