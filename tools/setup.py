#!/usr/bin/env python3
"""rac1-native's guided setup (run it through ./setup.sh; on Windows, setup.cmd).

From a fresh clone and your own disc image (Ratchet & Clank: the North American disc SCUS-97199 or the European PAL disc
SCES-50916) to the game:
  1. checks the system and says what to install;
  2. checks your disc image: without --iso, the one it picks among those it finds (assets/iso/ and the rest: pick_discs);
  3. extracts the whole disc into assets/disc/ (tools/disc_extract.py): the game reads those files, not the image;
  4. generates the part of the game's code that is made from the game's own code on the disc
     (Python only, before the build): the boot executable and the overlay maps it needs, then
     tools/codegen/generate_all.py into assets/generated/src/;
  5. builds the game (build/rac1-native);
  6. generates the game's data into assets/ (`rac1-native --setup`, one step at a time), and makes the
     setup find the disc again (assets/iso/rac1-ntsc-u.iso, or assets/iso/rac1-pal.iso for the PAL disc);
  7. offers to start the game.
With --data-iso <image> (repeatable), other releases' discs as sources of data only (the Japanese disc: the Japanese
voices), each extracted into assets/disc-<serial>-<version>/ and listed in assets/data-discs.txt (data_discs_step); the
images found that give something the game's disc lacks are taken as data discs too (pick_discs).

Re-runnable: the build only recompiles what changed, and each step is redone only when the sources
that make its output (or the disc) changed since it last ran, when its output is missing (deleted since: a quick
look at its files, step_missing), or when it is forced (--force).
The record of what was generated with what is assets/setup-state.json. docs/setup.md is the guide.

With --output-dir <dir>, every run-time file above (the disc's files, the boot executable, the overlay maps, the data, the
links to the image, the record) goes into <dir> instead of assets/, and the game's setup mode is told the same; --remember
also writes <dir> into build/assets.txt, where the game looks for it (src/io/asset_paths.h). Without it, the folder is
RAC1_ASSETS, else build/assets.txt's, else assets/: the game's own choice. The generated sources stay in the repository's
assets/generated/src/ (a build input, not run-time data).

Each run (the first, the ones after a git pull, and the one after --update) first brings engine/ (the git submodule
rac-engine, the engine the native ports share) to the commit this checkout pins: git submodule update --init --recursive;
a folder without git (a source zip, which never carries a submodule) gets the pinned commit from GitHub (engine_fetch_zip).

`tools/setup.py --code-inputs` (for CMake) prints the fingerprint of the generated code's sources, then
those sources, one per line. `tools/setup.py --check` (for play.cmd) changes nothing: it prints what a setup would
redo now, and exits with 10 when that is something (0 when the game is up to date); engine/ missing, not at the commit
this checkout pins, or with local changes is one of those things. `tools/setup.py --check-system`
does step 1 only (exit status 0, 1, or 20: build in a container), `--container-info` (for the launcher) prints the
build container's name, image and packages, for immutable systems (SteamOS, Bazzite...; docs/setup.md).
"""

import argparse
import errno
import hashlib
import json
import math
import os
import re
import shutil
import struct
import subprocess
import sys
import time
import urllib.request
import zipfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import asset_root  # noqa: E402
import bundled_mods  # noqa: E402
import disc_extract  # noqa: E402

ROOT = Path(__file__).resolve().parents[1]
WINDOWS = os.name == "nt"  # (a native Windows Python: MSYS2's CLANG64 / UCRT64 one, or python.org's)
MACOS = sys.platform == "darwin"  # (Apple silicon: the Metal renderer, docs/metal.md)
SETUP_CMD = "setup.cmd" if WINDOWS else "./setup.sh"  # (what the messages tell the player to run)
BUILD_DIR = ROOT / "build"
EXE = BUILD_DIR / ("rac1-native.exe" if WINDOWS else "rac1-native")
REPO_ASSETS = asset_root.REPO_ASSETS  # (the generated sources, a build input, always here: CODE_ROOT)


def take_output_dir(argv):
    """--output-dir <dir> (or --output-dir=<dir>) taken out of argv, before anything else reads it (the folders below are
    made from it, and the one-word modes, --check..., compare argv whole); None when not given."""
    for i, a in enumerate(argv):
        if a == "--output-dir" and i + 1 < len(argv):
            value = argv[i + 1]
            del argv[i:i + 2]
            return Path(value).expanduser().resolve()
        if a.startswith("--output-dir="):
            del argv[i]
            return Path(a.split("=", 1)[1]).expanduser().resolve()
    return None


# The game's run-time data: --output-dir, else the game's own choice (RAC1_ASSETS, build/assets.txt, assets/)
OUTPUT_DIR = take_output_dir(sys.argv) if __name__ == "__main__" else None
ASSETS_DIR = OUTPUT_DIR or asset_root.asset_root()  # (tools/asset_root.py: the tools' copy of the game's rule)
# where the setup finds the disc again (runtime/kernel/disc.cpp: the game too, with RAC1_READ_ISO=1): a link, one name
# per region
GAME_ISOS = {"NTSC-U": ASSETS_DIR / "iso/rac1-ntsc-u.iso", "PAL": ASSETS_DIR / "iso/rac1-pal.iso"}
# where links cannot be made (Windows without the privilege), the disc image's path instead (runtime/kernel/disc.cpp)
GAME_ISO_PATH_FILE = ASSETS_DIR / "iso/disc-path.txt"
STATE_FILE = ASSETS_DIR / "setup-state.json"
# the disc, extracted (tools/disc_extract.py): what the game reads while it runs (runtime/kernel/disc.cpp)
DISC_DIR = ASSETS_DIR / "disc"
SECTOR = 2048

# The generated code: tools/codegen/generate_all.py writes CODE_ROOT/src/... (the same tree as src/), and
# this tool adds GEN_LIST, the list of the generated files for CMake (src/game/CMakeLists.txt).
CODE_ROOT = REPO_ASSETS / "generated"
GEN_SRC = CODE_ROOT / "src"
GEN_LIST = GEN_SRC / "generated_sources.cmake"
GENERATE_ALL = ROOT / "tools/codegen/generate_all.py"
DUMPS = ASSETS_DIR / "dumps"  # the disc's boot executable: SCUS_971.99 (NTSC-U) or SCES_509.16 (PAL)
OVERLAY_MAPS = ASSETS_DIR / "generated/overlay_map"
# Another region's disc (PAL): the region table (addresses and their shifts against the NTSC-U build the ports are written
# against), data/regions/<serial>.txt; tools/overlay_match/region_maps.py and region_view.py read it.
REGIONS = ROOT / "data/regions"

# The generated code's sources: the generators and their inputs, the overlay readers they import and the region tables
# (a PAL disc's code is read at NTSC-U's addresses through them). No header of src/game: the generators left read
# none. (The boot executable they also read is a step of its own, below.)
# (ENGINE_CODEGEN: the ones the ports share, tools/codegen/engine_tools.py's NAMES)
ENGINE_CODEGEN = ["engine/tools/codegen/%s.py" % n for n in ("r5900dis", "vu_timing", "vu2cpp", "vu2cpp_fast", "gen_common")]
CODE_SOURCES = ["tools/codegen/**/*", *ENGINE_CODEGEN, "tools/overlay_match/overlay_match.py", "tools/overlay_match/front_match.py",
                "tools/overlay_match/region_maps.py", "tools/overlay_match/region_view.py", "data/regions/*.txt"]
# What the generated VU programs come from, for the data steps that run them
VU_CODEGEN = ["engine/tools/codegen/vu2cpp*.py", "engine/tools/codegen/vu_timing.py", "tools/codegen/vu_micro.py"]

# The disc's files: every byte of the image, extracted once (redone when the disc or the extractor changes).
DISC_STEP = ("disc", "the disc's files", ["tools/disc_extract.py"])
# The steps before the build, done by this tool (Python only), with the sources that make each one's output.
CODE_STEPS = [
    ("elf", "the boot executable", []),
    ("overlay", "the overlay address maps", ["tools/overlay_match/*.py", "data/regions/*.txt", "src/game/ovl/variants_l*.cpp"]),
    ("code", "the generated code", CODE_SOURCES),
]
# The data steps of `rac1-native --setup --step <name>`, in order, with the sources that make each
# one's output: a change to any of them (after a git pull) makes the step run again.
STEPS = [
    ("moby", "the moby models and textures",
     ["src/setup/mrp_export.*", "src/setup/kick_trace.*", "src/formats/**/*", "src/game/ovl/moby_vu1*",
      "tools/codegen/gen_moby_vu_fast.py", *VU_CODEGEN, "runtime/vu/**/*"]),
    ("world", "the world geometry and textures",
     ["src/setup/mrp_export.*", "src/setup/world_trace.*", "src/formats/**/*", "src/game/ovl/world_vu1*",
      "tools/codegen/gen_world_vu.py", *VU_CODEGEN, "src/game/render/mrp_world_assets.*", "runtime/vu/**/*"]),
    ("flight", "the flight between planets (the loading screen)",
     ["src/setup/scene_export.*", "src/setup/kick_trace.*", "src/formats/**/*", "src/game/ovl/moby_vu1*",
      "tools/codegen/gen_moby_vu_fast.py", *VU_CODEGEN, "src/game/render/mrp_world_assets.*", "runtime/vu/**/*"]),
]
STEP_NAMES = [DISC_STEP[0]] + [s[0] for s in CODE_STEPS] + [s[0] for s in STEPS]

def enable_windows_colors():
    """The console's escape sequences (Windows 10 and newer); False when they cannot be turned on."""
    try:
        import ctypes
        kernel32 = ctypes.windll.kernel32
        handle = kernel32.GetStdHandle(-11)  # STD_OUTPUT_HANDLE
        mode = ctypes.c_uint32()
        return bool(kernel32.GetConsoleMode(handle, ctypes.byref(mode))) and \
            bool(kernel32.SetConsoleMode(handle, mode.value | 0x0004))  # ENABLE_VIRTUAL_TERMINAL_PROCESSING
    except (AttributeError, OSError):
        return False


USE_COLOR = sys.stdout.isatty() and (not WINDOWS or enable_windows_colors())
# Run by the launcher (tools/launcher/, RAC1_LAUNCHER=1): the progress also as lines of their own that it reads,
# "@step <n> <total> <message>" and "@progress <percent>" (it shows them as its progress bar, not as text)
LAUNCHER = os.environ.get("RAC1_LAUNCHER") == "1"


def disable_windows_quick_edit():
    """The console's QuickEdit mode off while the setup works, back on when it ends (atexit): with it, a click in the
    window starts a text selection and every program writing to the console (this script, the build, the game's
    --setup) waits until the selection ends - the setup looks frozen. At the end it is back, to copy a message."""
    try:
        import atexit
        import ctypes
        kernel32 = ctypes.windll.kernel32
        handle = kernel32.GetStdHandle(-10)  # STD_INPUT_HANDLE
        mode = ctypes.c_uint32()
        if not kernel32.GetConsoleMode(handle, ctypes.byref(mode)):
            return
        # ENABLE_EXTENDED_FLAGS (0x80) set for ENABLE_QUICK_EDIT_MODE's bit (0x40) to be taken
        if kernel32.SetConsoleMode(handle, (mode.value | 0x0080) & ~0x0040):
            atexit.register(lambda: kernel32.SetConsoleMode(handle, mode.value | 0x0080))
    except (AttributeError, OSError):
        pass


if WINDOWS:
    disable_windows_quick_edit()


def color(code, text):
    return f"\033[{code}m{text}\033[0m" if USE_COLOR else text


def step(n, total, msg):
    if LAUNCHER:
        print(f"@step {n} {total} {msg}", flush=True)
    print("\n" + color("1;36", f"[{n}/{total}] {msg}"), flush=True)


