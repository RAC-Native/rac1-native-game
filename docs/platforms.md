# Other platforms

rac1-native runs on Linux x86-64, and on Windows x86-64; Windows is no longer experimental: players
have played through the game on it. It also runs on macOS on Apple Silicon, with a Metal renderer (a
contributor's port, #116, #119). This page is the state of the Windows port, what remains, and
notes on macOS and other devices (ARM64 and Android, in progress on a branch).

The goal is one codebase that builds on Linux and Windows and behaves identically on both: same
game state, same oracle results, same reference images.

## What is already portable

- **The libraries.**
  - GLFW: window, input, gamepads.
  - glad and OpenGL 4.6.
  - volk and Vulkan-Headers, for the optional [Vulkan](vulkan.md) renderer: volk finds the
    system's Vulkan loader when the game starts, so nothing of Vulkan is needed to build.
  - Dear ImGui, the debug menu's widgets.
  - miniaudio: audio output.
  - OpenGOAL's 989snd.

  All of them support Windows.
- **The game's code** (`src/game/`) is standard C++20 with no operating-system calls.
- **OpenGL 4.6**, compute shaders included, is supported on Windows by the NVIDIA, AMD and Intel drivers,
  and so is **Vulkan 1.3**. The Vulkan renderer's shaders need `glslc` at build time on both systems
  (the CI installs it: `glslc` on Linux, `mingw-w64-clang-x86_64-shaderc` in MSYS2).

## The host interface

Every operating-system call is behind one small interface, `src/platform/platform.h`, with one
implementation per system: `platform_posix.cpp` (Linux) and `platform_win32.cpp` (Windows). CMake
compiles one of them. `src/game/` and `runtime/` call the interface and stay standard C++.

| Area | Where it is used | Linux | Windows |
|---|---|---|---|
| The game frame's coroutine ([Decisions](decisions.md), 12) | `engine/src/rac/ps2/ee_thread.cpp` | a hand-written context switch on x86-64 and AArch64 (`engine/src/rac/platform/coroutine_*.S`, `ctx_switch.h`), `ucontext` on other architectures; a 64 MB `mmap` stack | a fiber (`CreateFiberEx`, 64 MB reserved) |
| The FPU mode in the coroutine ([Decisions](decisions.md), 11) | the coroutine's start | the new context's frame copies the thread's (MXCSR and the x87 control word, or FPCR), and each switch saves and restores them, as `getcontext` / `swapcontext` do | the fiber copies the host thread's (`fegetenv` and MXCSR), and each fiber keeps its own (`FIBER_FLAG_FLOAT_SWITCH`) |
| Float rounding toward zero ([Decisions](decisions.md), 11) | `runtime/ee/ps2_fpu.h` | `fesetround` and MXCSR | the same calls (MinGW-w64 has both) |
| Memory-mapped files | `src/io/mapped_file.h` (the setup) | `mmap` | `CreateFileMapping` / `MapViewOfFile` |
| Reads of the disc at an offset | `engine/src/rac/ps2/forms/disc/rac1/disc.cpp` (the disc's files in `assets/disc/`, or the image with `RAC1_READ_ISO=1`; a data disc's in `assets/disc-<serial>-<version>/`, through the same reads) | `pread`, `posix_fadvise` | `ReadFile` with an offset; a file past 240 characters opened with the `\\?\` prefix |
| Settings and saves folders | the options pages, the controls, the memory card | `~/.config/rac1-native/`, `~/.local/share/rac1-native/` (or `XDG_*`) | `%APPDATA%\rac1-native\` |
| Files by path | the settings files | `fopen` | `_wfopen` (any characters) |
| The local time | the memory card's dates, the CDVD clock | `localtime_r` | `localtime_s` |
| Thread ids, CPU time | the audio threads, the frame profiler | `gettid`, `clock_gettime` | `GetCurrentThreadId`, `GetThreadTimes` |
| The process's resources (`process_memory`, `process_cpu_ms`, `process_threads`, `gpu_client_info`) | the debug menu's profiler (`src/profiler/`) | `/proc/self/status`, `/proc/self/task/*/{comm,schedstat}`, `CLOCK_PROCESS_CPUTIME_ID`, the DRM's `/proc/self/fdinfo` and amdgpu's sysfs | `GetProcessMemoryInfo`, `GetProcessTimes`, a Toolhelp snapshot with `GetThreadTimes` / `GetThreadDescription`; no GPU account (the GL extensions instead) |
| The setup's helper programs | `src/setup/setup_manager.cpp` | `posix_spawnp` | `CreateProcessW` |
| The environment | the debug tools gate | `environ`, `unsetenv` | `_environ`, `_putenv_s` |
| Backtraces (`EE_BT`) | `engine/src/rac/ps2/ee_memory.cpp` | glibc's `backtrace` | the return addresses (`CaptureStackBackTrace`), for `addr2line` |
| The console and the timer at start (`process_begin` / `process_end`) | `src/host/orig_main.cpp`'s `main` | nothing | the console's QuickEdit mode off (a click in the console window paused the game) and `timeBeginPeriod(1)` (a sleep wakes up within ~1 ms, not 15.6 ms), both put back at the exit |
| Thread priority | `src/host/host_priority_{posix,win32}.cpp` | rtkit over D-Bus | `SetThreadPriority` |
| The disc image's link | the setup, `engine/src/rac/ps2/forms/disc/rac1/disc.cpp` (`RAC1_READ_ISO=1`) | a symbolic link (on an exFAT or FAT32 drive as on Windows) | a link if allowed, else the path in `assets/iso/disc-path.txt` |
| The disc's extraction | `tools/disc_extract.py` (the setup) | plain files | plain files (no links); a path past 240 characters with the `\\?\` prefix |
| The data discs (`--data-iso`) | `tools/setup.py`, `assets/data-discs.txt` | plain files, as the disc's | plain files, as the disc's; `setup.cmd` passes `--data-iso` on (a disc image dropped on it is the game's disc) |

The Linux side behaves as before: the three reference images are unchanged.

Left as they are, Linux only: the sampling profiler (`src/host/sample_prof.cpp`, `RAC1_SAMPLE_PROF`,
a no-op elsewhere) and the overlay matcher's `--ported` count (it calls `grep`; the setup does not
use it).

The coroutine's switch on POSIX systems is written by hand for x86-64 and AArch64
(`engine/src/rac/platform/coroutine_x86_64.S`, `coroutine_aarch64.S`, adapted from the R&C2 port,
rac2-native-game, MIT): it saves the callee-saved registers and the float control registers (MXCSR
and the x87 control word, or FPCR) on the context's own stack and swaps the stack pointers. It
replaced `ucontext` for compatibility, not speed: `ucontext` is deprecated on macOS and Android's C
library (bionic) does not have `getcontext` / `makecontext` / `swapcontext`. `ucontext` remains the
switch on other architectures; on Linux `RAC1_COROUTINE=ucontext` picks it for one run, and CMake's
`-DRAC1_UCONTEXT=ON` compiles only it, to compare (the game's state is the same with both: checked
with `RAC1_RAMHASH`). Windows keeps its fiber.

## The compiler

The port must stay faithful: the PS2's float rounding, and the same results as the original in
every oracle check. That depends on the compiler generating the same float operations on both
platforms. The build uses `-frounding-math` and `-ffp-contract=off` (no `a * b + c` fused into
one rounding) with both GCC and clang; adding `-ffp-contract=off` left the Linux reference images
unchanged.

- **clang** on Windows (MSYS2's CLANG64 environment), or GCC for MinGW-w64. Both have the GCC
  extensions the code uses, and the same float behaviour as the Linux build, so the game's state
  should match bit for bit.
- **MSVC** (Visual Studio's compiler) is not supported: CMake stops with a message. It would mean
  more work (GCC extensions; the very large generated sources) and more risk to float exactness;
  it is a later step if it is ever needed.

Windows-specific build settings (`CMakeLists.txt`): a 64 MB main-thread stack (Windows gives
1 MB; the game's code also runs on the main thread outside the coroutine), the C++ runtime
linked in when FFmpeg is not, a manifest (`src/platform/win32/`) that makes the program's file
names UTF-8, and GCC's large object format for the biggest generated sources.

Cross-compiling from Linux (Debian / Ubuntu: `sudo apt install clang lld mingw-w64`):

```bash
cmake -S . -B build-win -DCMAKE_TOOLCHAIN_FILE=cmake/toolchains/clang-x86_64-w64-mingw32.cmake
cmake --build build-win -j 4
```

(`cmake/toolchains/mingw-w64-x86_64.cmake` does the same with GCC.) This needs the generated
sources, which `./setup.sh` makes on Linux: they are the same on Windows.

## Verification

- **Build:** a CI workflow (`.github/workflows/build.yml`) builds on Linux, on a Windows runner
  (MSYS2, clang) and cross-compiled from Linux, and on a Linux ARM64 runner (not blocking yet: the ARM64
  port is in progress, #78). A public CI has no disc, so it cannot generate the
  game's code: it builds with `-DRAC1_NO_GENERATED=ON`, which compiles everything else (the
  hardware layer, the formats, the platform layer, the setup mode, the debug menu, the host, the
  game's hand-written code) and links nothing.
- **Behaviour:** the headless reference runs on Windows (`RAC1_HEADLESS`) should give the same
  image hashes as on Linux, and the oracle checks must pass. These need the player's own disc, so
  they run on a developer's machine, not in public CI. An image can differ for a reason other than
  the game's state: the pictures come from the GPU and its driver, and the host renderer uses the
  C library's `sin` / `cos`, which differ between glibc and Windows. The same GPU on both systems
  is the fair comparison; the game's own code does not call them.
- **A human playtest** on a Windows PC.

## State

1. Done: the host interface on Linux, with no change in behaviour (same reference hashes).
2. Done: the Windows implementations, the clang / MinGW-w64 build, the toolchain files. The full
   game also cross-compiles and links from Linux with clang and with GCC.
3. Done: the setup (`setup.cmd`, or `./setup.sh` in MSYS2's shell; both run `tools/setup.py`), and
   the Windows instructions in [Setup](setup.md#on-windows).
4. Done: the CI workflow (Linux, Windows, and the Windows cross-build; a Linux ARM64 build that does not block yet). Played through by players on
   Windows. To do: the reference runs and the oracle on Windows.
5. Done: the launcher (`rac1-launcher.exe` on Windows, `rac1-launcher-linux-x64` on Linux), which
   downloads the game and runs the setup with the player's own disc (see [The launcher](launcher.md));
   it is attached to the releases since 0.5.0. Releases stay source only: the player still builds the game from their disc.

What has been tried least: everything that only a Windows machine shows, on more than one PC. The
fiber and its FPU mode, the paths, the disc's reads, the setup's helper programs, the audio
(miniaudio's WASAPI), the gamepads, the window. The cross-builds use MinGW-w64's older C runtime (`msvcrt.dll`) and GCC's
C++ library; MSYS2's CLANG64 uses the newer one (UCRT) and LLVM's C++ library, which the CI's
Windows job compiles against.

## macOS

macOS stops at OpenGL 4.1 (deprecated, no compute shaders), so the OpenGL renderer can't run
there. On macOS (Apple silicon) the game draws with [Metal](metal.md): the Vulkan renderer's code on
a layer that implements Vulkan's calls with Metal. The Vulkan renderer itself has not been tried
through MoltenVK.

## Other devices

The code is portable C++, but a device needs more than a renderer:
- a graphics API it supports (OpenGL ES or a console's own);
- a little-endian processor, because the game's memory is little-endian like the PS2's;
- enough memory and speed.

Each such port is its own project. The first, to ARM64 and Android, is in progress on the
`port/android` branch, not on `main` (#78); the CI's Linux ARM64 build does not pass yet (parts of
the PS2 layer still use x86 instructions), so it does not block.

## Specifications (Windows)

Minimum Spec Recommended for Windows Users:

CPU : AMD FX-8350 or Intel i5
Memory: 2 GB
GPU : AMD Radeon R3, Nvidia GeForce GT 220 or Intel HD Graphic 4000
Disk: HDD
Windows 10 / 11

Recommended Original Spec for Windows Users:

CPU : AMD FX-8350 or Intel i5
Memory: 6 GB
GPU : NVIDIA Geforce 1080 or AMD Radeon R9 / R10
Disk: HDD
Windows 10 / 11

Recommended Maximum Spec for Windows Users:

CPU : AMD Ryzen Series or Intel Core I Series
Memory: 8 GB
GPU : NVIDIA Geforce 1080
Disk: HDD or SSD
OS: Windows 10*

*Maximum Settings still have unique issues for Windows 11 Users.