def progress(done, total):
    """For the launcher: how far the current step is (a percent line, when it changed)."""
    if LAUNCHER and total:
        pct = min(100, done * 100 // total)
        if pct != getattr(progress, "last", None):
            progress.last = pct
            print(f"@progress {pct}", flush=True)


def ok(msg):
    print(color("32", f"  OK  {msg}"), flush=True)


def warn(msg):
    print(color("33", f"  !   {msg}"), flush=True)


def fail(msg):
    print(color("1;31", f"  ERROR  {msg}"), flush=True)
    sys.exit(1)


# --- A full disk (GitHub issue #189) ------------------------------------------------------------
# A disk that fills up during the setup made a step fail with a generic error and left the install half made. The setup
# now checks the free space before it writes (check_space, below), and reports a disk that filled up anyway as such.

GB = 2**30
LOW_SPACE = 512 << 20  # (after a step failed: less than this free on its disk, and the full disk is the likely cause)
NO_SPACE = 64 << 20  # (after a data step that finished: less than this, and a file's last bytes may not have been written)
DISK_FULL_TEXTS = ("No space left on device", "There is not enough space on the disk", "disk is full")


def is_disk_full(e):
    """An OSError for a full disk: ENOSPC (Linux, macOS; Python maps Windows' errors to it too), or Windows'
    ERROR_DISK_FULL (112) / ERROR_HANDLE_DISK_FULL (39)."""
    return isinstance(e, OSError) and (e.errno == errno.ENOSPC or getattr(e, "winerror", None) in (112, 39))


def existing_dir(path):
    """`path` (resolved: assets/disc may be a link to another disk), or its nearest folder that exists."""
    p = Path(path)
    try:
        p = p.resolve()
    except OSError:
        pass
    while not p.exists() and p.parent != p:
        p = p.parent
    return p


def free_bytes(path):
    try:
        return shutil.disk_usage(existing_dir(path)).free
    except OSError:
        return None


def fail_disk_full(path, doing, need=None):
    """The disk of `path` filled up while `doing`: the error, with what to do."""
    free = free_bytes(path)
    left = "" if free is None else f" ({free / GB:.1f} GB free)"
    needed = f"\n  The setup needs about {need / GB:.1f} GB free there to finish." if need else ""
    fail(f"The disk is full: {doing} stopped for lack of space on the disk of\n    {existing_dir(path)}{left}{needed}\n"
         f"  Free some space on that disk (or move the game's folder to a larger one), then run {SETUP_CMD} again:\n"
         "  what was not finished is made again.")


def fail_if_disk_full(path, doing, output=""):
    """After a step failed (a child program, whose error cannot be read): when its disk is (nearly) full, or its output
    says so, the disk-full error instead of the generic one."""
    free = free_bytes(path)
    if (free is not None and free < LOW_SPACE) or any(t.lower() in (output or "").lower() for t in DISK_FULL_TEXTS):
        fail_disk_full(path, doing)


def ask(question, default):
    """A yes / no question; False when there is no one to answer it."""
    if not sys.stdin.isatty():
        return False
    try:
        reply = input(f"  {question} {'[Y/n]' if default else '[y/N]'} ").strip().lower()
    except (EOFError, KeyboardInterrupt):
        print()
        return False
    return default if not reply else reply.startswith("y")


# --- 1. The system ------------------------------------------------------------------------------

OS_RELEASE = Path("/etc/os-release")


def os_release():
    """/etc/os-release's keys (their values in lower case), {} when it cannot be read."""
    data = {}
    try:
        for line in OS_RELEASE.read_text().splitlines():
            if "=" in line:
                k, v = line.split("=", 1)
                data[k.strip()] = v.strip().strip('"\'').lower()
    except OSError:
        pass
    return data


def detect_distro():
    data = os_release()
    if not data:
        return None
    ids = [data.get("ID", "")] + data.get("ID_LIKE", "").split()
    for family, names in (("debian", ("debian", "ubuntu")), ("fedora", ("fedora", "rhel", "centos")),
                          ("arch", ("arch",))):
        if any(i in names for i in ids):
            return family
    return None


def pkg_config(*modules, extra_path=None):
    if not shutil.which("pkg-config"):
        return False
    env = dict(os.environ)
    if extra_path and Path(extra_path).is_dir():
        env["PKG_CONFIG_PATH"] = extra_path + ":" + env.get("PKG_CONFIG_PATH", "")
    return subprocess.run(["pkg-config", "--exists", *modules], env=env, stdout=subprocess.DEVNULL,
                          stderr=subprocess.DEVNULL).returncode == 0


# (CMakeLists.txt also looks for FFmpeg in Homebrew's prefix)
HOMEBREW_PKGCONFIG = "/home/linuxbrew/.linuxbrew/lib/pkgconfig"


def has_header(*paths):
    return any(Path("/usr/include", p).exists() for p in paths)


def cmake_ok():
    if not shutil.which("cmake"):
        return False
    try:
        ver = subprocess.check_output(["cmake", "--version"], text=True).split()[2]
        return tuple(int(x) for x in ver.split(".")[:2]) >= (3, 20)
    except (subprocess.SubprocessError, ValueError, IndexError):
        return False


def glslc_ok():
    """A GLSL to SPIR-V compiler for the Vulkan renderer's shaders (CMakeLists.txt looks for the same two)."""
    return shutil.which("glslc") is not None or shutil.which("glslangValidator") is not None


def vulkan_driver_ok():
    """A Vulkan driver installed (not needed to build: without one the game starts with OpenGL). Linux: an ICD file in
    one of the loader's folders; Windows: the loader, vulkan-1.dll, which the graphics drivers install. True when it
    cannot tell."""
    if WINDOWS:
        system = os.path.join(os.environ.get("SystemRoot", r"C:\Windows"), "System32")
        return not os.path.isdir(system) or os.path.exists(os.path.join(system, "vulkan-1.dll"))
    if MACOS:
        return True
    dirs = [os.environ.get("XDG_DATA_HOME") or os.path.expanduser("~/.local/share")]
    dirs += (os.environ.get("XDG_DATA_DIRS") or "/usr/local/share:/usr/share").split(":")
    dirs += ["/etc", "/usr/share", "/usr/local/share"]
    env_files = os.environ.get("VK_DRIVER_FILES") or os.environ.get("VK_ICD_FILENAMES")
    if env_files:
        return True
    return any(any(Path(d, "vulkan", "icd.d").glob("*.json")) for d in dirs if d and Path(d, "vulkan", "icd.d").is_dir())


# (the packages with a Vulkan driver, for the warning when none is installed)
VULKAN_DRIVER_PACKAGES = {
    "debian": "mesa-vulkan-drivers (AMD, Intel), or NVIDIA's driver",
    "fedora": "mesa-vulkan-drivers (AMD, Intel), or NVIDIA's driver",
    "arch": "vulkan-radeon (AMD), vulkan-intel (Intel) or nvidia-utils (NVIDIA)",
}


def warn_no_vulkan_driver(distro=None):
    if vulkan_driver_ok():
        return
    if WINDOWS:
        how = "update your graphics card's driver"
    else:
        how = "install " + VULKAN_DRIVER_PACKAGES.get(distro, "your graphics card's Vulkan driver (Mesa's, or NVIDIA's)")
    warn(f"No Vulkan driver found: the game will start with OpenGL. For the Vulkan renderer, {how}.")


def compiler_ok():
    """A C++20 compiler: GCC 11+ or Clang 13+ (the one CMake would pick, c++, or either by name)."""
    for name, minimum in (("c++", 0), ("g++", 11), ("clang++", 13)):
        path = shutil.which(name)
        if not path:
            continue
        try:
            out = subprocess.check_output([path, "--version"], text=True)
            ver = int(subprocess.check_output([path, "-dumpversion"], text=True).strip().split(".")[0])
        except (subprocess.SubprocessError, ValueError):
            continue
        need = minimum or (13 if "clang" in out.lower() else 11)
        if ver >= need:
            return True
    return False


# (what, required, check, packages on Debian / Ubuntu, Fedora, Arch). The X11 and Wayland lists are
# what GLFW (built from source with both, cmake/dependencies.cmake) needs; xkbcommon is Wayland's keyboard.
DEPENDENCIES = [
    ("CMake 3.20 or newer", True, cmake_ok, "cmake", "cmake", "cmake"),
    ("a C++20 compiler (GCC 11+ or Clang 13+)", True, compiler_ok, "build-essential", "gcc-c++", "base-devel"),
    ("pkg-config", True, lambda: shutil.which("pkg-config") is not None, "pkg-config", "pkgconf-pkg-config", "pkgconf"),
    ("OpenGL development files", True, lambda: pkg_config("gl") or has_header("GL/gl.h"),
     "libgl-dev", "mesa-libGL-devel", "mesa"),
    ("X11 development files", True,
     lambda: pkg_config("x11", "xrandr", "xinerama", "xcursor", "xi", "xext"),
     "libx11-dev libxrandr-dev libxinerama-dev libxcursor-dev libxi-dev libxext-dev",
     "libX11-devel libXrandr-devel libXinerama-devel libXcursor-devel libXi-devel libXext-devel",
     "libx11 libxrandr libxinerama libxcursor libxi libxext"),
    ("Wayland development files", True,
     lambda: pkg_config("wayland-client", "wayland-cursor", "wayland-egl", "xkbcommon") and shutil.which("wayland-scanner"),
     "libwayland-dev libxkbcommon-dev", "wayland-devel libxkbcommon-devel", "wayland libxkbcommon"),
    ("FFmpeg's libavcodec (optional: plays the game's movies)", False,
     lambda: pkg_config("libavcodec", "libavutil") or pkg_config("libavcodec", "libavutil", extra_path=HOMEBREW_PKGCONFIG), "libavcodec-dev libavutil-dev", "ffmpeg-free-devel", "ffmpeg"),
    ("glslc (the Vulkan renderer's shaders; older Debian / Ubuntu without a glslc package: glslang-tools)", True,
     glslc_ok, "glslc", "glslc", "shaderc"),
]
INSTALL = {"debian": "sudo apt install", "fedora": "sudo dnf install", "arch": "sudo pacman -S --needed"}
DISTRO_NAME = {"debian": "Debian / Ubuntu", "fedora": "Fedora", "arch": "Arch"}

# Immutable ("atomic") systems: SteamOS, Bazzite, Fedora Silverblue / Kinoite and the other Fedora Atomic and Universal
# Blue images (Bluefin, Aurora), openSUSE MicroOS / Aeon... Their system folders are read-only (or their packages come
# as one image), so the build's packages cannot be installed with the package manager: the game is built in a
# container instead, distrobox (or toolbox), which shares the home folder, the display, the GPU and the sound
# (docs/setup.md, "Steam Deck, Bazzite and other immutable systems"). GitHub issue #108.
IMMUTABLE_IDS = {"steamos": "SteamOS", "bazzite": "Bazzite", "bluefin": "Bluefin", "aurora": "Aurora",
                 "silverblue": "Fedora Silverblue", "kinoite": "Fedora Kinoite", "sericea": "Fedora Sway Atomic",
                 "onyx": "Fedora Budgie Atomic", "cosmic-atomic": "Fedora COSMIC Atomic", "endless": "Endless OS",
                 "chimeraos": "ChimeraOS", "opensuse-microos": "openSUSE MicroOS", "opensuse-aeon": "openSUSE Aeon",
                 "opensuse-kalpa": "openSUSE Kalpa", "vanilla": "Vanilla OS"}
OSTREE_BOOTED = Path("/run/ostree-booted")
CONTAINER_MARKS = [Path("/run/.containerenv"), Path("/.dockerenv")]  # (podman / toolbox / distrobox; docker)
# The container: its name, and an image that has every package the game needs (Fedora's own Mesa and FFmpeg, whatever
# the host's are). The packages: the Fedora column of DEPENDENCIES, Python, and what the game needs to run in the
# container (Mesa's OpenGL and Vulkan drivers, the sound's client libraries).
CONTAINER_NAME = "rac1-native"
CONTAINER_IMAGE = "registry.fedoraproject.org/fedora-toolbox:44"
CONTAINER_RUNTIME_PACKAGES = "python3 mesa-dri-drivers mesa-vulkan-drivers pulseaudio-libs alsa-lib"
# setup.py's exit status when the build's packages are missing on an immutable system: build in a container (the
# launcher offers to set one up)
EXIT_USE_CONTAINER = 20


def in_container():
    """True inside a container (distrobox, toolbox, podman, docker): its packages are installed the usual way."""
    return any(p.exists() for p in CONTAINER_MARKS) or bool(os.environ.get("CONTAINER_ID"))


def usr_read_only():
    try:
        return bool(os.statvfs("/usr").f_flag & os.ST_RDONLY)
    except (OSError, AttributeError):
        return False


def immutable_system():
    """The immutable system's name when this is one (and not a container on it), else None."""
    if WINDOWS or in_container():
        return None
    data = os_release()
    names = [data.get("ID", ""), data.get("VARIANT_ID", "")] + data.get("ID_LIKE", "").split()
    for n in names:  # (Bazzite's VARIANT_ID is "bazzite-deck", "bazzite-gnome-nvidia"...)
        for key, name in IMMUTABLE_IDS.items():
            if n == key or n.startswith(key + "-"):
                return name
    if OSTREE_BOOTED.exists():  # (Fedora Atomic and everything made from it, Endless OS)
        return data.get("NAME", "").title() or "an ostree system"
    if usr_read_only():
        return data.get("NAME", "").title() or "a system with a read-only /usr"
    return None


def container_packages():
    """Everything the container needs, in Fedora's names: the build's packages (required and optional) and the game's."""
    pkgs = []
    for dep in DEPENDENCIES:
        pkgs += dep[4].split()
    pkgs += CONTAINER_RUNTIME_PACKAGES.split()
    return list(dict.fromkeys(pkgs))


def container_tool():
    """distrobox (preferred: any image, and it shares the external drives too) or toolbox, whichever is installed."""
    for tool in ("distrobox", "toolbox"):
        if shutil.which(tool):
            return tool
    return None


def container_commands(tool, iso=None):
    """The commands that make the container, install the packages in it, run this setup in it and start the game."""
    import shlex
    pkgs = " ".join(container_packages())
    root = shlex.quote(str(ROOT))
    iso_arg = f" --iso {shlex.quote(str(iso))}" if iso else " --iso /path/to/your/ratchet.iso"
    if tool == "toolbox":
        run = f"toolbox run -c {CONTAINER_NAME}"
        create = f"toolbox create -y -i {CONTAINER_IMAGE} {CONTAINER_NAME}"
    else:
        run = f"distrobox enter {CONTAINER_NAME} --"
        create = f"distrobox create -n {CONTAINER_NAME} -i {CONTAINER_IMAGE} --yes"
    return [create, f"{run} sudo dnf install -y {pkgs}", f"cd {root}", f"{run} ./setup.sh{iso_arg}"], \
        f"cd {root} && {run} ./build/rac1-native"


def explain_container(system, iso=None):
    tool = container_tool()
    print(f"\n  This is {system}, an immutable system: its system folders are read-only, so the packages the build"
          "\n  needs cannot be installed with its package manager. Build the game in a container instead: it shares"
          "\n  your home folder, your display, your graphics card and your sound, and leaves the system as it is.")
    if tool is None:
        print("\n  Neither distrobox nor toolbox is installed. SteamOS (3.5 and newer) and Bazzite come with distrobox;"
              "\n  elsewhere install it (https://distrobox.it), then run the setup again. The commands, with distrobox:")
    else:
        print(f"\n  With {tool}, in a terminal:")
    setup_cmds, play = container_commands(tool or "distrobox", iso)
    for c in setup_cmds:
        print("    " + color("1", c))
    print(f"\n  Then play with:\n    {color('1', play)}"
          "\n  (The launcher does all of this by itself: docs/launcher.md.)")


# Windows: the MSYS2 CLANG64 environment's packages (docs/setup.md); clang is the recommended compiler there
# (the same float code as on Linux, docs/platforms.md). The OpenGL, window and audio libraries are Windows' own.
WINDOWS_DEPENDENCIES = [
    ("CMake 3.20 or newer", True, cmake_ok, "mingw-w64-clang-x86_64-cmake"),
    ("a C++20 compiler (clang 13+, or GCC 11+ for MinGW-w64)", True, compiler_ok, "mingw-w64-clang-x86_64-clang"),
    ("Ninja (the build tool)", True, lambda: shutil.which("ninja") is not None, "mingw-w64-clang-x86_64-ninja"),
    ("pkg-config (finds FFmpeg)", False, lambda: shutil.which("pkg-config") is not None, "mingw-w64-clang-x86_64-pkgconf"),
    ("FFmpeg's libavcodec (optional: plays the game's movies)", False, lambda: pkg_config("libavcodec", "libavutil"),
     "mingw-w64-clang-x86_64-ffmpeg"),
    ("glslc (the Vulkan renderer's shaders)", True, glslc_ok, "mingw-w64-clang-x86_64-shaderc"),
]


def macos_avcodec_ok() -> bool:
    """FFmpeg on macOS: by pkg-config, or Homebrew's headers and libraries as CMake finds them without it."""
    if shutil.which("pkg-config") and pkg_config("libavcodec", "libavutil"):
        return True
    return any(os.path.exists(os.path.join(p, "include", "libavcodec", "avcodec.h")) and
               os.path.exists(os.path.join(p, "lib", "libavcodec.dylib")) for p in ("/opt/homebrew", "/usr/local"))


# macOS: Apple's clang (the Command Line Tools or Xcode), the rest from Homebrew (https://brew.sh). No OpenGL, X11 or
# Wayland files (GLFW is built for Cocoa). glslc and SPIRV-Cross make the Metal renderer's shaders at build time.
# (what, required, check, Homebrew package)
MACOS_DEPENDENCIES = [
    ("CMake 3.20 or newer", True, cmake_ok, "cmake"),
    ("Apple's C++ compiler (the Command Line Tools: xcode-select --install)", True, compiler_ok, None),
    ("glslc (the Metal renderer's shaders)", True, lambda: shutil.which("glslc") is not None, "shaderc"),
    ("SPIRV-Cross (the Metal renderer's shaders)", True, lambda: shutil.which("spirv-cross") is not None, "spirv-cross"),
    ("FFmpeg's libavcodec (optional: plays the game's movies)", False, macos_avcodec_ok, "ffmpeg"),
]


def check_system_macos():
    missing_req, missing_opt = [], []
    for dep in MACOS_DEPENDENCIES:
        if not dep[2]():
            (missing_req if dep[1] else missing_opt).append(dep)
    for dep in missing_opt:
        warn(f"Not found: {dep[0]}. The game runs without it.")
    if not missing_req:
        ok("Everything needed to build the game is installed.")
    else:
        for dep in missing_req:
            print(color("1;31", f"  Missing: {dep[0]}"))
    brew = [dep[3] for dep in missing_req + missing_opt if dep[3]]
    if brew:
        cmd = "brew install " + " ".join(brew)
        if shutil.which("brew") is None:
            print("\n  Install Homebrew (https://brew.sh), then:\n    " + color("1", cmd))
        else:
            print("\n  With Homebrew:\n    " + color("1", cmd))
            if missing_req and ask("Run this command now?", False):
                if subprocess.run(cmd, shell=True).returncode == 0 and all(d[2]() for d in missing_req if d[3]):
                    missing_req = [d for d in missing_req if not d[3]]
    if missing_req:
        print(f"\n  Then run {SETUP_CMD} again.")
        sys.exit(1)


def check_system_windows():
    # (tools/windows/toolchain.ps1 says the same before it downloads the tools: this is for a shell with its own)
    bad = re.search(r"[&^;]" if " " in str(ROOT) else r"[&^;(,=]", str(ROOT))
    if bad:
        fail(f"The game's folder has a character the build tools cannot handle: {bad.group()}\n"
             f"    {ROOT}\n"
             f"  Move the game to a folder without it in its path, for example C:\\Games\\rac1-native, then run {SETUP_CMD} again.")
    # (#185: the build's tools live in the game's folder, .toolchain\msys64, and CMake's downloads cannot read their
    # certificates from a path with accents or other non-ASCII letters: "error adding trust anchors from file")
    if not str(ROOT).isascii():
        fail(f"The game's folder has letters the build tools cannot handle (accents or other non-English letters):\n"
             f"    {ROOT}\n"
             "  Move or install it to a folder whose path has only plain English letters, digits and spaces,\n"
             f"  for example C:\\Games\\rac1-native, then run {SETUP_CMD} again.")
    missing_req, missing_opt = [], []
    for dep in WINDOWS_DEPENDENCIES:
        if not dep[2]():
            (missing_req if dep[1] else missing_opt).append(dep)
    for dep in missing_opt:
        warn(f"Not found: {dep[0]}. The game runs without it.")
    warn_no_vulkan_driver()
    if not missing_req:
        ok("Everything needed to build the game is installed.")
    else:
        for dep in missing_req:
            print(color("1;31", f"  Missing: {dep[0]}"))
    wanted = missing_req + missing_opt
    if wanted:
        cmd = "pacman -S --needed " + " ".join(dep[3] for dep in wanted)
        print("\n  With MSYS2 (https://www.msys2.org), in its CLANG64 shell:\n    " + color("1", cmd) +
              "\n  then run the setup from that shell (or with MSYS2's clang64\\bin folder in your PATH).")
    if missing_req:
        print(f"\n  Then run {SETUP_CMD} again.")
        sys.exit(1)


def check_system(iso=None):
    """Exits (1) when something required is missing, or (EXIT_USE_CONTAINER) when it is missing on an immutable system,
    where it is installed in a container instead."""
    if WINDOWS:
        check_system_windows()
        return
    if MACOS:
        check_system_macos()
        return
    distro = detect_distro()
    immutable = immutable_system()
    column = {"debian": 3, "fedora": 4, "arch": 5}.get(distro)
    missing_req, missing_opt = [], []
    for dep in DEPENDENCIES:
        if not dep[2]():
            (missing_req if dep[1] else missing_opt).append(dep)
    for dep in missing_opt:
        warn(f"Not found: {dep[0]}. The game runs without it.")
    warn_no_vulkan_driver(distro)
    if not missing_req:
        ok("Everything needed to build the game is installed.")
    else:
        for dep in missing_req:
            print(color("1;31", f"  Missing: {dep[0]}"))
    wanted = missing_req + missing_opt
    if not wanted:
        return
    if immutable is not None:
        if not missing_req:  # (only optional ones: the game builds without them, as it is)
            print(f"\n  ({immutable} is an immutable system: to have them, build the game in a container, docs/setup.md.)")
            return
        explain_container(immutable, iso)
        if LAUNCHER:
            print(f"@container {CONTAINER_NAME} {CONTAINER_IMAGE}", flush=True)
        sys.exit(EXIT_USE_CONTAINER)
    if column is None:
        print(f"\n  Install them with your distribution's package manager, then run {SETUP_CMD} again.")
    else:
        cmd = f"{INSTALL[distro]} " + " ".join(dep[column] for dep in wanted)
        print(f"\n  To install {'them' if missing_req else 'it'} on {DISTRO_NAME[distro]}:\n    {color('1', cmd)}")
        if missing_req and ask("Run this command now (it asks for your password)?", False):
            if subprocess.run(cmd, shell=True).returncode == 0:
                missing_req = [d for d in missing_req if not d[2]()]
                if not missing_req:
                    ok("Installed.")
                    return
            fail(f"Something is still missing. Install it and run {SETUP_CMD} again.")
    if missing_req:
        print(f"\n  Then run {SETUP_CMD} again.")
        sys.exit(1)


# --- 2. The disc image --------------------------------------------------------------------------

def looks_like_ps2_disc(path):
    """A quick look before the build (the full check is `rac1-native --setup --check-iso`):
    an ISO 9660 image with a PS2 boot executable ("XXXX_NNN.NN") in its root. Returns its name, or None."""
    try:
        with open(path, "rb") as f:
            f.seek(16 * SECTOR)
            pvd = f.read(SECTOR)
            if len(pvd) < SECTOR or pvd[1:6] != b"CD001":
                return None
            lba, size = struct.unpack_from("<I", pvd, 158)[0], struct.unpack_from("<I", pvd, 166)[0]
            f.seek(lba * SECTOR)
            data = f.read(min(size, 64 * SECTOR))
    except OSError:
        return None
    off = 0
    while off < len(data):
        ln = data[off]
        if ln == 0:
            off = (off // SECTOR + 1) * SECTOR
            continue
        name = data[off + 33:off + 33 + data[off + 32]].split(b";")[0].decode(errors="replace")
        if len(name) == 11 and name[4] == "_" and name[8] == ".":
            return name
        off += ln
    return None


# Ratchet & Clank's releases: the boot executable, its sha1 (both PAL discs boot SCES_509.16; the Japanese disc and the
# PAL disc 2.00, the "Platinum" one, are a later build, 1.02, with the core moved: each region table names its build's
# sha1, data/regions/SCES-50916-2.00.txt the Platinum's), the serial, the region, SYSTEM.CNF's
# VER, a good dump's size, whether it is supported as the game's disc, and what it gives as a data disc (--data-iso) to
# the game's disc: "voice-ja", the Japanese voices; "texts", the corrected texts (the European texts as the later discs
# carry them, fixed; main menu > Options > Advanced > Corrected Texts), only beside the North American disc, the one whose
# texts they correct (gives_beside). KNOWN_DISCS in src/setup/iso_extract.cpp is the same table (the full
# check, after the build); this copy lets the setup stop before the build when the disc is the wrong one, and tells the
# data discs apart. Add a release to both.
class Release:
    def __init__(self, boot, sha1, serial, region, version, good_size, supported, gives):
        self.boot, self.sha1, self.serial, self.region, self.version = boot, sha1, serial, region, version
        self.good_size, self.supported, self.gives = good_size, supported, gives

    @property
    def name(self):
        return f"{self.region} {self.serial} version {self.version}"


KNOWN_DISCS = [
    Release("SCUS_971.99", "72fd1de379dafd8f243dceeb3be50980f3fd3cd5", "SCUS-97199", "NTSC-U", "1.00", 4214095872, True, ()),
    Release("SCES_509.16", "553a7f6c2c7a004d384d77b7139accbc52242149", "SCES-50916", "PAL", "1.00", 4213997568, True,
            ("texts",)),
    Release("SCES_509.16", "79956931bd62fafd8d20fa2eae796dbaf2e15e83", "SCES-50916", "PAL", "2.00", 4214784000, True,
            ("texts",)),
    Release("SCPS_150.37", "0df83877d53e19d69ec82038e2aaa227f643178f", "SCPS-15037", "NTSC-J", "1.02", 1807187968, False,
            ("voice-ja", "texts")),
]
GIVES = {"voice-ja": "the Japanese voices", "texts": "the corrected texts"}


def gives_beside(rel, base_rel):
    """What the release `rel` gives as a data disc beside the game's disc `base_rel` (None: not known): the corrected
    texts only beside the North American disc (a PAL disc carries them already)."""
    return tuple(g for g in rel.gives if g != "texts" or base_rel is None or base_rel.region == "NTSC-U")


def texts_only(gives):
    """A data disc that gives the corrected texts alone: only its levels' gameplay files are extracted (about 11 MB)."""
    return tuple(gives) == ("texts",)


def extract_texts_only(iso, out, progress):
    """tools/disc_extract.py's extraction cut down to the levels' PAL gameplay files (levels/levelNN/gameplay_pal.bin,
    where the game's texts are; the NTSC ones hold the same texts): layout.txt lists them alone, and the disc layer reads
    every other sector of that disc as zero. (Done here, around disc_extract's plan, so that disc_extract.py itself, whose
    sources make the fingerprint of every extracted disc, stays as it is.)"""
    whole = disc_extract.plan_disc

    def plan(img):
        p = whole(img)
        return disc_extract.Plan(p.image_size, [x for x in p.pieces
                                                if x[3].startswith("levels/") and x[3].endswith("/gameplay_pal.bin")])

    disc_extract.plan_disc = plan
    try:
        return disc_extract.extract(iso, out, progress)
    finally:
        disc_extract.plan_disc = whole


def release_by_boot(boot):
    """The release the game's disc is by its boot executable alone (the first supported one: both PAL discs boot
    SCES_509.16, and are told apart by identify_disc)."""
    return next((r for r in KNOWN_DISCS if r.boot == boot and r.supported), None) or \
        next((r for r in KNOWN_DISCS if r.boot == boot), None)


def system_cnf_version(iso):
    """SYSTEM.CNF's VER ("1.00"), or ""."""
    found = iso_root_file(iso, "SYSTEM.CNF")
    if found is None or found[1] > 4096:
        return ""
    with open(iso, "rb") as f:
        f.seek(found[0])
        m = re.search(rb"VER\s*=\s*([0-9.]+)", f.read(found[1]))
    return m.group(1).decode() if m else ""


def identify_disc(iso):
    """(the release, its boot executable, its VER, how sure): the release by its boot executable's sha1 ("exact"), else
    by the boot executable and VER ("version": a known release whose executable is not a good dump's), else None."""
    boot = looks_like_ps2_disc(iso)
    if boot is None:
        return None, None, "", ""
    version = system_cnf_version(iso)
    found = iso_root_file(iso, boot)
    sha1 = ""
    if found is not None and found[0] + found[1] <= iso.stat().st_size:
        with open(iso, "rb") as f:
            f.seek(found[0])
            sha1 = hashlib.sha1(f.read(found[1])).hexdigest()
    for r in KNOWN_DISCS:
        if r.boot == boot and r.sha1 == sha1:
            return r, boot, version, "exact"
    for r in KNOWN_DISCS:
        if r.boot == boot and r.version == version:
            return r, boot, version, "version"
    return None, boot, version, ""


def known_iso():
    """The game's disc image: RAC1_ISO, else the one the auto-pick chooses among the images found (pick_discs), or None."""
    return pick_discs().game_path


def find_iso(arg):
    if arg:
        return Path(arg).expanduser().resolve()
    iso = known_iso()
    if iso is not None:
        return iso
    if not sys.stdin.isatty():
        fail(f"No disc image found. Put your Ratchet & Clank disc image (NTSC-U SCUS-97199, or PAL SCES-50916) in "
             f"{shown_path(ISO_DIR)}{os.sep}, or run {SETUP_CMD} --iso <path-to-your-iso>")
    print("  Where is your Ratchet & Clank disc image (NTSC-U SCUS-97199, or PAL SCES-50916)?")
    while True:
        try:
            val = input("  Path to the .iso file: ").strip().strip("'\"")
        except (EOFError, KeyboardInterrupt):  # (no one there after all: Windows takes NUL for a terminal)
            print()
            fail(f"No disc image given. Run {SETUP_CMD} --iso <path-to-your-iso>")
        if val:
            p = Path(val).expanduser().resolve()
            if p.is_file():
                return p
            print(f"  File not found: {p}")


# --- 2a. Which disc images: picked from those found ---------------------------------------------
# Without --iso, the setup looks at every disc image it can find (disc_candidates: the .iso files in assets/iso/, its own
# links there among them, the paths in assets/iso/disc-path.txt and assets/iso/more-discs.txt, the data discs' images
# it recorded), tells each apart (identify_disc: the boot executable and its sha1), and picks (pick_discs):
# - the game's disc: the one already set up when it is still there (an image added later does not make the setup
#   extract and generate everything again from another disc), else the North American disc, else the PAL disc 1.00;
# - the data discs: those that give something the game's disc lacks (today the Japanese disc: its voices), unless the
#   player removed that release (--remove-data-disc, --no-data-discs: "data_discs_removed" in setup-state.json);
# - every other image is not used, with why (a pre-release build, a PAL disc beside the game's disc, a second image of a
#   release...). Explicit options win: --iso (or RAC1_ISO) is the game's disc, --data-iso a data disc.
# `tools/setup.py --discs` prints the choice for the launcher, one image a line.

ISO_DIR = ASSETS_DIR / "iso"
# more images, wherever they are, one path a line (UTF-8; "#" starts a comment): what the launcher's "Add a disc image"
# writes, so nothing is copied or linked. A data disc listed there is taken even when it was removed before (added
# again); the launcher's removal takes its line out.
MORE_DISCS_FILE = ISO_DIR / "more-discs.txt"
# the development discs, which boot a placeholder executable (SCPS_000.00), by its sha1: never the game's disc nor a
# data disc (their files are not laid out as a release's), named in the setup's note only
PRE_RELEASES = {
    "fe344b335aa197d630484fc28ed98d97b842bc48": "the June 2002 prototype",
    "61eeb96769ebef3b0e4044534f7915eb1df85ea6": "the August 2002 beta",
}
DEV_BOOT = "SCPS_000.00"


class FoundDisc:
    """An image the setup found, what it is, and what the pick made of it: role "game", "data" or "unused", and why."""
    def __init__(self, path, origin):
        self.path, self.origin = path, origin
        self.rel, self.boot, self.version, self.how, self.sha1 = None, None, "", "", ""
        self.size = 0
        self.role, self.why = "unused", ""

    @property
    def what(self):
        if self.rel is not None:
            return f"{self.rel.region} {self.rel.serial} version {self.rel.version}"
        if self.sha1 in PRE_RELEASES:
            return f"Ratchet & Clank, {PRE_RELEASES[self.sha1]}"
        if self.boot == DEV_BOOT:
            return f"a development disc ({DEV_BOOT})"
        if self.boot is None:
            return "not a PS2 disc image"
        if release_by_boot(self.boot) is not None:
            return f"Ratchet & Clank, an unknown release ({self.boot}, version {self.version or '?'})"
        return f"another game ({self.boot})"

    @property
    def key(self):  # (the release, as data_discs_removed records it)
        return f"{self.rel.serial} {self.rel.version}" if self.rel is not None else ""


class DiscPick:
    def __init__(self):
        self.found = []        # every image found, in the order looked at
        self.game = None       # the FoundDisc that is the game's disc, or None
        self.explicit = ""     # "--iso" or "RAC1_ISO" when the game's disc was given
        self.kept = []         # the data discs in setup-state.json whose image is not found (their files are kept)

    @property
    def game_path(self):
        return self.game.path if self.game is not None else None

    @property
    def data(self):
        return [d for d in self.found if d.role == "data"]


def shown_path(path):
    """A path as the setup prints it: relative to the repository when it is inside it."""
    try:
        return str(Path(path).relative_to(ROOT))
    except ValueError:
        return str(path)


def read_path_list(path):
    """The paths a text file lists, one a line ("#" comments), or []."""
    try:
        lines = path.read_text(encoding="utf-8").splitlines()
    except (OSError, ValueError):
        return []
    return [ln.strip().strip('"') for ln in lines if ln.strip() and not ln.strip().startswith("#")]


def file_id(path):
    """What tells one file from another: its device and inode (a link, a hard link and the file are one), else its path."""
    try:
        st = os.stat(path)
        if st.st_ino:
            return st.st_dev, st.st_ino
    except (OSError, ValueError):
        pass
    return os.path.normcase(os.path.realpath(path))


def disc_candidates():
    """(path, where it was found) for every disc image the setup looks at, each image once (links and the same file under
    two names are one)."""
    out, seen = [], set()

    def add(path, origin):
        try:
            p = Path(path).expanduser()
            if not p.is_absolute():
                p = ROOT / p
            if not p.is_file():
                return
            real = file_id(p)
        except (OSError, ValueError):
            return
        if real not in seen:
            seen.add(real)
            out.append((p if p.is_absolute() else p.resolve(), origin))

    if ISO_DIR.is_dir():
        # (the setup's own links first, then the player's files by name: a second image of a release is the one noted)
        names = sorted((e for e in ISO_DIR.iterdir() if e.suffix.lower() == ".iso"),
                       key=lambda e: (e not in GAME_ISOS.values(), e.name.lower()))
        for e in names:
            add(e, "folder")
    for p in read_path_list(GAME_ISO_PATH_FILE)[:1]:
        add(p, "disc-path.txt")
    for p in read_path_list(MORE_DISCS_FILE):
        add(p, "more-discs.txt")
    for d in load_state().get("data_discs", []):
        if d.get("iso"):
            add(d["iso"], "data disc")
    return out


def identify_found(path, origin):
    d = FoundDisc(path, origin)
    try:
        d.size = path.stat().st_size
        d.rel, d.boot, d.version, d.how = identify_disc(path)
        if d.boot is not None and (d.rel is None or d.how != "exact"):
            found = iso_root_file(path, d.boot)
            if found is not None and found[0] + found[1] <= d.size and found[1] <= 64 << 20:
                with open(path, "rb") as f:
                    f.seek(found[0])
                    d.sha1 = hashlib.sha1(f.read(found[1])).hexdigest()
    except (OSError, struct.error):
        d.rel, d.boot = None, None
    return d


def not_usable_why(d):
    """Why an image cannot be the game's disc nor a data disc whatever the other images are, or ""."""
    if d.boot is None:
        return "not a PS2 disc image (a plain .iso dump is needed, not .chd, .cso, .bin/.cue...)"
    if d.sha1 in PRE_RELEASES or d.boot == DEV_BOOT:
        return "a pre-release build, which the setup cannot use"
    if d.rel is None:
        return ("not a release the setup knows" if release_by_boot(d.boot) is not None
                else "another game, not Ratchet & Clank")
    if d.how != "exact":
        return ("its boot executable is not a good dump's (a modified disc?): give it with --iso or --data-iso to use it "
                "anyway")
    if d.size < d.rel.good_size:
        return f"smaller than a good dump ({d.size} bytes, not {d.rel.good_size}): incomplete"
    return ""


def pick_discs(iso_arg=None, given_data=(), state=None, no_data=False):
    """The disc images found and what each one is for (DiscPick). iso_arg: --iso; given_data: the --data-iso images;
    no_data: --no-data-discs (none taken as a data disc but those given)."""
    state = load_state() if state is None else state
    pick = DiscPick()
    explicit = iso_arg or os.environ.get("RAC1_ISO")
    cands = disc_candidates()
    reals = {file_id(c[0]) for c in cands}
    for g in given_data:
        gp = Path(g).expanduser().resolve()
        if gp.is_file() and file_id(gp) not in reals:
            cands.append((gp, "--data-iso"))
    given_data = {file_id(g) for g in given_data}
    if explicit:
        ep = Path(explicit).expanduser().resolve()
        real = file_id(ep)
        cands = [(ep, "--iso" if iso_arg else "RAC1_ISO")] + \
            [c for c in cands if file_id(c[0]) != real]
    pick.found = [identify_found(p, o) for p, o in cands]

    # the game's disc
    if explicit:
        pick.game, pick.explicit = pick.found[0], ("--iso" if iso_arg else "RAC1_ISO")
        pick.game.role, pick.game.why = "game", f"given with {pick.explicit}"
    else:
        bases = [d for d in pick.found if d.rel is not None and d.rel.supported and not not_usable_why(d)]
        current = state.get("disc_image", "")
        kept = [d for d in bases if current and f"{d.boot}:{d.size}" == current]
        if kept:
            pick.game, why = kept[0], "the disc already set up"
        else:
            order = [r for r in KNOWN_DISCS if r.supported]  # (the North American disc first, then the PAL one)
            bases.sort(key=lambda d: order.index(d.rel))
            pick.game, why = (bases[0], "") if bases else (None, "")
        if pick.game is not None:
            pick.game.role, pick.game.why = "game", why
    base_rel = pick.game.rel if pick.game is not None else None
    if base_rel is None and state.get("disc_image"):  # (the image gone since: the release that was set up)
        boot = state["disc_image"].split(":")[0]
        base_rel = next((r for r in KNOWN_DISCS if r.boot == boot and r.supported), None)

    # the others: data discs, or not used and why
    removed = set(state.get("data_discs_removed", []))
    listed = {file_id(ROOT / Path(m).expanduser()) for m in read_path_list(MORE_DISCS_FILE)}  # (added again after a removal)
    taken = {}  # release -> the image used for it
    if pick.game is not None and pick.game.rel is not None:
        taken[pick.game.key] = pick.game
    for d in pick.found:
        if d is pick.game:
            continue
        real = file_id(d.path)
        why = not_usable_why(d)
        if why and real in given_data and d.rel is not None:
            why = ""  # (--data-iso: check_data_disc says what is wrong, or takes it)
        if why:
            d.why = why
        elif d.key in taken:
            d.why = f"the same release as {shown_path(taken[d.key].path)}: one image of a release is enough"
        elif base_rel is not None and d.rel.boot == base_rel.boot and d.rel.supported:
            d.why = "the same release as the game's disc"
        elif not gives_beside(d.rel, base_rel):
            d.why = "as a data disc it gives nothing the game's disc lacks: the same voices and texts"
            if not d.rel.supported:
                d.why = "not a game's disc yet, being a later build; " + d.why
        elif (no_data or d.key in removed and real not in listed) and real not in given_data:
            d.why = "removed as a data disc: give it with --data-iso to use it again"
        elif base_rel is None:
            d.why = ("not a game's disc yet; it can be a data disc beside the North American or PAL disc ("
                     + ", ".join(GIVES[g] for g in d.rel.gives) + ")")
        else:
            d.role, d.why = "data", ", ".join(GIVES[g] for g in gives_beside(d.rel, base_rel))
            if real in given_data:
                d.why += ", given with --data-iso"
        if d.rel is not None and d.key not in taken and (d.role == "data" or not why):
            taken[d.key] = d
    seen = {d.key for d in pick.found if d.rel is not None}
    pick.kept = [] if no_data else [k for k in state.get("data_discs", [])
                                    if k.get("dir") and f"{k['serial']} {k['version']}" not in seen]
    return pick


def print_pick(pick):
    """The images found and what each one is for: one line each."""
    if not pick.found:
        return
    print(f"  Disc images found ({shown_path(ISO_DIR)}{os.sep} and the ones the setup knows):")
    label = {"game": "game disc", "data": "data disc", "unused": "not used"}
    for d in pick.found:
        print(f"    {label[d.role]:<10} {shown_path(d.path)}: {d.what}" + (f" ({d.why})" if d.why else ""))
    for k in pick.kept:
        print(f"    {'data disc':<10} {k['region']} {k['serial']} version {k['version']}: its image is not found, its files "
              f"in {k['dir']}{os.sep} are kept")


def print_discs_for_launcher(iso_arg):
    """`--discs`: the choice, one image a line, tab-separated: role (game, data, unused), path, what it is, why."""
    pick = pick_discs(iso_arg)
    for d in pick.found:
        print("\t".join((d.role, str(d.path), d.what, d.why)))
    for k in pick.kept:
        print("\t".join(("data", k.get("iso", ""), f"{k['region']} {k['serial']} version {k['version']}",
                         f"its image is not found; its files in {k['dir']} are kept")))


def no_game_disc(pick):
    """The setup stops: images were found, none can be the game's disc."""
    lines = "".join(f"\n           {shown_path(d.path)}: {d.what} ({d.why})" for d in pick.found)
    fail("None of the disc images found can be the game's disc:" + lines +
         "\n         The game's disc is the North American one (SCUS-97199) or the European PAL one (SCES-50916 version "
         f"1.00): put it in {shown_path(ISO_DIR)}{os.sep}, or give it with --iso <path>.")


def disc_fingerprint(iso):
    st = iso.stat()
    return f"{looks_like_ps2_disc(iso)}:{st.st_size}"


def disc_boot(iso):
    """The disc's boot executable's name ("SCUS_971.99"): read from the image, or, when the image is gone (the game
    does not need it once its files are extracted), from the record of the disc that was extracted."""
    if iso is not None and Path(iso).is_file():
        return looks_like_ps2_disc(iso)
    return load_state().get("disc_image", "").split(":")[0] or None


def recorded_release():
    """The release of the disc that was extracted, from its record ("<boot executable>:<image size>"), for when its image
    is gone: both PAL discs boot SCES_509.16, and a good dump's size tells them apart. None when nothing is recorded."""
    boot, _, size = load_state().get("disc_image", "").partition(":")
    return next((r for r in KNOWN_DISCS if r.boot == boot and str(r.good_size) == size), None) or release_by_boot(boot)


def iso_root_file(path, name):
    """(start, size) in bytes of a file in the disc image's root directory, or None."""
    with open(path, "rb") as f:
        f.seek(16 * SECTOR)
        pvd = f.read(SECTOR)
        lba, size = struct.unpack_from("<I", pvd, 158)[0], struct.unpack_from("<I", pvd, 166)[0]
        f.seek(lba * SECTOR)
        data = f.read(size)
    off = 0
    while off < len(data):
        ln = data[off]
        if ln == 0:  # (records do not cross sector boundaries)
            off = (off // SECTOR + 1) * SECTOR
            continue
        rec = data[off:off + ln]
        if rec[33:33 + rec[32]].split(b";")[0].decode(errors="replace") == name:
            return struct.unpack_from("<I", rec, 2)[0] * SECTOR, struct.unpack_from("<I", rec, 10)[0]
        off += ln
    return None


# --- 2b. The disc's files -----------------------------------------------------------------------
# The game reads its disc while it runs: the files tools/disc_extract.py cuts the image into, in assets/disc/ (every byte
# of the image, in the files its tables name). Extracted once, again when the disc or the extractor changes.

def disc_step_fingerprint(disc):
    return f"{disc}:{sources_fingerprint(DISC_STEP[2])}"


def extract_disc(iso, forced):
    state = load_state()
    disc = disc_fingerprint(iso)
    fingerprint = disc_step_fingerprint(disc)
    current = "disc" not in forced and state.get("disc") == fingerprint
    missing = disc_extract.layout_missing(DISC_DIR) if current else None
    if current and missing is None:
        ok("The disc's files: up to date")
        return
    if missing:
        warn(f"{missing}: extracting the disc again")
    for key in ("disc", "disc_image", "disc_check"):
        state.pop(key, None)
    save_state(state)
    print(f"  Extracting your disc into {shown_path(DISC_DIR)}{os.sep} (about 4 GB; the old files there first removed)...",
          flush=True)
    t = time.time()
    shown = [-1]

    def show(done, total):
        progress(done, total)
        pct = done * 100 // total
        if sys.stdout.isatty() and not LAUNCHER and pct != shown[0]:
            shown[0] = pct
            print(f"\r  {pct:3d}% (written, then read back and checked)", end="", flush=True)

    try:
        plan = disc_extract.extract(iso, DISC_DIR, show)
    except (disc_extract.DiscError, OSError) as e:
        if sys.stdout.isatty() and not LAUNCHER:
            print()
        if is_disk_full(e):
            fail_disk_full(DISC_DIR, "extracting the disc", SPACE_DISC + SPACE_MARGIN)
        fail(f"Extracting the disc failed: {e}")
    if sys.stdout.isatty() and not LAUNCHER:
        print("\r" + " " * 48 + "\r", end="")
    ok(f"Extracted {len(plan.files)} files ({plan.total / 2**30:.2f} GB) into {shown_path(DISC_DIR)}{os.sep} "
       f"in {time.time() - t:.0f} s, each checked against the image")
    state["disc"] = fingerprint
    state["disc_image"] = disc
    save_state(state)


# --- 3. The generated code ----------------------------------------------------------------------
# Part of the game's code is generated from the game's own MIPS and VU code on the disc, by tools/codegen/
# (docs/architecture.md, "The generated code"). It needs the boot executable and the overlay address maps, and
# comes before the build: the build compiles it from assets/generated/src/.

def sources_files(patterns):
    return sorted({p for pat in patterns for p in ROOT.glob(pat) if p.is_file() and "__pycache__" not in p.parts})


def code_sources_fingerprint():
    return sources_fingerprint(CODE_SOURCES)


def boot_elf(iso):
    """Where the disc's boot executable goes: assets/dumps/SCUS_971.99, or SCES_509.16 for the PAL disc."""
    return DUMPS / disc_boot(iso)


def region_table(iso):
    """The region table of another region's disc (data/regions/<serial>.txt, <serial>-<version>.txt for a later version
    of the same serial: SCES-50916-2.00.txt), None for the NTSC-U disc."""
    if iso is not None and Path(iso).is_file():
        rel = identify_disc(iso)[0] or release_by_boot(disc_boot(iso))
    else:
        rel = recorded_release()
    if rel is None:
        fail(f"The disc the game was set up with is not known any more: run {SETUP_CMD} --iso <path-to-your-iso>.")
    serial, region = rel.serial, rel.region
    if region == "NTSC-U":
        return None
    table = REGIONS / (f"{serial}.txt" if rel.version == "1.00" else f"{serial}-{rel.version}.txt")
    if not table.is_file():
        fail(f"{table.relative_to(ROOT)} is missing: the {region} disc needs it (it is part of the repository).")
    return table


def extract_elf(iso):
    """The boot executable (SCUS_971.99, or the PAL disc's SCES_509.16), copied from the disc's root directory: the
    generators read the VU programs and the boot module from it, and the game reads it while it runs."""
    elf = boot_elf(iso)
    found = iso_root_file(iso, elf.name)
    if found is None:
        fail(f"{elf.name} is not on the disc image: it is damaged, or another disc.")
    start, size = found
    if start + size > iso.stat().st_size:
        fail("The disc image is damaged or incomplete (it ends before the boot executable does). Dump the disc again.")
    with open(iso, "rb") as f:
        f.seek(start)
        data = f.read(size)
    elf.parent.mkdir(parents=True, exist_ok=True)
    tmp = elf.with_name(elf.name + ".part")
    tmp.write_bytes(data)
    tmp.replace(elf)


def run_quiet(cmd, what):
    r = subprocess.run([str(c) for c in cmd], cwd=ROOT, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE, text=True)
    if r.returncode:
        print(r.stderr[-3000:])
        fail_if_disk_full(ASSETS_DIR, what[0].lower() + what[1:], r.stderr)
        fail(f"{what} failed (see above). Run {SETUP_CMD} again to retry.")


def overlay_maps(iso):
    """Each level's code matched against Veldin's (level 0's), and the boot module's (tools/overlay_match/). On another
    region's disc, through the region table: the game's maps (region_maps.py apply: NTSC-U Veldin -> the disc's levels, and
    the table's runs) and the generators' (region_view.py maps: NTSC-U Veldin -> NTSC-U levels, on the code rebuilt at
    NTSC-U's addresses, in overlay_map/codegen/)."""
    OVERLAY_MAPS.mkdir(parents=True, exist_ok=True)
    tools = ROOT / "tools/overlay_match"
    table = region_table(iso)
    if table is not None:
        print("   the game's", end="", flush=True)
        run_quiet([sys.executable, tools / "region_maps.py", "apply", "--iso", iso, "--elf", boot_elf(iso), "--table", table,
                   "-o", OVERLAY_MAPS], "Making the overlay maps from the region table")
        print(", the code generators'", flush=True)
        run_quiet([sys.executable, tools / "region_view.py", "maps", "--iso", iso, "--table", table, "-o",
                   OVERLAY_MAPS / "codegen"], "Making the code generators' overlay maps")
        return
    print("   title", end="", flush=True)
    run_quiet([sys.executable, tools / "front_match.py", "--elf", boot_elf(iso), "--iso", iso, "--out", OVERLAY_MAPS],
              "Matching the boot module's code")
    for lv in range(1, 19):
        print(f" {lv}", end="", flush=True)
        run_quiet([sys.executable, tools / "overlay_match.py", "--iso", iso, "--out", OVERLAY_MAPS, "--levels", str(lv)],
                  f"Matching level {lv}'s code")
    # the extents of the engine's data objects in each level (levelN.ext: the open engine's classification of engine and
    # own data, docs/open-engine.md)
    print(" extents", end="", flush=True)
    run_quiet([sys.executable, tools / "extents.py", "--iso", iso, "--maps", OVERLAY_MAPS], "Measuring the engine's data objects")
    print()


CODE_LOG = BUILD_DIR / "setup-codegen.log"


def generated_files():
    out = subprocess.run([sys.executable, GENERATE_ALL, "--files"], cwd=ROOT, capture_output=True, text=True, check=True).stdout
    return [l.strip() for l in out.splitlines() if l.strip()]


def generate_code(iso, jobs):
    """tools/codegen/generate_all.py into assets/generated/src/ (without the comments that carry each original
    instruction: the same C++), then the list of its files for CMake."""
    GEN_LIST.unlink(missing_ok=True)  # (until it is complete, the build asks for ./setup.sh)
    files = generated_files()
    units = subprocess.run([sys.executable, GENERATE_ALL, "--list"], cwd=ROOT, capture_output=True, text=True,
                           check=True).stdout.count("\n")
    BUILD_DIR.mkdir(exist_ok=True)
    env = dict(os.environ, RAC1_ASSETS=str(ASSETS_DIR), RAC1_ISO=str(iso))
    cmd = [sys.executable, str(GENERATE_ALL), "--out", str(CODE_ROOT), "--no-insn-comments", "--jobs", str(jobs)]
    done = 0
    with open(CODE_LOG, "w", encoding="utf-8", errors="replace") as log:
        log.write("$ " + " ".join(cmd) + "\n")
        proc = subprocess.Popen(cmd, cwd=ROOT, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True,
                                errors="replace")
        for line in proc.stdout:
            log.write(line)
            if re.match(r"\S+:\S+\s+(ok|FAIL)\s", line):
                done = min(done + 1, units)  # (a unit run again prints a second line)
                progress(done, units)
                if USE_COLOR:
                    print(f"\r   {done}/{units}", end="", flush=True)
        rc = proc.wait()
    if USE_COLOR and done:
        print()
    if rc:
        tail = "".join(open(CODE_LOG, errors="replace").readlines()[-30:])
        print(tail)
        fail_if_disk_full(CODE_ROOT, "generating the code", tail)
        fail(f"Generating the code failed (see above; the full output is in {CODE_LOG.relative_to(ROOT)}).")
    missing = [f for f in files if not (CODE_ROOT / f).is_file()]
    if missing:
        fail(f"The code generation left out {len(missing)} file(s), e.g. {missing[0]} (see {CODE_LOG.relative_to(ROOT)}).")
    # files of an earlier generation that the generators no longer make
    keep = {(CODE_ROOT / f).resolve() for f in files}
    for p in GEN_SRC.rglob("*"):
        if p.is_file() and p.suffix in (".cpp", ".h") and p.resolve() not in keep:
            p.unlink()
    rel = [f[len("src/"):] for f in files]
    GEN_LIST.write_text("# Written by ./setup.sh (tools/setup.py) with the generated code: do not edit.\n"
                        f"set(RAC1_CODEGEN_FINGERPRINT \"{code_sources_fingerprint()}\")\n"
                        "set(RAC1_GENERATED_SOURCES\n" + "".join(f"    {f}\n" for f in rel) + ")\n")
    ok(f"Generated {len(files)} source files into {GEN_SRC.relative_to(ROOT)}/")


def code_current():
    """True when the generated code is there and was made from the current sources (what CMake checks), every file
    its list names there too (CMake would stop at the first one missing)."""
    try:
        text = GEN_LIST.read_text()
    except OSError:
        return False
    m = re.search(r'RAC1_CODEGEN_FINGERPRINT "(\w+)"', text)
    return bool(m) and m.group(1) == code_sources_fingerprint() and code_files_missing(text) is None


def code_files_missing(text):
    """The first file generated_sources.cmake lists that is not there, or None."""
    m = re.search(r"set\(RAC1_GENERATED_SOURCES\n(.*?)\)", text, re.S)
    if not m:
        return GEN_LIST
    for line in m.group(1).split():
        if not (GEN_SRC / line).is_file():
            return GEN_SRC / line
    return None


def code_step_fingerprint(name, patterns, disc, state):
    fingerprint = f"{disc}:{sources_fingerprint(patterns)}"
    if name == "code":  # (made from the two steps before it, too)
        fingerprint += ":" + hashlib.sha256((state.get("elf", "") + state.get("overlay", "")).encode()).hexdigest()
    return fingerprint


# What each step leaves, looked at before its record is trusted: a step whose output was deleted since (all of
# assets/generated, or part of it) runs again. Existence (and a non-empty file) only, so that a re-run stays quick.
# The data steps: the file each of the game's exporters writes last in a directory, and skips the directory on when it
# is there (src/setup/mrp_export.cpp, scene_export.cpp), and a class file at least in each level's mobys.
MRP = ASSETS_DIR / "generated/mrp"
MRP_LEVELS = [f"level{lv}" for lv in range(19)] + ["title"]


def first_missing(paths):
    for p in paths:
        try:
            if p.stat().st_size > 0:
                continue
        except OSError:
            pass
        return p
    return None


def step_missing(name, iso):
    """Why a step's output is not all there ("<path> is missing"), or None when it is."""
    if name == "elf":
        files = [boot_elf(iso)]
    elif name == "overlay":
        files = [OVERLAY_MAPS / "front_reloc.txt"] + [OVERLAY_MAPS / f"level{lv}.txt" for lv in range(1, 19)]
        if region_table(iso) is not None:
            files += [OVERLAY_MAPS / f"codegen/level{lv}.txt" for lv in range(1, 19)]
    elif name == "code":
        try:
            text = GEN_LIST.read_text()
        except OSError:
            return f"{GEN_LIST.relative_to(ROOT)} is missing"
        gone = code_files_missing(text)
        if gone is not None:
            return f"{gone.relative_to(ROOT)} is missing"
        return None if code_current() else f"{GEN_LIST.relative_to(ROOT)} is out of date"
    elif name == "moby":
        files = ([MRP / f"moby/{d}/textures.mrpt" for d in MRP_LEVELS] + [MRP / f"moby/armor/{k}.mrpt" for k in range(4)])
        if first_missing(files) is None:
            for d in MRP_LEVELS[:-1]:
                if not any(MRP.joinpath("moby", d).glob("*.mrpm")):
                    return f"{shown_path(MRP / 'moby' / d)} has no models"
    elif name == "world":
        files = [MRP / f"world/{d}/{f}" for d in MRP_LEVELS
                 for f in ("world.mrpw", "textures_tfrag.mrpt", "textures_tie.mrpt", "textures_shrub.mrpt")]
    elif name == "flight":
        files = [MRP / "moby/flight/textures.mrpt", MRP / "world/flight/world.mrpw"]
    else:
        return None
    gone = first_missing(files)
    if gone is None:
        return None
    # the highest directory that is gone, the clearest to read ("assets/generated/mrp/world is missing")
    top = gone
    while not top.parent.exists() and top.parent != ASSETS_DIR:
        top = top.parent
    return f"{shown_path(top)} is missing"


def prepare_code(iso, forced, jobs):
    """The steps before the build, each redone only when the disc or its sources changed (or forced)."""
    state = load_state()
    disc = disc_fingerprint(iso)
    for name, what, patterns in CODE_STEPS:
        fingerprint = code_step_fingerprint(name, patterns, disc, state)
        missing = step_missing(name, iso) if state.get(name) == fingerprint else None
        if name not in forced and state.get(name) == fingerprint and missing is None:
            ok(f"{what[0].upper() + what[1:]}: up to date")
            continue
        if missing and name not in forced:
            warn(f"{missing}: generating {what} again")
        print(f"  {what[0].upper() + what[1:]}...", flush=True)
        state.pop(name, None)
        save_state(state)  # (a step that fails is not left recorded as made: the next setup makes it again; #189)
        if name == "elf":
            extract_elf(iso)
            ok(f"Copied {shown_path(boot_elf(iso))}")
        elif name == "overlay":
            overlay_maps(iso)
            ok(f"Wrote {shown_path(OVERLAY_MAPS)}/")
        else:
            generate_code(iso, jobs)
        state[name] = fingerprint
        save_state(state)


def check_disc_files(iso):
    """Once after each extraction: the game itself reads every sector of the disc through its files and through the
    image, and compares (rac1-native --setup --compare-disc)."""
    state = load_state()
    if state.get("disc_check") == state.get("disc"):
        return
    print("  Checking the disc's files against your disc image (every sector, read the way the game reads them)...",
          flush=True)
    if subprocess.run([str(EXE), "--setup", "--iso", str(iso), "--compare-disc", *setup_args()], cwd=ROOT, env=game_env()).returncode:
        fail(f"The disc's files do not read the same as your disc image. Run {SETUP_CMD} --force disc to extract them again.")
    state["disc_check"] = state.get("disc")
    save_state(state)


# --- 4. The build -------------------------------------------------------------------------------

def available_memory_kb_windows():
    import ctypes

    class MemoryStatus(ctypes.Structure):
        _fields_ = [("dwLength", ctypes.c_uint32), ("dwMemoryLoad", ctypes.c_uint32), ("ullTotalPhys", ctypes.c_uint64),
                    ("ullAvailPhys", ctypes.c_uint64), ("ullTotalPageFile", ctypes.c_uint64),
                    ("ullAvailPageFile", ctypes.c_uint64), ("ullTotalVirtual", ctypes.c_uint64),
                    ("ullAvailVirtual", ctypes.c_uint64), ("ullAvailExtendedVirtual", ctypes.c_uint64)]
    st = MemoryStatus()
    st.dwLength = ctypes.sizeof(MemoryStatus)
    if not ctypes.windll.kernel32.GlobalMemoryStatusEx(ctypes.byref(st)):
        raise OSError("GlobalMemoryStatusEx")
    return st.ullAvailPhys // 1024


def default_jobs():
    """One compile job per core, but no more than one per 2 GB of available memory."""
    jobs = os.cpu_count() or 2
    if WINDOWS:
        try:
            jobs = min(jobs, max(1, available_memory_kb_windows() // (2 * 1024 * 1024)))
        except (OSError, AttributeError):
            pass
        return max(1, jobs)
    try:
        for line in Path("/proc/meminfo").read_text().splitlines():
            if line.startswith("MemAvailable:"):
                jobs = min(jobs, max(1, int(line.split()[1]) // (2 * 1024 * 1024)))
    except (OSError, ValueError):
        pass
    return max(1, jobs)


BUILD_LOG = BUILD_DIR / "setup-build.log"


def log_tail(log, size=64 << 10):
    """The end of a log (where a full disk's error would be)."""
    try:
        with open(log, "rb") as f:
            f.seek(max(0, f.seek(0, os.SEEK_END) - size))
            return f.read().decode(errors="replace")
    except OSError:
        return ""


def run_logged(cmd, log):
    """Runs a build command with its output in `log`, showing only its progress; on failure, the errors."""
    with open(log, "a", encoding="utf-8", errors="replace") as f:
        f.write("$ " + " ".join(cmd) + "\n")
        proc = subprocess.Popen(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, errors="replace")
        shown = ""
        for line in proc.stdout:
            f.write(line)
            m = re.match(r"\[\s*(\d+)%\]", line)
            if not m:  # (Ninja's progress: [done/total]; a build directory configured with Ninja on any system)
                n = re.match(r"\[(\d+)/(\d+)\]", line)
                if n:
                    m = re.match(r"(\d+)", str(int(n.group(1)) * 100 // max(1, int(n.group(2)))))
            if m and m.group(1) != shown:
                shown = m.group(1)
                progress(int(shown), 100)
                if USE_COLOR:
                    print(f"\r  {shown:>3}%", end="", flush=True)
        if USE_COLOR and shown:
            print()
        if proc.wait() == 0:
            return True
    errors = [l.rstrip() for l in open(log, errors="replace") if " error" in l or "Error" in l or "CMake Error" in l]
    print("\n".join("    " + l for l in errors[-25:]))
    print(f"  The full output is in {log.relative_to(ROOT)}.")
    return False


def missing_runtime_hint():
    """On Windows, when the compiler's first test program did not link for a library of the compiler's own runtime
    ("lld: error: unable to find library -lmsvcrt", GitHub issue #140: a file of the C runtime's package missing, while
    the package counts as installed), what to do: setup.cmd installs such a package again (tools/windows/toolchain.ps1
    checks the runtime packages' files)."""
    if not WINDOWS:
        return
    try:
        libs = sorted(set(re.findall(r"unable to find library -l(\S+)", BUILD_LOG.read_text(errors="replace"))))
    except OSError:
        return
    if not libs:
        return
    own = os.environ.get("MSYSTEM", "").upper() in ("CLANG64", "UCRT64")
    names = ", ".join(f"lib{l}.a" for l in libs)
    print(f"  The compiler's own library {names} is missing (a file of MSYS2's C runtime package).")
    if own:
        prefix = "mingw-w64-clang-x86_64" if os.environ.get("MSYSTEM", "").upper() == "CLANG64" else "mingw-w64-ucrt-x86_64"
        print(f"  In your MSYS2 shell, install it again:  pacman -S {prefix}-crt {prefix}-headers")
    else:
        print(f"  Run {SETUP_CMD} again: it installs the packages whose files are missing. If it says they are still")
        print("  missing, an antivirus (Windows Security too) may be removing them: look in its protection history and")
        print("  allow them, or delete the .toolchain folder and run the setup again.")


def windows_compilers():
    """CMake's C and C++ compilers on Windows, by their full paths: clang and clang++ (or gcc and g++), both checked.
    (clang++ alone was checked: with clang.exe missing, removed by an antivirus or left out by an unpacking stopped
    halfway, CMake found the C++ compiler but not the C one; GitHub issue #88)"""
    for c, cxx in (("clang", "clang++"), ("gcc", "g++")):
        c_path, cxx_path = shutil.which(c), shutil.which(cxx)
        if c_path and cxx_path:
            # (with /: a \ in a CMake cache entry can be read as an escape)
            return [f"-DCMAKE_C_COMPILER={Path(c_path).as_posix()}", f"-DCMAKE_CXX_COMPILER={Path(cxx_path).as_posix()}"]
        if cxx_path:
            fail(f"{cxx} is installed but {c} (the C compiler, {c}.exe beside {cxx_path}) is missing.\n"
                 "         An antivirus (Windows Security too) may have removed it, or the tools' unpacking stopped halfway:\n"
                 "         look in the antivirus' protection history and allow the file, then run "
                 f"{SETUP_CMD} again (it installs\n"
                 "         the compiler again). With your own MSYS2, in its CLANG64 shell: "
                 "pacman -S mingw-w64-clang-x86_64-clang")
    fail("No C and C++ compiler found (clang and clang++, or gcc and g++). In MSYS2's CLANG64 shell: "
         "pacman -S mingw-w64-clang-x86_64-clang")


# What CMake made in build/ (the configuration, the objects, the libraries' builds), removed by fresh_build_config(); the
# rest stays: the downloaded libraries' sources (_deps/*-src, *-subbuild), the game itself, the logs, an update's backups
BUILD_PRODUCTS = ("CMakeCache.txt", "CMakeFiles", "Makefile", "build.ninja", ".ninja_deps", ".ninja_log",
                  "cmake_install.cmake", "src", "third_party", "generated_vk")


def cached_compiler():
    """The C++ compiler the build folder was configured with, as CMake recorded it: (path, id, version), or None."""
    try:
        cache = (BUILD_DIR / "CMakeCache.txt").read_text(errors="replace")
    except OSError:
        return None
    m = re.search(r"^CMAKE_CXX_COMPILER:\w+=(.*)$", cache, re.M)
    if not m:
        return None
    ident = version = ""
    for f in sorted((BUILD_DIR / "CMakeFiles").glob("*/CMakeCXXCompiler.cmake")):
        text = f.read_text(errors="replace")
        i = re.search(r'^set\(CMAKE_CXX_COMPILER_ID "([^"]*)"\)', text, re.M)
        v = re.search(r'^set\(CMAKE_CXX_COMPILER_VERSION "([^"]*)"\)', text, re.M)
        if i and v:
            ident, version = i.group(1), v.group(1)
    return m.group(1).strip(), ident, version


def compiler_change():
    """Why the build folder's configuration no longer fits this system's compiler (a system update replaced it: GCC 15
    by GCC 16, say), or None. CMake detects the compiler only when it configures a new folder, and keeps using what it
    found then (GitHub issue #114)."""
    found = cached_compiler()
    if found is None:
        return None
    path, ident, version = found
    if not path or not version:
        return None
    if not Path(path).is_file() and shutil.which(path) is None:
        return f"the compiler it was configured with, {path}, is not there any more"
    flag = "-dumpfullversion" if ident == "GNU" else "-dumpversion"
    try:
        now = subprocess.run([path, flag], capture_output=True, text=True, timeout=30).stdout.strip()
    except (OSError, subprocess.SubprocessError):
        return None
    if not re.fullmatch(r"\d+(\.\d+)*", now) or now == version:
        return None
    # (clang's -dumpversion may give fewer parts than CMake recorded: compare only what both have)
    a, b = now.split("."), version.split(".")
    n = min(len(a), len(b))
    if a[:n] == b[:n]:
        return None
    return f"the compiler changed ({ident} {version} then, {now} now)"


def build_folder_moved():
    """The folder build/ was configured in, when it is not this one (the game's folder moved, renamed or copied), or None.
    CMake writes whole paths: it refuses a moved folder, and in a copied one it would build the first folder's sources."""
    try:
        cache = (BUILD_DIR / "CMakeCache.txt").read_text(encoding="utf-8", errors="replace")
    except OSError:
        return None
    for key, now in (("CMAKE_CACHEFILE_DIR", BUILD_DIR), ("CMAKE_HOME_DIRECTORY", ROOT)):
        m = re.search(rf"^{key}:\w+=(.*)$", cache, re.M)
        if not m:
            continue
        try:
            same = os.path.samefile(m.group(1).strip(), now)  # (another way to the same folder, a link, is not a move)
        except OSError:
            same = False
        if not same:
            return m.group(1).strip()
    return None


def vulkan_reconfigure():
    """True when the build folder's configuration has no Vulkan shaders the setup can now have: RAC1_VULKAN not REQUIRED
    (a folder configured before it, or by hand) or no compiler found then while one is installed now. Not on macOS."""
    if MACOS:
        return False
    try:
        cache = (BUILD_DIR / "CMakeCache.txt").read_text(errors="replace")
    except OSError:
        return False
    required = re.search(r"^RAC1_VULKAN:\w+=REQUIRED$", cache, re.M) is not None
    glslc = re.search(r"^RAC1_GLSLC:\w+=(.*)$", cache, re.M)
    missing = glslc is None or not glslc.group(1) or glslc.group(1).endswith("NOTFOUND")
    return not required or (missing and glslc_ok())


def fresh_build_config():
    """build/ without what CMake made (BUILD_PRODUCTS, _deps/*-build): the next build configures and compiles afresh,
    as in a new folder, without downloading the libraries again. Returns the game's own on / off options the cache had
    (RAC1_NATIVE_ARCH and the other RAC1_* ones), as -D arguments for the new configuration; the paths CMake found
    (glslc...) are looked for again."""
    kept = []
    try:
        cache = (BUILD_DIR / "CMakeCache.txt").read_text(errors="replace")
        kept = [f"-D{m.group(1)}:{m.group(2)}={m.group(3)}"
                for m in re.finditer(r"^(RAC1_\w+):(BOOL)=(.*)$", cache, re.M)]
    except OSError:
        pass
    for name in BUILD_PRODUCTS:
        p = BUILD_DIR / name
        if p.is_dir():
            shutil.rmtree(p, ignore_errors=True)
        elif p.exists():
            p.unlink(missing_ok=True)
    for p in BUILD_DIR.glob("*.a"):
        p.unlink(missing_ok=True)
    for p in (BUILD_DIR / "_deps").glob("*-build"):
        shutil.rmtree(p, ignore_errors=True)
    return kept


def build(jobs, native_arch=None, retry=True, kept=()):
    BUILD_DIR.mkdir(exist_ok=True)
    BUILD_LOG.write_text("")
    change = compiler_change()
    if change:
        print(f"  The build folder was configured for another compiler: {change}. Configuring it afresh...", flush=True)
        kept = fresh_build_config()
    moved = build_folder_moved()
    if moved:
        print(f"  The build folder was configured in another place ({moved}). Configuring it afresh...", flush=True)
        kept = fresh_build_config()
        for p in (BUILD_DIR / "_deps").glob("*-subbuild"):  # (they hold the old paths too; what they downloaded stays)
            (p / "CMakeCache.txt").unlink(missing_ok=True)
            shutil.rmtree(p / "CMakeFiles", ignore_errors=True)
    configured = (BUILD_DIR / "CMakeCache.txt").exists()
    # --native-arch on / off: the game compiled for this machine's CPU or not (CMakeLists.txt RAC1_NATIVE_ARCH), kept in the
    # build's CMake cache for the next builds (a change rebuilds everything)
    arch = [] if native_arch is None else [f"-DRAC1_NATIVE_ARCH={'ON' if native_arch == 'on' else 'OFF'}"]
    # the Vulkan renderer's shaders required (CMakeLists.txt RAC1_VULKAN; macOS has Metal's own): a build without them would
    # start with OpenGL only, and say so only in a log line
    vulkan = [] if MACOS else ["-DRAC1_VULKAN=REQUIRED"]
    if not (BUILD_DIR / "CMakeCache.txt").exists() or not any((BUILD_DIR / f).exists() for f in ("Makefile", "build.ninja")):
        print("  Configuring (this downloads a few libraries the first time)...", flush=True)
        cmd = ["cmake", "-S", str(ROOT), "-B", str(BUILD_DIR), "-DCMAKE_BUILD_TYPE=RelWithDebInfo"] + list(kept) + arch + vulkan
        if WINDOWS:  # (Ninja and clang, not Visual Studio's generator and compiler: docs/platforms.md)
            cmd += ["-G", "Ninja"] + windows_compilers()
        if not run_logged(cmd, BUILD_LOG):
            fail_if_disk_full(BUILD_DIR, "configuring the build", log_tail(BUILD_LOG))
            missing_runtime_hint()
            fail(f"CMake could not configure the build (see above). If a library is missing, install it and run {SETUP_CMD} again.")
    elif arch or vulkan_reconfigure():
        # (--native-arch; or a build configured without the Vulkan shaders - no glslc then, or before RAC1_VULKAN - made
        # again now: CMake looks for a compiler it did not find only when it configures, -U drops the old NOTFOUND)
        if arch:
            target = "this machine's CPU" if native_arch == "on" else "any x86-64 CPU"
            print(f"  Compiling for {target} (--native-arch {native_arch})...", flush=True)
        else:
            print("  Configuring the build again for the Vulkan renderer's shaders...", flush=True)
        if not run_logged(["cmake", "-S", str(ROOT), "-B", str(BUILD_DIR), "-URAC1_GLSLC"] + arch + vulkan, BUILD_LOG):
            fail(f"CMake could not configure the build (see above).")
    print(f"  Compiling with {jobs} parallel jobs (the first build takes several minutes)...", flush=True)
    if not run_logged(["cmake", "--build", str(BUILD_DIR), "-j", str(jobs)], BUILD_LOG):
        # (a full disk first: building again from a fresh configuration would not help, and needs more space; #189)
        fail_if_disk_full(BUILD_DIR, "the build", log_tail(BUILD_LOG))
        if retry and configured:
            # (a build folder kept from an earlier version or system can fail where a new one builds: files the sources
            # no longer have, a cache of another compiler. Once more from a fresh configuration before giving up; #114)
            shutil.copyfile(BUILD_LOG, BUILD_DIR / "setup-build-first.log")
            warn("The build failed in the build folder as it was. Trying once more with a fresh build configuration "
                 "(the first attempt's output is in build/setup-build-first.log)...")
            return build(jobs, native_arch, retry=False, kept=fresh_build_config())
        fail("The build failed (see above).")
    if not EXE.exists():
        # (the build ran to the end: the program was made, then removed, which is what an antivirus does with a new
        # program it does not know; GitHub issue #69)
        fail(f"{EXE} is missing after the build, although the build finished.\n"
             "         An antivirus (Windows Security too) may have removed it: look in its protection history, allow\n"
             f"         the file (or exclude this folder: {ROOT}), then run {SETUP_CMD} again.")
    if WINDOWS:
        runtime_dlls()
    ok(f"Built {EXE.relative_to(ROOT)}")


def cmake_error_detail(log):
    """The last CMake error of the log's last command as one line: its message is wrapped over several indented lines,
    and the one that names the file ("Failed to run objdump on: ...avcodec-63.dll") is not the first."""
    try:
        lines = log.read_text(errors="replace").splitlines()
    except OSError:
        return ""
    start = max((i for i, l in enumerate(lines) if l.startswith("$ ")), default=0)
    at = max((i for i in range(start, len(lines)) if lines[i].startswith("CMake Error")), default=None)
    if at is None:
        return ""
    body = []
    for l in lines[at + 1:]:
        if not l.strip():  # (CMake leaves a blank line before a path it quotes)
            continue
        if not l[:1].isspace():
            break
        body.append(l.strip())
    return " ".join(body)


def runtime_dlls():
    """Windows: the DLLs the program needs copied beside it again and checked (CMakeLists.txt rac1-runtime-dlls), also
    when the program was up to date: a copy that failed after the link leaves a program that closes at its start with
    0xC0000135 and writes no log (#251)."""
    if run_logged(["cmake", "--build", str(BUILD_DIR), "--target", "rac1-runtime-dlls"], BUILD_LOG):
        return
    detail = cmake_error_detail(BUILD_LOG)
    if detail:
        print(f"    {detail}")
    fail(f"{EXE.name} was built, but the DLLs it needs could not all be put beside it (see above): it would close at\n"
         "         its start. An antivirus (Windows Security too) may hold one of them: allow the files (or exclude this\n"
         f"         folder: {ROOT}), then run {SETUP_CMD} again.")


# --- 5. The game's data -------------------------------------------------------------------------

def sources_fingerprint(patterns):
    h = hashlib.sha256()
    # (the path always with /: the same fingerprint on every system, and from every Windows shell, MSYS2's Python
    # writing paths with / when MSYSTEM is set and with \ when it is not)
    for p in sources_files(patterns):
        h.update(p.relative_to(ROOT).as_posix().encode() + b"\0" + p.read_bytes() + b"\0")
    return h.hexdigest()


def load_state():
    try:
        return json.loads(STATE_FILE.read_text())
    except (OSError, ValueError):
        return {}


def save_state(state):
    # (written beside it, then put in its place: a write that fails, on a full disk, keeps the old record whole, not an
    # empty one that would forget the data discs and redo everything; #189)
    STATE_FILE.parent.mkdir(parents=True, exist_ok=True)
    tmp = STATE_FILE.with_name(STATE_FILE.name + ".tmp")
    text = json.dumps(state, indent=2) + "\n"
    try:
        tmp.write_text(text)
        os.replace(tmp, STATE_FILE)
    except PermissionError:  # (Windows: the new file held by an antivirus that scans it; written in place then)
        tmp.unlink(missing_ok=True)
        STATE_FILE.write_text(text)
    except OSError:
        tmp.unlink(missing_ok=True)
        raise


# --- The free disk space (#189) -----------------------------------------------------------------
# What a setup writes, measured on an NTSC-U install (Linux, 2026-11): the disc's files 4017 MB (assets/disc/), the
# generated code 52 MB (assets/generated/src/, overlay_map/, assets/dumps/), the build 1.4 to 1.8 GB (build/; Windows'
# not measured), the moby models and textures 339 MB and the world 298 MB (assets/generated/mrp/moby/, world/; the
# flight's in both), the level mods and their pool about 145 MB. With some room each. A data disc's own extraction
# checks its space itself (tools/disc_extract.py: the Japanese disc about 1.7 GB, another's texts 10 MB).
SPACE_DISC = int(4.1 * GB)
SPACE_CODE = 64 << 20  # (assets/generated/src/: the overlay maps and the boot executable are small)
SPACE_BUILD = int(2.0 * GB)
SPACE_REBUILD = int(0.3 * GB)  # (a build folder that is there: what changed compiled again in place, the program anew)
SPACE_MOBY = int(0.4 * GB)
SPACE_WORLD = int(0.35 * GB)
SPACE_MARGIN = int(0.5 * GB)  # (the logs, the level mods, temporary files; and a disk is not usable to its last byte)


def tree_size(path):
    """The bytes of the files under `path` (0 when it is not there); links not followed, but `path` itself resolved."""
    total = 0
    stack = [existing_dir(path)] if Path(path).exists() else []
    while stack:
        try:
            with os.scandir(stack.pop()) as it:
                for e in it:
                    try:
                        if e.is_dir(follow_symlinks=False):
                            stack.append(e.path)
                        elif e.is_file(follow_symlinks=False):
                            total += e.stat(follow_symlinks=False).st_size
                    except OSError:
                        pass
        except OSError:
            pass
    return total


def still_to_write(folder, full):
    """What a step that makes `folder` (about `full` bytes) writes more than what is there: it rewrites in place (the
    disc's extraction removes the old files first), so the files already there count as made."""
    return max(0, full - tree_size(folder))


def space_parts(iso, forced, disc=True, code=True, build=True, data=True):
    """[(what, folder, bytes)]: what the steps still to do write, each judged as the step itself judges it (its record,
    its files there, --force); a step up to date writes nothing. Without the disc image (iso None), the build only."""
    state = load_state()
    fp = disc_fingerprint(Path(iso)) if iso is not None else None
    parts = []
    if disc and fp is not None:
        if ("disc" in forced or state.get("disc") != disc_step_fingerprint(fp) or
                disc_extract.layout_missing(DISC_DIR) is not None):
            part = existing_dir(DISC_DIR) if DISC_DIR.exists() else DISC_DIR
            part = part.with_name(part.name + ".part")
            parts.append(("the disc's files", DISC_DIR,
                          max(0, SPACE_DISC - tree_size(DISC_DIR) - tree_size(part))))
    code_due = False
    if fp is not None:
        code_due = any(name in forced or state.get(name) != code_step_fingerprint(name, patterns, fp, state) or
                       step_missing(name, iso) for name, _, patterns in CODE_STEPS)
        if code and code_due:
            parts.append(("the generated code", GEN_SRC, still_to_write(GEN_SRC, SPACE_CODE)))
    if build:
        if not EXE.exists():
            parts.append(("the build", BUILD_DIR, still_to_write(BUILD_DIR, SPACE_BUILD)))
        elif code_due or newest_mtime(BUILD_INPUTS) > EXE.stat().st_mtime:
            parts.append(("the build", BUILD_DIR, SPACE_REBUILD))
    if data and fp is not None:
        due = {name for name, _, patterns in STEPS
               if name in forced or state.get(name) != f"{fp}:{sources_fingerprint(patterns)}" or step_missing(name, iso)}
        if due & {"moby", "flight"}:
            parts.append(("the moby models and textures", MRP / "moby", still_to_write(MRP / "moby", SPACE_MOBY)))
        if due & {"world", "flight"}:
            parts.append(("the world geometry and textures", MRP / "world", still_to_write(MRP / "world", SPACE_WORLD)))
    return [p for p in parts if p[2] > 0]


def short_of_space(parts, margin=SPACE_MARGIN):
    """The disks without room for `parts` (with the margin): [(folder, free, needed, whats)], one per disk."""
    disks = {}
    for what, folder, need in parts:
        where = existing_dir(folder)
        try:
            key = os.stat(where).st_dev
        except OSError:
            key = str(where)
        d = disks.setdefault(key, [where, 0, []])
        d[1] += need
        d[2].append(what)
    short = []
    for where, need, whats in disks.values():
        try:
            free = shutil.disk_usage(where).free
        except OSError:
            continue
        if free < need + margin:
            short.append((where, free, need + margin, whats))
    return short


def check_space(iso, forced, **which):
    """Before the steps that write (space_parts' `which`): stops with a clear error when a disk has not enough free
    space for them, instead of a step failing half way and leaving the install half made (#189)."""
    for where, free, need, whats in short_of_space(space_parts(iso, forced, **which)):
        shown = ROOT if existing_dir(ROOT) == where or ROOT in where.parents else where
        fail(f"Not enough free disk space for the setup in\n    {shown}\n"
             f"  {free / GB:.1f} GB is free on that disk, and the setup needs about {math.ceil(need * 10 / GB) / 10:.1f} GB "
             f"there ({', '.join(whats)}).\n"
             f"  Free some space on that disk (or move the game's folder to a larger one), then run {SETUP_CMD} again.\n"
             "  What is already made is kept and not made again.")


def done_on_full_disk(what):
    """A data step that finished with its disk all but full: not recorded as made (a file's last bytes may be missing)."""
    free = free_bytes(MRP)
    if free is not None and free < NO_SPACE:
        fail_disk_full(MRP, f"generating {what}")


def generate(iso, forced):
    state = load_state()
    old_wads = ASSETS_DIR / "extracted/level_wads"
    if old_wads.is_dir() and not old_wads.is_symlink():
        shutil.rmtree(old_wads, ignore_errors=True)
        try:
            old_wads.parent.rmdir()
        except OSError:
            pass
    if "wads" in state:
        state.pop("wads", None)
        save_state(state)
    disc = disc_fingerprint(iso)
    for name, what, patterns in STEPS:
        fingerprint = f"{disc}:{sources_fingerprint(patterns)}"
        current = name not in forced and state.get(name) == fingerprint
        missing = step_missing(name, iso) if current else None
        if current and missing is None:
            ok(f"{what[0].upper() + what[1:]}: up to date")
            continue
        cmd = [str(EXE), "--setup", "--iso", str(iso), "--step", name, *setup_args()]
        # (its record dropped first, on disk too: a step that fails half way - a full disk, #189 - is not left recorded as
        # made, with a file it cut short trusted as there; the next setup makes it again, from scratch)
        if name in state:
            state.pop(name)
            save_state(state)
        if current:
            # up to date but part of it deleted: the step makes again only what is not there (its exporters skip a level
            # that is), and from scratch if that was not enough
            warn(f"{missing}: generating {what} again")
            if subprocess.run(cmd, cwd=ROOT, env=game_env()).returncode:
                fail_if_disk_full(MRP, f"generating {what}")
                fail(f"Generating {what} failed (see the messages above). Run {SETUP_CMD} again to retry.")
            done_on_full_disk(what)
            if step_missing(name, iso) is None:
                state[name] = fingerprint
                save_state(state)
                continue
        # a step that is forced, whose sources changed, or that never finished, is redone from scratch
        if subprocess.run(cmd + ["--force"], cwd=ROOT, env=game_env()).returncode:
            fail_if_disk_full(MRP, f"generating {what}")
            fail(f"Generating {what} failed (see the messages above). Run {SETUP_CMD} again to retry.")
        done_on_full_disk(what)
        gone = step_missing(name, iso)
        if gone is not None:  # (reported, not fatal: the game draws without what is missing, and says so)
            fail_if_disk_full(MRP, f"generating {what}")  # (but not recorded as made on a full disk)
            warn(f"Generating {what} left out files ({gone}).")
        state[name] = fingerprint
        save_state(state)
    level_mods()


def allow_plugins():
    """The mods whose code (plugin/) the player has not allowed yet: each one asked about, since building it runs its build
    files and the plugin then runs with the player's rights (the audit of 2026-12-22). Not asked, it is not built: the game
    lists the mod as needing the setup. The answers are kept by the game (assets/generated/mods/plugins-allowed.txt), with
    the stamp of the code, so a mod whose code changes is asked about again."""
    r = subprocess.run([str(EXE), "--setup", "--plugins-waiting", *setup_args()], cwd=ROOT, env=game_env(),
                       capture_output=True, text=True)
    if r.returncode:
        return
    for folder in [line[len("waiting: "):].strip() for line in r.stdout.splitlines() if line.startswith("waiting: ")]:
        print(f"  The mod {folder} comes with code of its own (mods/{folder}/plugin): it is built on this computer and runs "
              "with the game, able to do anything your user can. Allow it only for a mod you trust.", flush=True)
        if ask(f"Build and run the code of {folder}?", False):
            subprocess.run([str(EXE), "--setup", "--allow-plugin", folder, *setup_args()], cwd=ROOT, env=game_env())
        else:
            warn(f"The code of {folder} is not built (to allow it later: {SETUP_CMD} again, or rac1-native --setup "
                 f"--allow-plugin {folder}).")


def level_mods():
    """The level mods in mods/ (docs/mods.md, "Level mods"): each one whose build is missing or old composed with the disc's
    files into assets/generated/mods/<folder>/, and the mods' plugins (their code, docs/custom-levels.md) built from their
    source (`rac1-native --setup --level-mods`: it checks their stamps itself). Not fatal: the game lists a mod with no
    build as needing the setup. First the mods the game ships (bundled-mods/, tools/bundled_mods.py) are copied into mods/
    when missing or older, never over the player's own changes."""
    try:
        bundled_mods.install(ROOT / "mods", lambda msg: ok(msg) if "installed" in msg or "updated" in msg else print("  " + msg, flush=True))
    except Exception as e:  # (never fatal: the game's setup goes on)
        warn(f"The mods that come with the game could not be installed: {e}")
    mods = ROOT / "mods"
    if not mods.is_dir():
        return
    found = False
    for d in sorted(mods.iterdir()):
        try:
            if d.is_dir() and not d.name.startswith((".", "_")) and ('"level"' in (d / "mod.json").read_text(errors="replace") or
                                                                     (d / "plugin").is_dir()):
                found = True
        except OSError:
            pass
    if not found:
        return
    allow_plugins()
    if subprocess.run([str(EXE), "--setup", "--level-mods", *setup_args()], cwd=ROOT, env=game_env()).returncode:
        warn("A level mod could not be composed or a mod's code built (see the [compose] / [plugin] lines above); the game lists it "
             "as needing the setup.")
    else:
        ok("Level mods: up to date")


# What the build compiles (CMake's inputs): a file newer than the program means a new version (a git pull, a
# download over the old one) that was not built yet. (engine/: the submodule rac-engine, its files checked out again when
# its pin moves)
BUILD_INPUTS = ["CMakeLists.txt", "cmake", "src", "runtime", "third_party", "assets/generated/src", "engine"]


# What a file manager leaves in the folders it shows: not a change to the engine
FILE_MANAGER_FILES = {".DS_Store", "Thumbs.db", "desktop.ini"}


def engine_check():
    """engine/ (the submodule rac-engine, the engine the native ports share): (ok, a line saying its state)."""
    if not (ROOT / "engine" / "CMakeLists.txt").is_file():
        return False, f"engine/ (the shared engine) is missing or empty: run {SETUP_CMD} (git submodule update --init)"
    if not engine_with_git():
        commit, source = engine_stamp()
        if commit and source_commit() not in (None, source):
            return False, f"engine/ is at {commit[:12]}, another version's: run {SETUP_CMD} (it downloads this version's)"
        return True, f"engine/ at {commit[:12]} (downloaded by the setup)" if commit else "engine/ present (as packaged)"
    try:
        st = subprocess.run(["git", "submodule", "status", "engine"], cwd=ROOT, capture_output=True, text=True,
                            check=True).stdout
        dirty = subprocess.run(["git", "status", "--porcelain"], cwd=ROOT / "engine", capture_output=True, text=True,
                               check=True).stdout
    except (OSError, subprocess.CalledProcessError) as e:
        return False, f"engine/: git failed ({e})"
    if not st.strip():
        return False, "engine/ is not a submodule of this checkout"
    state, commit = st[0], st[1:].split()[0]
    if state == "-":
        return False, f"engine/ (the shared engine) is not initialised: run {SETUP_CMD} (git submodule update --init)"
    if state == "+":
        return False, f"engine/ is at {commit[:12]}, not the commit this checkout pins: run {SETUP_CMD} (git submodule update)"
    if state == "U":
        return False, "engine/ has merge conflicts"
    changes = [l for l in dirty.splitlines()
               if not (l.startswith("?? ") and l[3:].strip('"').rsplit("/", 1)[-1] in FILE_MANAGER_FILES)]
    if changes:
        return False, f"engine/ at {commit[:12]} has local changes (engine work belongs in rac-engine: -DRAC_ENGINE_DIR)"
    # (docs/branches.md: the pin is a release of rac-engine; a warning only, a player cannot change it)
    pin = subprocess.run([sys.executable, os.path.join(ROOT, "tools", "check_engine_pin.py")], cwd=ROOT,
                         capture_output=True, text=True)
    if pin.returncode == 1:
        return True, f"engine/ at {commit[:12]}, unmodified; WARNING: {pin.stderr.strip()}"
    return True, f"engine/ at {commit[:12]}, the commit this checkout pins, unmodified"


# A folder without git: a source zip has an empty engine/. The zip says its own commit (tools/source-commit.txt, filled by
# git archive: .gitattributes), GitHub says which rac-engine commit that one pins, and that commit's zip goes into engine/.
# So do the zips that tools/launcher and --update unpack: an older version's too, as the new version's setup runs this.
ENGINE_REPO = "RAC-Native/rac-engine"
ENGINE_STAMP = ROOT / "engine" / ".setup-engine-commit"  # ("<engine commit> <source commit>": what is unpacked there)
SOURCE_COMMIT_FILE = ROOT / "tools/source-commit.txt"


def engine_with_git():
    """Whether git keeps engine/: in a clone, except one updated from the source zip because git could not (update_zip)."""
    return (ROOT / ".git").exists() and not load_state().get("zip_over_git")


def source_commit():
    """The commit this folder's source zip was made from; None in a clone (the file is not filled there)."""
    try:
        text = SOURCE_COMMIT_FILE.read_text(encoding="ascii", errors="replace").strip()
    except OSError:
        return None
    return text if re.fullmatch(r"[0-9a-f]{40}", text) else None


def engine_stamp():
    """(the engine commit the setup unpacked into engine/, the source commit it was for), or (None, None)."""
    try:
        commit, source = ENGINE_STAMP.read_text(encoding="ascii").split()
        return commit, source
    except (OSError, ValueError):
        return None, None


def engine_fetch_zip():
    """engine/ from GitHub, at the commit this source zip's commit pins. Nothing to do when it is there already, or when
    the folder does not say its commit (a package with its engine)."""
    source = source_commit()
    have, have_source = engine_stamp()
    if source is None or have_source == source:
        return
    present = (ROOT / "engine" / "CMakeLists.txt").is_file()
    try:
        info = github_get_json(f"/contents/engine?ref={source}")
        pinned = str(info["sha"]) if info.get("type") == "submodule" else ""
    except Exception as e:
        fail(f"Could not ask GitHub which engine this version needs ({e}): check your internet connection, then run "
             f"{SETUP_CMD} again.")
    if not re.fullmatch(r"[0-9a-f]{40}", pinned):
        fail("GitHub did not say which engine this version needs (engine/ is not a submodule there).")
    if present and have == pinned:  # (the same engine as the previous version's)
        ENGINE_STAMP.write_text(f"{pinned} {source}\n", encoding="ascii")
        return
    print(f"  Downloading the shared engine (rac-engine {pinned[:12]})...", flush=True)
    BUILD_DIR.mkdir(exist_ok=True)
    archive, unpack = BUILD_DIR / "engine-download.zip", BUILD_DIR / "engine-unpack.tmp"
    shutil.rmtree(unpack, ignore_errors=True)
    try:
        req = urllib.request.Request(f"https://github.com/{ENGINE_REPO}/archive/{pinned}.zip",
                                     headers={"User-Agent": "rac1-native-setup-update"})
        with urllib.request.urlopen(req, timeout=60) as r, open(archive, "wb") as f:
            shutil.copyfileobj(r, f)
        with zipfile.ZipFile(archive) as zf:
            zf.extractall(unpack)
        top = next(p for p in unpack.iterdir() if (p / "CMakeLists.txt").is_file())
        (top / ENGINE_STAMP.name).write_text(f"{pinned} {source}\n", encoding="ascii")
        # (the engine there before is kept once: it may be someone's own work)
        old = BUILD_DIR / "engine-previous"
        if (ROOT / "engine").is_dir() and any((ROOT / "engine").iterdir()):
            shutil.rmtree(old, ignore_errors=True)
            shutil.move(str(ROOT / "engine"), str(old))
        shutil.rmtree(ROOT / "engine", ignore_errors=True)
        shutil.move(str(top), str(ROOT / "engine"))
    except Exception as e:
        fail(f"Could not download the shared engine ({e}): check your internet connection, then run {SETUP_CMD} again.")
    finally:
        archive.unlink(missing_ok=True)
        shutil.rmtree(unpack, ignore_errors=True)


def engine_submodule():
    """git submodule update --init --recursive: its exit status."""
    return subprocess.run(["git", "submodule", "update", "--init", "--recursive"], cwd=ROOT).returncode


def engine_update():
    """engine/ brought to the commit these sources pin (by git, or downloaded where there is no git); stops the setup when
    it is not as pinned after that."""
    if engine_with_git():
        try:
            rc = engine_submodule()
        except OSError:
            fail("git is needed to fetch engine/ (the submodule rac-engine, the shared engine): install git.")
        if rc != 0:
            fail("git submodule update --init failed: engine/ (the submodule rac-engine, the shared engine) could not be "
                 "fetched (check your internet connection).")
    else:
        engine_fetch_zip()
    good, line = engine_check()
    if not good:
        fail(line)
    ok(line)


def newest_mtime(paths):
    newest = 0.0
    stack = [ROOT / p for p in paths]
    while stack:
        p = stack.pop()
        try:
            if p.is_dir():
                stack.extend(p.iterdir())
            else:
                newest = max(newest, p.stat().st_mtime)
        except OSError:
            pass
    return newest


def current_disc():
    """(the image, its fingerprint): the image the setup knows; once the disc is extracted the image may be gone
    (the game does not read it), and the fingerprint is then the extracted disc's. (None, None): no disc set up."""
    iso = known_iso()
    if iso is not None and iso.is_file():
        return iso, disc_fingerprint(iso)
    disc = load_state().get("disc_image")
    if disc and disc_extract.layout_missing(DISC_DIR) is None:
        return None, disc
    return None, None


def disc_steps_due(iso, disc):
    """What is made from the disc and is due again (everything but the build), for that disc."""
    due = []
    state = load_state()
    if state.get("disc") != disc_step_fingerprint(disc) or disc_extract.layout_missing(DISC_DIR):
        due.append(DISC_STEP[1])
    for name, what, patterns in CODE_STEPS:
        if state.get(name) != code_step_fingerprint(name, patterns, disc, state) or step_missing(name, iso):
            due.append(what)
    for name, what, patterns in STEPS:
        if state.get(name) != f"{disc}:{sources_fingerprint(patterns)}" or step_missing(name, iso):
            due.append(what)
    return due


def setup_due():
    """What a setup would redo now, without doing it ([] when the game is up to date): for play.cmd and
    ./setup.sh --check. Each step is judged as the setup itself judges it."""
    good, line = engine_check()
    if not good:
        return [line]
    if not EXE.exists():
        return ["the game is not built yet"]
    iso, disc = current_disc()
    if disc is None:
        return ["the disc image is not set up"]
    due = disc_steps_due(iso, disc)
    due += [f"the data disc {n}'s files" for n in data_discs_due()]
    have = {f"{d['serial']} {d['version']}" for d in load_state().get("data_discs", [])}
    due += [f"a new data disc, {shown_path(d.path)}: {d.what} ({d.why})" for d in pick_discs().data if d.key not in have]
    if newest_mtime(BUILD_INPUTS) > EXE.stat().st_mtime:
        due.append("the game's program (its sources are newer)")
    try:
        due += [f"the mod that comes with the game, {n}" for n in bundled_mods.due(ROOT / "mods")]
    except Exception:
        pass
    return due


def game_env():
    """The environment the game's setup mode runs in: on Windows, the Python it runs the overlay matcher with
    (src/platform/platform_win32.cpp) is this one. (RAC1_LAUNCHER is the setup's, not the game's: the game would
    report it as an unknown testing switch.)"""
    env = {k: v for k, v in os.environ.items() if k not in ("RAC1_LAUNCHER", "RAC1_ASSETS")}
    if WINDOWS:
        env["RAC1_PYTHON"] = sys.executable
    if ASSETS_DIR != REPO_ASSETS:  # (the data elsewhere: --output-dir, RAC1_ASSETS or build/assets.txt; the game reads the same)
        env["RAC1_ASSETS"] = str(ASSETS_DIR)
    return env


def setup_args():
    """The game's setup mode's --output-dir when the data is not in assets/ (src/setup/setup_manager.cpp)."""
    return ["--output-dir", str(ASSETS_DIR)] if ASSETS_DIR != REPO_ASSETS else []


# --- 6. Updating (--update, GitHub issue #13) ---------------------------------------------------

REPO = "RAC-Native/rac1-native-game"
GITHUB_API = f"https://api.github.com/repos/{REPO}"
GITHUB_ZIP = f"https://github.com/{REPO}/archive/refs"
# The development channel's branch: the work lands on dev first and is merged into main from time to time (GitHub
# issue #141: following main alone missed what was new on dev). tools/update_check.py compares against it too.
DEV_BRANCH = "dev"
UPDATE_VERSION_FILE = REPO_ASSETS / "update-version.txt"


def config_dir():
    """The player's settings folder (platform.h config_dir)."""
    if WINDOWS:
        base = os.environ.get("APPDATA") or (os.path.join(os.environ["USERPROFILE"], "AppData", "Roaming")
                                             if os.environ.get("USERPROFILE") else "")
        return Path(base) / "rac1-native" if base else Path(".")
    base = os.environ.get("XDG_CONFIG_HOME") or (os.path.join(os.environ["HOME"], ".config")
                                                 if os.environ.get("HOME") else "")
    return Path(base) / "rac1-native" if base else Path(".")


def configured_channel(override):
    """The update channel: --channel when given, else Main menu > Updates > Update Channel (stable by default)."""
    if override:
        return override
    adv = Path(os.environ.get("RAC1_ADVANCED_FILE") or (config_dir() / "advanced_options.txt"))
    try:
        for line in adv.read_text(encoding="utf-8", errors="replace").splitlines():
            parts = line.split()
            if len(parts) == 2 and parts[0] == "update_channel":
                return "development" if parts[1] == "1" else "stable"
    except OSError:
        pass
    return "stable"


def github_get_json(path):
    req = urllib.request.Request(GITHUB_API + path, headers={"Accept": "application/vnd.github+json",
                                                             "User-Agent": "rac1-native-setup-update",
                                                             "X-GitHub-Api-Version": "2022-11-28"})
    with urllib.request.urlopen(req, timeout=15) as r:
        return json.load(r)


def latest_release_tag():
    """The latest release's tag from GitHub (or from fetched git tags when offline / rate-limited)."""
    try:
        tag = str(github_get_json("/releases/latest").get("tag_name") or "").strip()
        if tag:
            return tag
    except Exception:
        pass
    if git_problem() is None:
        subprocess.run(["git", "fetch", "--tags", "origin"], cwd=ROOT, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        out = subprocess.run(["git", "tag", "-l", "v*"], cwd=ROOT, capture_output=True, text=True).stdout.splitlines()
        tags = []
        for t in out:
            m = re.match(r"^v(\d+)\.(\d+)\.(\d+)$", t.strip())
            if m:
                tags.append(((int(m.group(1)), int(m.group(2)), int(m.group(3))), t.strip()))
        if tags:
            return max(tags)[1]
    fail("Could not reach GitHub to find the latest release. Your current build was not changed.")


def wait_for_exe():
    """On Windows, waits briefly for the game to finish exiting before touching rac1-native.exe."""
    if not WINDOWS or not EXE.exists():
        return
    for _ in range(50):
        try:
            with open(EXE, "ab"):
                return
        except OSError:
            time.sleep(0.1)


def git_problem():
    """Why this folder cannot be updated with git (None: it can): no .git, no 'git' program (GitHub issue #47: a
    clone on Windows without Git installed), or a git that cannot read the clone (for example "dubious ownership")."""
    if not (ROOT / ".git").exists():
        return "this folder is not a git clone"
    if not shutil.which("git"):
        return "'git' is not installed"
    try:
        r = subprocess.run(["git", "rev-parse", "--verify", "-q", "HEAD"], cwd=ROOT, capture_output=True, text=True)
    except OSError as e:
        return f"'git' could not be run ({e})"
    if r.returncode != 0 or not r.stdout.strip():
        why = (r.stderr.strip().splitlines() or ["no commit checked out"])[0]
        return f"git cannot read this clone ({why})"
    return None


def git_ok(*args):
    return subprocess.run(["git", *args], cwd=ROOT, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL).returncode == 0


def update_git(channel):
    """Updates a git clone (`git fetch`, then checks out the release tag, or brings the local dev branch to origin's).
    Returns a restore callback on success, or None if nothing was changed."""
    # (engine/ at another commit than the checkout's is not an edit: an update stopped half-way leaves it so, and the
    # setup brings it along; files edited inside it are kept by git submodule update and told by engine_check)
    dirty = subprocess.run(["git", "status", "--porcelain", "--untracked-files=no", "--ignore-submodules=all"], cwd=ROOT,
                           capture_output=True, text=True).stdout.strip()
    if dirty:
        fail("Your source files have local changes (git status). They are never overwritten: commit or stash them first.")
    branch = subprocess.run(["git", "rev-parse", "--abbrev-ref", "HEAD"], cwd=ROOT,
                            capture_output=True, text=True).stdout.strip()
    old_head = subprocess.run(["git", "rev-parse", "HEAD"], cwd=ROOT, capture_output=True, text=True).stdout.strip()
    if branch not in ("main", DEV_BRANCH, "HEAD"):
        warn(f"This clone is on branch '{branch}' (not main or {DEV_BRANCH}): leaving the branch as it is.")
        return None
    restore_ref = old_head if branch == "HEAD" else branch

    def restore():
        subprocess.run(["git", "checkout", "-q", restore_ref], cwd=ROOT, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        if branch != "HEAD" and old_head:
            subprocess.run(["git", "reset", "--hard", "-q", old_head], cwd=ROOT,
                           stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        if (ROOT / ".gitmodules").is_file() and engine_submodule() != 0:
            warn("engine/ could not be put back to the previous version's commit; the next setup does it.")

    if channel == "stable":
        tag = latest_release_tag()
        print(f"  Fetching release {tag}...", flush=True)
        if subprocess.run(["git", "fetch", "--tags", "origin"], cwd=ROOT).returncode != 0:
            fail("git fetch failed (check your internet connection). Your current build was not changed.")
        target = subprocess.run(["git", "rev-parse", f"{tag}^{{commit}}"], cwd=ROOT,
                                capture_output=True, text=True).stdout.strip()
        if not target:
            fail(f"Release tag {tag} was not found in the repository. Your current build was not changed.")
        if target == old_head and branch == "HEAD":
            ok(f"Already at release {tag}.")
            return restore
        if subprocess.run(["git", "checkout", "-q", tag], cwd=ROOT).returncode != 0:
            restore()
            fail(f"Could not check out {tag}. Your current build was not changed.")
        ok(f"Checked out release {tag}.")
        return restore

    # The development channel: the dev branch (main is dev merged from time to time: a clone on main, or on a release's
    # tag, switches to dev)
    dev, origin_dev = DEV_BRANCH, f"origin/{DEV_BRANCH}"
    print(f"  Fetching the {dev} branch (and main) from origin...", flush=True)
    if subprocess.run(["git", "fetch", "origin", f"+refs/heads/{dev}:refs/remotes/{origin_dev}",
                       "+refs/heads/main:refs/remotes/origin/main"], cwd=ROOT).returncode != 0:
        fail(f"git fetch origin {dev} failed (check your internet connection). Your current build was not changed.")
    # (what is checked out must be published: on origin's dev or main - a main's merge commit is not on dev - or a
    # release's tag; local commits are never left behind)
    if not (git_ok("merge-base", "--is-ancestor", old_head, origin_dev) or
            git_ok("merge-base", "--is-ancestor", old_head, "origin/main") or
            (branch == "HEAD" and git_ok("describe", "--tags", "--exact-match", old_head))):
        fail(f"This clone has local commits not on origin/{dev} nor origin/main. They are never overwritten.")
    new_head = subprocess.run(["git", "rev-parse", origin_dev], cwd=ROOT, capture_output=True, text=True).stdout.strip()
    if branch != dev:
        # (checkout -B resets the local dev branch: never when it has commits origin's lacks)
        has_dev = git_ok("rev-parse", "-q", "--verify", f"refs/heads/{dev}")
        if has_dev and not git_ok("merge-base", "--is-ancestor", f"refs/heads/{dev}", origin_dev):
            fail(f"The local branch {dev} has commits not on origin/{dev}. They are never overwritten.")
        if subprocess.run(["git", "checkout", "-B", dev, origin_dev], cwd=ROOT).returncode != 0:
            restore()
            fail(f"Could not switch to the {dev} branch. Your current build was not changed.")
        # (its upstream set by hand: a clone made with --single-branch fetches main only, and `git branch
        # --set-upstream-to` refuses a branch outside the remote's fetch refspec; a plain `git pull` then works)
        git_ok("config", f"branch.{dev}.remote", "origin")
        git_ok("config", f"branch.{dev}.merge", f"refs/heads/{dev}")
    elif new_head != old_head:
        if subprocess.run(["git", "merge", "--ff-only", origin_dev], cwd=ROOT).returncode != 0:
            restore()
            fail(f"Could not fast-forward the {dev} branch. Your current build was not changed.")
    if new_head == old_head and branch == dev:
        ok(f"Already up to date on the {dev} branch ({new_head[:7]}).")
    elif branch != dev:
        ok(f"Switched from {'main' if branch == 'main' else old_head[:7]} to the {dev} branch ({new_head[:7]}), "
           "where changes land before main.")
    else:
        ok(f"Updated to the {dev} branch ({new_head[:7]}).")
    return restore


ZIP_PROTECTED = {".git", ".toolchain", "assets", "build"}


def zip_source_files(root):
    out = {}
    for p in root.rglob("*"):
        if not p.is_file():
            continue
        rel = p.relative_to(root)
        if rel.parts[0] in ZIP_PROTECTED or "__pycache__" in rel.parts:
            continue
        out[rel.as_posix()] = hashlib.sha256(p.read_bytes()).hexdigest()
    return out


def git_index_paths(root):
    """The files a git clone tracks, read from .git/index without git (index versions 2 to 4): {path: (mtime in seconds,
    size)} as git last saw them on disk; None when it cannot be read. (The source zip unpacked over a clone without git
    removes, as a checkout would, the tracked files the new version no longer has, and asks first when a tracked file
    looks edited since: another size or time than git recorded.)"""
    try:
        data = (root / ".git" / "index").read_bytes()
        if data[:4] != b"DIRC":
            return None
        version, count = struct.unpack(">II", data[4:12])
        if version not in (2, 3, 4):
            return None
        pos, prev, out = 12, b"", {}
        for _ in range(count):
            mtime, size = struct.unpack(">I", data[pos + 8:pos + 12])[0], struct.unpack(">I", data[pos + 36:pos + 40])[0]
            flags = struct.unpack(">H", data[pos + 60:pos + 62])[0]
            start = pos + 62 + (2 if version >= 3 and flags & 0x4000 else 0)
            if version == 4:  # (the path: how many bytes of the previous one to drop, then the rest)
                c = data[start]
                start += 1
                drop = c & 127
                while c & 128:
                    c = data[start]
                    start += 1
                    drop = ((drop + 1) << 7) | (c & 127)
                end = data.index(b"\0", start)
                path = prev[:len(prev) - drop] + data[start:end]
                pos = end + 1
            else:
                end = data.index(b"\0", start)
                path = data[start:end]
                pos += ((end - pos) + 8) & ~7
            prev = path
            if (flags >> 12) & 3 == 0:
                out[path.decode("utf-8")] = (mtime, size)
        return out
    except (OSError, ValueError, IndexError, struct.error, UnicodeDecodeError):
        return None


def file_sha256(path):
    try:
        return hashlib.sha256(path.read_bytes()).hexdigest()
    except OSError:
        return None


def update_zip(channel, over_git=False):
    """Updates a zip download (no .git), or a git clone that git cannot update (`over_git`): checks for local
    changes, downloads the archive, unpacks over ROOT (leaving assets/, build/, .toolchain/ and .git/ alone), and
    returns a restore callback. A file is deleted only when the previous archive brought it (source_hashes; the first time
    over a clone: when git tracks it), so files of the player's own are never removed."""
    state = load_state()
    recorded = state.get("source_hashes") or {}
    # (an update stopped while it copied its files, the window closed or the power gone: those are not the player's changes)
    begun = state.get("source_hashes_begun") or {}
    tracked = git_index_paths(ROOT) if over_git and not recorded else None
    if recorded:
        changed = [rel for rel, h in recorded.items() if file_sha256(ROOT / rel) not in (None, h, begun.get(rel))]
    else:  # (the first time over a clone: the files that look edited since git last wrote them)
        changed = []
        for rel, (mtime, size) in sorted((tracked or {}).items()):
            try:
                st = (ROOT / rel).stat()
            except OSError:
                continue
            if st.st_size & 0xffffffff != size or int(st.st_mtime) & 0xffffffff != mtime:
                if rel not in begun or file_sha256(ROOT / rel) != begun[rel]:
                    changed.append(rel)
    if changed and not ask(f"{len(changed)} source file(s) have local changes (e.g. {changed[0]}). Overwrite them?", False):
        fail("Local changes were kept; the update was cancelled.")
    if channel == "stable":
        tag = latest_release_tag()
        url = f"{GITHUB_ZIP}/tags/{tag}.zip"
        label = f"release {tag}"
        ver_lines = [f"describe {tag}", "commit ", "branch "]
    else:
        try:
            sha = str(github_get_json(f"/commits/{DEV_BRANCH}").get("sha") or "").strip()
        except Exception:
            sha = ""
        # (that commit's archive, even if dev moves meanwhile, as the launcher does)
        url = f"https://github.com/{REPO}/archive/{sha}.zip" if sha else f"{GITHUB_ZIP}/heads/{DEV_BRANCH}.zip"
        label = f"the {DEV_BRANCH} branch ({sha[:7]})" if sha else f"the {DEV_BRANCH} branch"
        ver_lines = [f"describe {sha[:7]}" if sha else f"describe {DEV_BRANCH}", f"commit {sha}", f"branch {DEV_BRANCH}"]

    BUILD_DIR.mkdir(exist_ok=True)
    archive = BUILD_DIR / "update-download.zip"
    unpack_dir = BUILD_DIR / "update-unpack.tmp"
    backup_dir = BUILD_DIR / "update-src.bak"
    shutil.rmtree(unpack_dir, ignore_errors=True)
    shutil.rmtree(backup_dir, ignore_errors=True)
    print(f"  Downloading {label}...", flush=True)
    try:
        req = urllib.request.Request(url, headers={"User-Agent": "rac1-native-setup-update"})
        with urllib.request.urlopen(req, timeout=30) as r, open(archive, "wb") as f:
            shutil.copyfileobj(r, f)
        with zipfile.ZipFile(archive) as zf:
            zf.extractall(unpack_dir)
            if not WINDOWS:  # (extractall drops the Unix modes: ./setup.sh and the tools' scripts stay executable)
                for info in zf.infolist():
                    mode = (info.external_attr >> 16) & 0o777
                    if mode & 0o111 and not info.is_dir():
                        target = unpack_dir / info.filename
                        target.chmod(target.stat().st_mode | (mode & 0o111))
    except Exception as e:
        archive.unlink(missing_ok=True)
        shutil.rmtree(unpack_dir, ignore_errors=True)
        fail(f"Could not download or unpack {label} ({e}). Your current build was not changed.")
    archive.unlink(missing_ok=True)
    # (each by its name: MSYS2's Python writes paths with / when MSYSTEM is set, in an MSYS2 shell or in Git Bash, but iterdir()'s
    # own hold a \, and relative_to() then finds none of the files inside)
    subdirs = [unpack_dir / d.name for d in unpack_dir.iterdir() if d.is_dir()]
    src_root = subdirs[0] if len(subdirs) == 1 else unpack_dir

    # Back up the source files about to be replaced or removed
    new_hashes = zip_source_files(src_root)
    new_files = list(new_hashes.keys())
    new_set = set(new_files)
    # (removed: what the previous archive brought and this one no longer has; only inside the archive's folders, as
    # the records made by 0.3.0's updater also list the player's own files in the top folder)
    new_dirs = {rel.split("/", 1)[0] for rel in new_files if "/" in rel}
    removed = [rel for rel in recorded if rel not in new_set and "/" in rel and rel.split("/", 1)[0] in new_dirs
               and rel.split("/", 1)[0] not in ZIP_PROTECTED and (ROOT / rel).is_file()]
    if tracked is not None:  # (the first time over a clone: what git tracks, as a checkout would)
        removed = sorted(rel for rel in tracked if rel not in new_set and rel.split("/", 1)[0] not in ZIP_PROTECTED
                         and (ROOT / rel).is_file())
    old_files = [rel for rel in new_files if (ROOT / rel).is_file()] + removed
    backup_dir.mkdir(parents=True, exist_ok=True)
    for rel in old_files:
        dst = backup_dir / rel
        dst.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(ROOT / rel, dst)
    old_set = set(old_files)
    old_ver = UPDATE_VERSION_FILE.read_bytes() if UPDATE_VERSION_FILE.is_file() else None
    if over_git:
        ver_lines.append("over-git 1")  # (cmake/version.cmake: this, not the clone's stale git commit)

    def restore():
        for rel in new_files:
            if rel not in old_set:
                (ROOT / rel).unlink(missing_ok=True)
        for rel in old_files:
            src, dst = backup_dir / rel, ROOT / rel
            if src.is_file() and file_sha256(src) != file_sha256(dst):
                dst.parent.mkdir(parents=True, exist_ok=True)
                shutil.copy2(src, dst)
                os.utime(dst)  # (now, not its old time: the build may have compiled the new version's meanwhile)
        if old_ver is None:
            UPDATE_VERSION_FILE.unlink(missing_ok=True)
        else:
            UPDATE_VERSION_FILE.write_bytes(old_ver)
        shutil.rmtree(backup_dir, ignore_errors=True)

    def note_begun(hashes):
        state = load_state()
        state.pop("source_hashes_begun", None)
        if hashes:
            state["source_hashes_begun"] = hashes
        save_state(state)

    note_begun(new_hashes)
    try:
        for rel in removed:
            (ROOT / rel).unlink(missing_ok=True)
        copied = 0
        for rel in new_files:
            dst = ROOT / rel
            # (a file the new version does not change is left as it is, with its time: the build then recompiles
            # only what changed, not everything the archive brought)
            if rel in old_set and file_sha256(dst) == new_hashes[rel]:
                continue
            dst.parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(src_root / rel, dst)
            copied += 1
        UPDATE_VERSION_FILE.parent.mkdir(parents=True, exist_ok=True)
        UPDATE_VERSION_FILE.write_text("\n".join(ver_lines) + "\n", encoding="ascii")
    except OSError as e:
        shutil.rmtree(unpack_dir, ignore_errors=True)
        restore()
        note_begun(None)
        fail(f"Could not unpack the new sources ({e}). Your current build was not changed.")
    shutil.rmtree(unpack_dir, ignore_errors=True)
    state = load_state()
    state.pop("source_hashes_begun", None)
    state["source_hashes"] = {rel: file_sha256(ROOT / rel) for rel in new_files}
    if over_git:
        state["zip_over_git"] = True
    save_state(state)
    ok(f"Unpacked {label} ({copied} of its {len(new_files)} files changed, {len(removed)} removed).")
    return restore


def run_update(args):
    """Fetches the update (git or zip), runs the updated setup in a child process while keeping a backup of the
    current executable and generated sources, and rolls back if anything fails."""
    channel = configured_channel(args.channel)
    print(color("1", f"\nRatchet & Clank (rac1-native) update ({channel} channel)"))
    wait_for_exe()
    step(1, 2, f"Fetching the latest {'release' if channel == 'stable' else f'commits on the {DEV_BRANCH} branch'}")
    exe_bak = EXE.with_name(EXE.name + ".bak")
    state_bak = STATE_FILE.with_name(STATE_FILE.name + ".bak")
    gen_bak = CODE_ROOT / "src.bak"
    exe_bak.unlink(missing_ok=True)
    state_bak.unlink(missing_ok=True)
    shutil.rmtree(gen_bak, ignore_errors=True)
    exe_current = EXE.is_file() and newest_mtime(BUILD_INPUTS) <= EXE.stat().st_mtime
    if EXE.is_file():
        shutil.copy2(EXE, exe_bak)
    had_state = STATE_FILE.is_file()
    if had_state:
        shutil.copy2(STATE_FILE, state_bak)
    if GEN_SRC.is_dir():
        shutil.copytree(GEN_SRC, gen_bak)

    try:
        restore_sources = fetch_update(channel)
    except SystemExit:
        # (stopped before anything changed: no network, local changes...; the backups, a copy of the program among
        # them, are not left behind)
        exe_bak.unlink(missing_ok=True)
        state_bak.unlink(missing_ok=True)
        shutil.rmtree(gen_bak, ignore_errors=True)
        raise
    finish_update(args, restore_sources, exe_bak, state_bak, gen_bak, had_state, exe_current)


def fetch_update(channel):
    """The new sources, with git or the source zip; returns the callback that puts the previous ones back (or None)."""
    restore_sources = None
    if not (ROOT / ".git").exists():
        restore_sources = update_zip(channel)
    else:
        problem = git_problem()
        state = load_state()
        if problem is None and state.get("zip_over_git"):
            # (an earlier update unpacked the source zip over this clone: git sees those files as changes)
            if subprocess.run(["git", "status", "--porcelain", "--untracked-files=no", "--ignore-submodules=all"], cwd=ROOT,
                              capture_output=True, text=True).stdout.strip():
                problem = "an earlier update replaced this clone's files from the source zip, so git sees them as changed"
            else:  # (the clone was put back in step with git: git updates it again)
                state.pop("zip_over_git", None)
                state.pop("source_hashes", None)
                save_state(state)
                UPDATE_VERSION_FILE.unlink(missing_ok=True)
        if problem is None:
            restore_sources = update_git(channel)
        else:
            warn(f"This folder is a git clone, but it cannot be updated with git: {problem}.")
            print(f"      Downloading the {'release' if channel == 'stable' else f'{DEV_BRANCH} branch'}'s source zip from GitHub "
                  "instead (no git needed): it replaces the source files,\n"
                  "      and leaves assets/, build/, .git/ and any file of yours alone. "
                  "(To update with git again later: install Git, then\n"
                  f"      `git fetch` and `git reset --hard origin/{DEV_BRANCH}`, or the release's tag.)", flush=True)
            restore_sources = update_zip(channel, over_git=True)
    return restore_sources


def restore_generated(gen_bak):
    """The generated sources of before the update put back. The files that differ get today's time, not their old one: the
    build may have compiled the update's meanwhile, and would take those objects for newer than the sources."""
    for p in gen_bak.rglob("*"):
        if p.is_file() and file_sha256(p) != file_sha256(GEN_SRC / p.relative_to(gen_bak)):
            os.utime(p)
    shutil.rmtree(GEN_SRC, ignore_errors=True)
    gen_bak.replace(GEN_SRC)


def finish_update(args, restore_sources, exe_bak, state_bak, gen_bak, had_state, exe_current=False):
    """The updated setup, in a child process; on failure, the previous sources, program and generated code back.
    `exe_current`: the program was built from the sources there before."""
    step(2, 2, "Rebuilding and updating the game's data")
    child_cmd = [sys.executable, str(ROOT / "tools/setup.py"), "--no-play"]
    if args.iso:
        child_cmd += ["--iso", args.iso]
    if args.jobs:
        child_cmd += ["-j", str(args.jobs)]
    if args.force:
        child_cmd += ["--force", ",".join(sorted(args.force))]
    if args.native_arch:
        child_cmd += ["--native-arch", args.native_arch]
    child_cmd += setup_args()  # (--output-dir, when the data is elsewhere)
    rc = subprocess.run(child_cmd, cwd=ROOT).returncode
    if rc != 0:
        warn("The update failed: restoring the previous build and sources...")
        if restore_sources is not None:
            restore_sources()
        if gen_bak.is_dir():
            restore_generated(gen_bak)
        if state_bak.is_file():
            state_bak.replace(STATE_FILE)
        elif not had_state:  # (no record before: none after, not the one the source zip's unpacking wrote)
            STATE_FILE.unlink(missing_ok=True)
        if exe_bak.is_file():
            exe_bak.replace(EXE)
            if exe_current:  # (still the one of the sources put back: not older than them for setup_due())
                os.utime(EXE)
        fail("The update did not succeed; your previous build was kept as it was.")

    exe_bak.unlink(missing_ok=True)
    state_bak.unlink(missing_ok=True)
    shutil.rmtree(gen_bak, ignore_errors=True)
    shutil.rmtree(BUILD_DIR / "update-src.bak", ignore_errors=True)
    (config_dir() / "update_check.txt").unlink(missing_ok=True)
    if args.play or (not args.no_play and ask("Start the game now?", True)):
        sys.exit(subprocess.run([str(EXE)], cwd=ROOT).returncode)


# --- main ---------------------------------------------------------------------------------------

def parse_force(value):
    groups = STEP_NAMES if value == "all" else [g.strip() for g in value.split(",") if g.strip()]
    bad = [g for g in groups if g not in STEP_NAMES]
    if bad:
        raise argparse.ArgumentTypeError(f"unknown step {', '.join(bad)} (steps: {', '.join(STEP_NAMES)})")
    return set(groups)


def windows_tools():
    """Windows, with setup.cmd's own tools (.toolchain): the script that installs them run again when it is not the one that
    installed these. That is an update's setup: the previous version's setup.cmd ran the previous version's script, and the
    new one may need a package that is not there. Then this setup starts again, as the packages may have replaced Python."""
    tools, script = ROOT / ".toolchain", ROOT / "tools/windows/toolchain.ps1"
    checked = os.environ.pop("RAC1_TOOLS_CHECKED", None)  # (this run is the one started again, below)
    if not WINDOWS or checked or tools.resolve() not in Path(sys.executable).resolve().parents:
        return
    try:
        done = (tools / "toolchain-done.txt").read_text(encoding="ascii", errors="replace").strip().lower()
    except OSError:
        done = ""
    if done == file_sha256(script):
        return
    print("  Checking the tools that build the game (this version may need new ones)...", flush=True)
    r = subprocess.run(["powershell", "-NoProfile", "-ExecutionPolicy", "Bypass", "-File", str(script)], cwd=ROOT)
    if r.returncode:
        fail(f"The tools that build the game could not be brought up to date (see above). Run {SETUP_CMD} again.")
    env = dict(os.environ, RAC1_TOOLS_CHECKED="1")
    again = subprocess.run([sys.executable, str(ROOT / "tools/setup.py"), *sys.argv[1:], *setup_args()], env=env)
    sys.stdout.flush()
    os._exit(again.returncode)  # (at once: this Python's own files may be another version's by now)


def check_disc(arg, pick=None):
    if arg is None and pick is not None and pick.game is None and pick.found and not sys.stdin.isatty():
        no_game_disc(pick)
    iso = find_iso(arg)
    if not iso.is_file():
        fail(f"File not found: {iso}")
    rel, boot, version, how = identify_disc(iso)
    if boot is None:
        fail(f"{iso} is not a PlayStation 2 disc image (an ISO 9660 image).\n"
             "         Use a plain .iso dump of your disc, not a compressed one (.chd, .cso, .gz) or a .bin/.cue pair.")
    if rel is None:
        if release_by_boot(boot) is None:
            fail(f"{iso} is another game ({boot}), not Ratchet & Clank.")
        fail(f"{iso} is a release of Ratchet & Clank the setup does not know ({boot}, version {version or '?'}).")
    if not rel.supported:
        fail(f"This is Ratchet & Clank's {rel.name} disc. Only the North American disc, SCUS-97199, and the European PAL "
             "discs, SCES-50916 versions 1.00 and 2.00, are supported as the game's disc for now."
             + (f"\n         It can be added as a data disc ({SETUP_CMD} --iso <your NTSC-U or PAL disc> --data-iso {iso}): "
                f"it gives {', '.join(GIVES[g] for g in rel.gives)}." if rel.gives else ""))
    if how != "exact":
        warn(f"Its boot executable is not the one of a good dump of {rel.name}: the disc may be modified.")
    if iso.stat().st_size < rel.good_size:  # (cut short, or trimmed: checked fully after the build)
        warn(f"The image is smaller than a good dump ({iso.stat().st_size} bytes, not {rel.good_size}): "
             "it may be incomplete.")
    ok(f"Ratchet & Clank, {rel.region} ({rel.serial}): {iso}")
    return iso


# --- 2c. Data discs (--data-iso) ----------------------------------------------------------------
# Other releases' discs, as sources of data only (docs/setup.md, "Data discs"; rac3-native's decision 14): the game's
# code always comes from the game's disc (--iso). Each data disc is checked (which release), then extracted with
# tools/disc_extract.py into its own folder, assets/disc-<serial>-<version>/ (the same files and layout.txt as
# assets/disc/), and listed in assets/data-discs.txt, which the game reads (runtime/kernel/disc.cpp). A data disc that
# gives nothing the game's disc lacks (a PAL disc beside the North American one: the same five voices) is noted, not
# extracted. setup-state.json keeps them ("data_discs"), so a later setup keeps them without --data-iso again.

DATA_DISCS_FILE = ASSETS_DIR / "data-discs.txt"


def data_disc_dir(rel):
    return ASSETS_DIR / f"disc-{rel.serial}-{rel.version}"


def data_disc_stored(path):
    """A data disc's folder as data-discs.txt and the record keep it: "assets/<folder>", the data's folder standing for
    assets/ (runtime/kernel/disc.cpp reads it so; with the data in assets/, the path from the repository as before)."""
    return "assets/" + path.relative_to(ASSETS_DIR).as_posix()


def data_disc_path(stored):
    """The folder a stored data disc's "dir" names (data_disc_stored)."""
    return ASSETS_DIR / stored[len("assets/"):] if stored.startswith("assets/") else ROOT / stored


def check_data_disc(path, base_boot):
    """A data disc given with --data-iso: its release, or the setup stops with what is wrong."""
    iso = Path(path).expanduser().resolve()
    if not iso.is_file():
        fail(f"Data disc: file not found: {iso}")
    rel, boot, version, how = identify_disc(iso)
    if boot is None:
        fail(f"Data disc {iso} is not a PlayStation 2 disc image (an ISO 9660 image).")
    if rel is None:
        if release_by_boot(boot) is None:
            fail(f"Data disc {iso} is not a release of Ratchet & Clank the setup knows (its boot executable is {boot}).")
        fail(f"Data disc {iso} is a release of Ratchet & Clank the setup does not know ({boot}, version {version or '?'}).")
    if rel.boot == base_boot and rel.supported:
        fail(f"Data disc {iso} is the same release as the game's disc ({rel.name}): give another release with --data-iso.")
    if how != "exact":
        warn(f"Data disc {iso}: its boot executable is not the one of a good dump of {rel.name}: the disc may be modified.")
    if iso.stat().st_size < rel.good_size:
        fail(f"Data disc {iso} is smaller than a good dump of {rel.name} ({iso.stat().st_size} bytes, not "
             f"{rel.good_size}): it is incomplete. Dump the disc again.")
    return iso, rel


def data_discs_step(base_iso, new_paths, forced, drop):
    """The data discs: the state's and the new ones (--data-iso) checked and extracted, assets/data-discs.txt written.
    `drop` (--no-data-discs): every data disc forgotten and its files removed."""
    state = load_state()
    known = state.get("data_discs", [])
    removed = set(state.get("data_discs_removed", []))
    if drop:
        # (and not taken from the images found again: --data-iso takes one back)
        removed |= {f"{d['serial']} {d['version']}" for d in known} | {d.key for d in pick_discs(base_iso).data}
        state["data_discs_removed"] = sorted(removed)
        for d in known:
            if d.get("dir"):
                shutil.rmtree(disc_extract.long_path(data_disc_path(d["dir"])), ignore_errors=True)
        if DATA_DISCS_FILE.exists():
            DATA_DISCS_FILE.unlink()
        state.pop("data_discs", None)
        save_state(state)
        if known:
            ok(f"Data discs removed ({len(known)})")
        known = []
        if not new_paths:
            return
    if not known and not new_paths:
        if DATA_DISCS_FILE.exists():
            DATA_DISCS_FILE.unlink()
        return
    base_boot = disc_boot(base_iso)
    base_rel = release_by_boot(base_boot)
    entries = {}  # by release (serial, version): the last one given wins
    for d in known:
        entries[(d["serial"], d["version"])] = dict(d)
    for path in new_paths:
        iso, rel = check_data_disc(path, base_boot)
        removed.discard(f"{rel.serial} {rel.version}")
        old = entries.get((rel.serial, rel.version), {})
        entries[(rel.serial, rel.version)] = {"iso": str(iso), "serial": rel.serial, "region": rel.region,
                                              "version": rel.version, "boot": rel.boot, "gives": list(rel.gives)}
        if old.get("iso") == str(iso) and old.get("fingerprint"):  # (the same image, found again: extracted already)
            entries[(rel.serial, rel.version)]["fingerprint"] = old["fingerprint"]
    listed = []
    for key, d in entries.items():
        rel = next((r for r in KNOWN_DISCS if (r.serial, r.version) == key), None)
        if rel is None:
            continue
        if rel.boot == base_boot and rel.supported:  # (the game's disc changed to this release since)
            warn(f"Data disc {rel.name}: now the game's disc, no longer a data disc")
            if d.get("dir"):
                shutil.rmtree(disc_extract.long_path(data_disc_path(d["dir"])), ignore_errors=True)
            continue
        gives = gives_beside(rel, base_rel)
        d["gives"] = list(gives)
        if not gives:
            ok(f"Data disc {rel.name}: it gives nothing the game's disc lacks (the same voices and texts), not extracted")
            if d.get("dir"):
                shutil.rmtree(disc_extract.long_path(data_disc_path(d["dir"])), ignore_errors=True)
            d["dir"] = ""
            listed.append(d)
            continue
        out = data_disc_dir(rel)
        d["dir"] = data_disc_stored(out)
        iso = Path(d["iso"])
        have = iso.is_file()
        part = ":texts" if texts_only(gives) else ""  # (only the texts' files: another extraction than the whole disc's)
        fingerprint = f"{disc_fingerprint(iso)}:{sources_fingerprint(DISC_STEP[2])}{part}" if have else d.get("fingerprint")
        current = "disc" not in forced and d.get("fingerprint") == fingerprint
        missing = disc_extract.layout_missing(out)
        if missing is None and (current or not have):
            ok(f"Data disc {rel.name} ({', '.join(GIVES[g] for g in gives)}): up to date in {d['dir']}{os.sep}")
            listed.append(d)
            continue
        if not have:
            fail(f"The data disc {rel.name} must be extracted again ({missing}), and its image is gone ({iso}).\n"
                 f"         Give it again with --data-iso, or forget it with --no-data-discs.")
        print(f"  Extracting the data disc {rel.name} into {d['dir']}{os.sep}...", flush=True)
        t = time.time()

        def show(done, total):
            progress(done, total)

        try:
            plan = (extract_texts_only if texts_only(gives) else disc_extract.extract)(iso, out, show)
        except (disc_extract.DiscError, OSError) as e:
            if is_disk_full(e):
                fail_disk_full(out, f"extracting the data disc {rel.name}")
            fail(f"Extracting the data disc {rel.name} failed: {e}")
        d["fingerprint"] = fingerprint
        ok(f"Data disc {rel.name}: {len(plan.files)} files ({plan.total / 2**30:.2f} GB) in {d['dir']}{os.sep} in "
           f"{time.time() - t:.0f} s ({', '.join(GIVES[g] for g in gives)})")
        listed.append(d)
        state = load_state()
        state["data_discs"] = list(entries.values())  # (kept at once: an interrupted setup does not extract it again)
        save_state(state)
    state = load_state()
    state["data_discs"] = listed
    state["data_discs_removed"] = sorted(removed)
    if not removed:
        state.pop("data_discs_removed")
    save_state(state)
    write_data_discs_file(listed)


def auto_data_discs(pick, args):
    """The data discs the pick found (not given with --data-iso): none with --no-data-discs."""
    if args.no_data_discs:
        return []
    given = {file_id(g) for g in args.data_iso}
    return [str(d.path) for d in pick.data if file_id(d.path) not in given]


def remove_data_discs(which):
    """--remove-data-disc: each data disc named (its serial, "serial version", or its image) forgotten, its files removed,
    and its release recorded as removed so that the pick does not take it again (--data-iso takes it back)."""
    state = load_state()
    known = state.get("data_discs", [])
    removed = set(state.get("data_discs_removed", []))
    for w in which:
        image = Path(w).expanduser()
        real = file_id(image) if image.is_file() else None
        name = w.strip().upper().replace(" ", "-")
        hits = [d for d in known if name in (d["serial"], f"{d['serial']}-{d['version']}")
                or real and d.get("iso") and file_id(d["iso"]) == real]
        if not hits and real:  # (an image not set up as a data disc: its release is not taken from now on)
            f = identify_found(image.resolve(), "")
            if f.rel is not None:
                removed.add(f.key)
                ok(f"{f.what}: not used as a data disc from now on")
                continue
        if not hits:
            fail(f"No data disc {w}. The data discs: "
                 + (", ".join(f"{d['serial']} {d['version']}" for d in known) or "none"))
        for d in hits:
            if d.get("dir"):
                shutil.rmtree(disc_extract.long_path(data_disc_path(d["dir"])), ignore_errors=True)
            known.remove(d)
            removed.add(f"{d['serial']} {d['version']}")
            ok(f"Data disc {d['region']} {d['serial']} version {d['version']} removed"
               + (f" ({d['dir']}{os.sep} deleted)" if d.get("dir") else ""))
    state["data_discs"] = known
    state["data_discs_removed"] = sorted(removed)
    if not known:
        state.pop("data_discs", None)
    save_state(state)
    write_data_discs_file(known)


def write_data_discs_file(listed):
    """assets/data-discs.txt, which the game reads (runtime/kernel/disc.cpp): the data discs extracted."""
    lines = [f"{d['dir']} {d['serial']} {d['region']} {d['version']} {d['boot']}\n" for d in listed if d.get("dir")]
    if lines:
        DATA_DISCS_FILE.write_text("# the data discs (written by the setup, --data-iso): folder, serial, region, version, "
                                   "boot executable\n" + "".join(lines), encoding="ascii")
    elif DATA_DISCS_FILE.exists():
        DATA_DISCS_FILE.unlink()


def data_discs_due():
    """The data discs whose files are missing or not complete (their names)."""
    return [d["serial"] + " " + d["version"] for d in load_state().get("data_discs", [])
            if d.get("dir") and disc_extract.layout_missing(data_disc_path(d["dir"])) is not None]


MOVIE_SUB_LANGS = ("en", "fr", "de", "es", "it")  # (the movies' sound tracks; tools/movie_subtitles.py TRACKS)


def parse_movie_sub_langs(value):
    """--movie-subtitles: "all" or a comma-separated subset of en, fr, de, es, it."""
    v = (value or "").strip().lower()
    if v == "all":
        return "all"
    langs = [x.strip() for x in v.split(",") if x.strip()]
    bad = [x for x in langs if x not in MOVIE_SUB_LANGS]
    if not langs or bad:
        raise argparse.ArgumentTypeError(f"movie subtitle languages: all, or some of {', '.join(MOVIE_SUB_LANGS)} "
                                         f"separated by commas (not {', '.join(bad) or 'nothing'})")
    return ",".join(x for x in MOVIE_SUB_LANGS if x in langs)


def movie_subtitles_ask(state):
    """Once, in an interactive setup that was not told: whether to make the movie subtitles, and in which languages.
    The answer is kept (assets/setup-state.json); --movie-subtitles / --no-movie-subtitles change it later."""
    if state.get("movie_subtitles_asked") or LAUNCHER or not sys.stdin.isatty():
        return state.get("movie_subtitles")
    state["movie_subtitles_asked"] = True
    print("\n  Optional: subtitles for the movies. The original shows none over its movies; this port can, made here from")
    print("  your disc's own sound tracks by speech to text (Whisper, on this computer). It downloads about 470 MB of")
    print("  software and a 1.6 GB model into assets/stt/, then takes about half an hour on a fast CPU (minutes with an")
    print("  NVIDIA GPU). The subtitles show with Options > Language > Movie Subtitles; you can edit them as text.")
    want = None
    if ask("Make subtitles for the movies?", False):
        try:
            reply = input(f"  Languages: all (the default), or some of {', '.join(MOVIE_SUB_LANGS)}, e.g. en,it: ").strip()
        except (EOFError, KeyboardInterrupt):
            print()
            reply = ""
        try:
            langs = parse_movie_sub_langs(reply or "all")
        except argparse.ArgumentTypeError as e:
            warn(f"{e}; all of them, then")
            langs = "all"
        want = {"languages": langs}
        state["movie_subtitles"] = want
    else:
        print("  No movie subtitles (./setup.sh --movie-subtitles makes them later).")
    save_state(state)
    return want


def movie_subtitles_step(args):
    """The movie subtitles (tools/movie_subtitles.py, docs/movie-subtitles.md): only when the player chose them
    (--movie-subtitles [all | en,it...], or the setup's one question; kept in assets/setup-state.json until
    --no-movie-subtitles). The local speech to text is installed the first time (assets/stt/), or a server is used
    (--stt-url). Movies already done are skipped; a file edited by hand, or not made by the tool (a pack's), is never
    written again. A failure here is reported and the setup goes on: the game shows no subtitles where there is no file."""
    state = load_state()
    want = state.get("movie_subtitles")
    if args.no_movie_subtitles:
        state["movie_subtitles_asked"] = True
        if want is not None:
            state.pop("movie_subtitles", None)
            ok("Movie subtitles: not made from now on (the files made are kept, assets/movie-subtitles/)")
        save_state(state)
        return
    if args.movie_subtitles is not None or args.stt_url or args.stt_model:
        want = dict(want or {})
        if args.movie_subtitles is not None:
            want["languages"] = args.movie_subtitles
        want.setdefault("languages", "all")
        if args.stt_url is not None:
            want["stt_url"] = args.stt_url
        if args.stt_model is not None:
            want["model"] = args.stt_model
        state["movie_subtitles"] = want
        state["movie_subtitles_asked"] = True
        save_state(state)
    else:
        want = movie_subtitles_ask(state)
    if not want:
        return
    print(color("1", "\nMaking the movie subtitles (speech to text)"), flush=True)
    tool = [sys.executable, str(ROOT / "tools/movie_subtitles.py")]
    # (the data elsewhere, --output-dir too: the tool reads and writes there, tools/asset_root.py)
    env = dict(os.environ, RAC1_ASSETS=str(ASSETS_DIR)) if ASSETS_DIR != REPO_ASSETS else None
    if not want.get("stt_url"):
        r = subprocess.run(tool + ["--check-installed"], cwd=ROOT, env=env)
        if r.returncode and subprocess.run(tool + ["--install"], cwd=ROOT, env=env).returncode:
            warn("Movie subtitles: the speech to text could not be installed (see above); run the setup again to retry.")
            return
    cmd = tool + ["--languages", want["languages"]]
    if want.get("model"):
        cmd += ["--model", want["model"]]
    if want.get("stt_url"):
        cmd += ["--stt-url", want["stt_url"]]
    if subprocess.run(cmd, cwd=ROOT, env=env).returncode:
        warn("Movie subtitles: not all were made (see above); run the setup again to go on where it stopped.")
    else:
        ok("Movie subtitles ready (Options > Language > Movie Subtitles shows them)")


def print_code_inputs():
    """For CMake (src/game/CMakeLists.txt): the fingerprint of the generated code's sources, then the sources."""
    print(code_sources_fingerprint())
    for p in sources_files(CODE_SOURCES):
        print(p)


def utf8_output():
    """What the setup prints, in UTF-8 when it goes to a pipe or a file (the launcher's): Windows gives those its old code
    page, which cannot hold every folder's name, and printing one stopped the setup."""
    for stream in (sys.stdout, sys.stderr):
        if stream is not None and not stream.isatty():
            stream.reconfigure(encoding="utf-8", errors="replace")


def main():
    utf8_output()
    if sys.argv[1:] == ["--code-inputs"]:
        print_code_inputs()
        return
    if sys.argv[1:] == ["--container-info"]:  # (for the launcher: the build container's name, image and packages)
        print(f"name {CONTAINER_NAME}\nimage {CONTAINER_IMAGE}\npackages {' '.join(container_packages())}")
        print(f"immutable {immutable_system() or ''}".rstrip())
        print(f"in_container {1 if in_container() else 0}")
        return
    if sys.argv[1:] == ["--check-system"]:  # step 1 only: exit status 0, 1 (missing), or 20 (build in a container)
        check_system()
        return
    if "--wiiu" in sys.argv[1:]:  # the Wii U: its build and its SD card's tree, after this setup (ports/wiiu/tools/wiiu_setup.py)
        sys.path.insert(0, str(ROOT / "ports/wiiu/tools"))
        import wiiu_setup
        sys.exit(wiiu_setup.main([a for a in sys.argv[1:] if a != "--wiiu"]))
    if sys.argv[1:] == ["--check"]:  # exit status 10 when a setup is due (what it would redo, one per line)
        due = setup_due()
        print("\n".join(due) if due else "up to date")
        sys.exit(10 if due else 0)
    ap = argparse.ArgumentParser(description="Sets up rac1-native: checks the system and your disc image, generates "
                                             "the game's code from it, builds the game and generates the game's data.")
    ap.add_argument("--iso", help="your disc image (Ratchet & Clank: NTSC-U SCUS-97199, or PAL SCES-50916)")
    ap.add_argument("--data-iso", action="append", default=[], metavar="ISO",
                    help="another release's disc, as a source of data only (the Japanese disc SCPS-15037: the Japanese "
                         "voices); repeatable, kept for the next setups")
    ap.add_argument("--no-data-discs", action="store_true",
                    help="forget the data discs and remove their files; the images found are not used as data discs again "
                         "until given with --data-iso")
    ap.add_argument("--remove-data-disc", action="append", default=[], metavar="DISC",
                    help="forget one data disc and remove its files (its serial, SCPS-15037, or its image), then stop; "
                         "not used again until given with --data-iso")
    ap.add_argument("--discs", action="store_true",
                    help="print the disc images found and what each one is for (game, data or unused), then stop")
    ap.add_argument("--update", action="store_true",
                    help=f"update to the latest release (or the {DEV_BRANCH} branch on the development channel), then rebuild what changed")
    ap.add_argument("--channel", choices=("stable", "development"), default=None,
                    help="with --update: the channel to update to (default: Main menu > Updates > Update Channel)")
    ap.add_argument("--force", nargs="?", const="all", default=set(), type=parse_force, metavar="STEPS",
                    help=f"regenerate even if up to date: everything, or some steps ({','.join(STEP_NAMES)})")
    ap.add_argument("-j", "--jobs", type=int, default=None, help="parallel jobs (the code generation and the build)")
    ap.add_argument("--no-build", action="store_true", help="skip the build")
    ap.add_argument("--build-only", action="store_true",
                    help="only build the game (and generate its code first if that is missing or out of date)")
    ap.add_argument("--play", action="store_true", help="start the game when the setup finishes without asking")
    ap.add_argument("--no-play", action="store_true", help="do not offer to start the game at the end")
    ap.add_argument("--movie-subtitles", nargs="?", const="all", default=None, metavar="LANGUAGES", type=parse_movie_sub_langs,
                    help="also make subtitles for the movies with speech to text (Whisper) on this machine, from your disc: "
                         "all the languages of its sound tracks (the default), or those given (en,fr,de,es,it); installs "
                         "the speech to text the first time (about 470 MB, and a 1.6 GB model) and takes a while "
                         "(docs/movie-subtitles.md); kept for the next setups, which make only what is missing")
    ap.add_argument("--no-movie-subtitles", action="store_true",
                    help="stop making movie subtitles at each setup (the files made are kept)")
    ap.add_argument("--stt-url", default=None, metavar="URL",
                    help="with --movie-subtitles: an OpenAI-compatible speech to text server (e.g. http://127.0.0.1:8000/v1) "
                         "instead of installing one")
    ap.add_argument("--stt-model", default=None, metavar="MODEL",
                    help="with --movie-subtitles: the Whisper model (default large-v3-turbo; small is twice as fast and worse in Italian)")
    ap.add_argument("--output-dir", default=None, metavar="DIR",
                    help="put the game's data there instead of assets/ (another drive, an SD card): the disc's files, the "
                         "boot executable, the overlay maps, the converted models and worlds, the mods' builds; the game "
                         "reads it with RAC1_ASSETS=DIR, or with --remember. The generated sources (a build input) stay in "
                         "assets/generated/src/; Python is still needed for the overlay maps (docs/setup.md)")
    ap.add_argument("--remember", action="store_true",
                    help="with --output-dir: write DIR into build/assets.txt, so that the game finds its data there wherever "
                         "it is started from (delete that file, or `rac1-native --setup --forget`, to go back to assets/)")
    ap.add_argument("--native-arch", choices=("on", "off"), default=None,
                    help="compile the game for this machine's CPU (on: -march=native, AVX2 / AVX-512 where the CPU has them, "
                         "the game's own update about 8 %% faster, its state bit for bit the same; the build then runs on this "
                         "machine's CPU only) or for any x86-64 CPU (off, the default); kept for the next builds")
    args = ap.parse_args()
    if args.remember and OUTPUT_DIR is None:
        fail("--remember needs --output-dir <dir>.")
    if not (args.update or args.discs or args.remove_data_disc):
        windows_tools()
    if args.iso:
        args.iso = str(Path(args.iso).expanduser().resolve())  # (relative to where the user ran the setup)
    os.chdir(ROOT)
    if args.update:
        run_update(args)
        return
    if args.discs:
        print_discs_for_launcher(args.iso)
        return
    if args.remove_data_disc:
        remove_data_discs(args.remove_data_disc)
        return
    jobs = args.jobs or default_jobs()

    print(color("1", "\nRatchet & Clank (rac1-native) setup"))
    # --build-only needs the disc only when the generated code must be made again
    need_disc = not args.build_only or not code_current() or bool(args.force & {"elf", "overlay", "code"})
    # the image gone once the disc was extracted (the game does not read it): a setup with nothing to make from the disc
    # (only the build, after an update) goes on without it
    known, disc = current_disc()
    no_image = (need_disc and not args.build_only and not args.iso and not args.force and known is None and disc is not None
                and not disc_steps_due(None, disc))
    if no_image:
        need_disc = False
    for i, d in enumerate(args.data_iso):
        args.data_iso[i] = str(Path(d).expanduser().resolve())
    total = 2 if no_image else 6 if not args.build_only else (4 if need_disc else 2)
    n = 0

    def next_step(msg):
        nonlocal n
        n += 1
        step(n, total, msg)

    next_step("Checking your system")
    check_system(args.iso)
    engine_update()

    iso = None
    if need_disc:
        next_step("Checking your disc image")
        if not args.iso and known is None and disc is not None:
            warn("Something made from your disc must be made again (after an update): the setup needs your disc image.")
        pick = pick_discs(args.iso, args.data_iso, no_data=args.no_data_discs)
        print_pick(pick)
        iso = check_disc(args.iso or pick.game_path, pick)
        for d in args.data_iso:  # (a wrong data disc stops the setup before anything is made)
            check_data_disc(d, disc_boot(iso))
        # (and a disk without room for what is still to make, before any of it is written; #189)
        check_space(iso, args.force, disc=not args.build_only, build=not args.no_build, data=not args.build_only)
        if not args.build_only:
            next_step("Extracting your disc's files")
            extract_disc(iso, args.force)
            data_discs_step(iso, args.data_iso + auto_data_discs(pick, args), args.force, args.no_data_discs)
        next_step("Generating the game's code from your disc")
        prepare_code(iso, args.force, jobs)
    elif no_image:
        ok(f"Your disc image is not needed: everything made from it is up to date ({shown_path(DISC_DIR)}{os.sep} "
           "and the rest).")
        pick = pick_discs(None, args.data_iso, no_data=args.no_data_discs)
        print_pick(pick)
        data_discs_step(None, args.data_iso + auto_data_discs(pick, args), args.force, args.no_data_discs)

    next_step("Building the game")
    check_space(iso, args.force, disc=False, code=False, build=not args.no_build,
                data=not args.build_only and not no_image)
    if args.no_build:
        if not EXE.exists():
            fail(f"--no-build, but {EXE.relative_to(ROOT)} does not exist yet.")
        if WINDOWS:
            runtime_dlls()
        ok("Skipped (--no-build)")
    else:
        build(jobs, args.native_arch)
    if args.build_only:
        return

    if not no_image:
        next_step("Generating the game's data from your disc")
        r = subprocess.run([str(EXE), "--setup", "--iso", str(iso), "--check-iso", *setup_args()], cwd=ROOT, env=game_env())
        if r.returncode:
            sys.exit(1)
        check_space(iso, args.force, disc=False, code=False, build=False)
        generate(iso, args.force)
        check_disc_files(iso)
    else:  # (the mods are made from the disc's files, not from its image: a mod added since, or a newer one we ship)
        level_mods()
    if not args.build_only:
        movie_subtitles_step(args)
    if args.remember:
        (BUILD_DIR / "assets.txt").write_text("# the game's data (tools/setup.py --output-dir --remember; RAC1_ASSETS overrides "
                                              f"it)\n{ASSETS_DIR}\n", encoding="utf-8")
        ok(f"The game reads its data from {ASSETS_DIR} from now on ({shown_path(BUILD_DIR / 'assets.txt')})")

    print(color("1;32", "\nAll done: Ratchet & Clank is ready."))
    print(f"The game reads your disc's files in {shown_path(DISC_DIR)}{os.sep}, not your disc image: it no longer "
          "needs the image.\nKeep the image anyway: an update that changes what is made from the disc asks for it again.")
    play = "build\\rac1-native.exe" if WINDOWS else "./build/rac1-native"
    # (the folder the game would read by itself: RAC1_ASSETS, build/assets.txt, assets/; told when it is not the data's)
    game_reads = asset_root.asset_root()
    elsewhere = game_reads != ASSETS_DIR
    if elsewhere:
        play = (f"set RAC1_ASSETS={ASSETS_DIR}\n    " if WINDOWS else f"RAC1_ASSETS='{ASSETS_DIR}' ") + play
    print(f"To play, run this from {ROOT}:\n    {play}\n")
    if args.play or (not args.no_play and ask("Start the game now?", True)):
        sys.exit(subprocess.run([str(EXE)], cwd=ROOT, env=dict(os.environ, RAC1_ASSETS=str(ASSETS_DIR)) if elsewhere else None).returncode)


if __name__ == "__main__":
    try:
        main()
    except OSError as e:  # (a write of the setup's own that found the disk full: said so, not as a traceback; #189)
        if not is_disk_full(e):
            raise
        fail_disk_full(getattr(e, "filename", None) or ROOT, "the setup")
