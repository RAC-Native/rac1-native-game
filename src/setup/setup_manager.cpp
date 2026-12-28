// `rac1-native --setup`: generates the game's data into assets/ (or --output-dir <dir>) from the player's own disc image.
// ./setup.sh (tools/setup.py) drives it one step at a time and decides which steps to redo; it can
// also be run on its own.
#include "setup_manager.h"
#include "iso_extract.h"
#include "level_compose.h"
#include "mod_plugins.h"
#include "mrp_export.h"
#include "save_cli.h"
#include "scene_export.h"
#include "world_trace.h"

#include <io/asset_paths.h>
#include <io/mapped_file.h>
#include <platform/platform.h>
#include <runtime/ipu/movie_hw.h>
#include <runtime/kernel/disc.h>
#include <game/enhance/pool.h>
#include <game/level/level_cache_load.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

namespace rac1::setup {

namespace {

namespace fs = std::filesystem;

// where the setup finds the disc image again (runtime/kernel/disc.cpp; the game reads the disc's files, assets/disc/, and
// the image only with RAC1_READ_ISO=1), relative to assets/: one link per region
constexpr const char* GAME_ISO = "iso/rac1-ntsc-u.iso";
constexpr const char* GAME_ISO_PAL = "iso/rac1-pal.iso";

const char* game_iso(const KnownDisc* disc) {
    return disc != nullptr && std::string(disc->region) == "PAL" ? GAME_ISO_PAL : GAME_ISO;
}

void print_usage(const char* prog) {
    std::cout << "Usage: " << prog << " --setup [options]\n\n"
              << "Generates the game's data into assets/ from your Ratchet & Clank disc image (NTSC-U SCUS-97199,\n"
              << "or PAL SCES-50916).\n"
              << "Run it from the repository's root. ./setup.sh runs it for you.\n\n"
              << "Options:\n"
              << "  --iso <path>       your disc image (default: $RAC1_ISO, then <data>/iso/rac1-ntsc-u.iso or rac1-pal.iso)\n"
              << "  --output-dir <dir> where the game's data goes, and what every other option reads and writes there (the\n"
              << "                     disc's files, the pool, the mods' builds). Default: $RAC1_ASSETS, else the folder in\n"
              << "                     assets.txt next to this program, else assets/ in the current folder. The game reads\n"
              << "                     the same: run it with RAC1_ASSETS=<dir>, or use --remember. (The generated sources,\n"
              << "                     assets/generated/src/, are a build input: they stay in the repository's assets/.\n"
              << "                     The overlay maps step still runs Python: tools/overlay_match/. docs/setup.md)\n"
              << "  --assets <dir>     the same as --output-dir (the older name)\n"
              << "  --remember         with --output-dir: write that folder into assets.txt next to this program, so that\n"
              << "                     the game finds its data there wherever it is started from\n"
              << "  --forget           remove assets.txt next to this program (the game reads assets/ again), then stop\n"
              << "  --force            regenerate files that already exist\n"
              << "  --step <step>      run one step only: elf, moby, world, flight, overlay, cache (default: all)\n"
              << "  --level <n>        with --step moby or world: that level only (0 to 18, or title)\n"
              << "  --check-iso        only check the disc image, and make the game find it\n"
              << "  --compare-disc     read every sector through the image and through the disc's files (<data>/disc/),\n"
              << "                     and compare\n"
              << "  --status           show where the data is and which parts of it are present\n"
              << "  --movie-tracks <pss>        print the sound tracks of a movie file (tools/movie_subtitles.py)\n"
              << "  --movie-audio <pss> --track <n> --wav <out.wav>\n"
              << "                     one sound track of a movie file as a 16 kHz mono WAV (for speech to text)\n"
              << "  --level-mods       compose the level mods in mods/ whose build is missing or old (with --force: all), and build\n"
              << "                     the mods' plugins (their code) likewise\n"
              << "  --mod-plugins      build the mods' plugins whose build is missing or old (with --force: all)\n"
              << "  --mod-plugin <folder>   allow and build that mod's plugin\n"
              << "  --allow-plugin <folder> allow that mod's code to be built (asked again when its code changes)\n"
              << "  --plugins-waiting  list the mods whose code you have not allowed\n"
              << "                     into <data>/generated/mods/<folder>/ (docs/mods.md, \"Level mods\")\n"
              << "  --level-mod <folder>  compose that level mod, whatever its build\n"
              << "  --pool             make the asset pool (<data>/generated/pool/: every level's moby classes, for custom-level\n"
              << "                     sessions; docs/open-engine.md) from the game's disc\n"
              << "  --pool-report      the asset pool's contents, per level and in all (made first when missing)\n"
              << "  --help, -h         show this help\n\n";
    save_cli::print_usage(std::cout, prog);
}

void print_status(const fs::path& root) {
    std::cout << "\nGame data in " << root.string() << ":\n\n";
    {
        const std::string pf = io::asset_root_pointer_file();
        std::error_code ec;
        std::cout << "  The game reads " << io::asset_root() << " (" << (io::asset_root_source() == "default" ? "the default, relative to the current folder" : io::asset_root_source())
                  << ")\n  Pointer file (--remember): " << (pf.empty() ? std::string("none (this program's folder is unknown)") : pf + (fs::exists(pf, ec) ? "" : " (none)"))
                  << "\n  The generated sources (a build input) stay in the repository's assets/generated/src/\n\n";
    }

    auto check_file = [&](const std::string& desc, const fs::path& p) {
        const bool ok = fs::exists(p);
        std::cout << "  [" << (ok ? "OK" : "MISSING") << "] " << desc << " (" << p.string() << ")\n";
    };
    auto count_dir = [&](const std::string& desc, const fs::path& p, size_t min_count) {
        size_t count = 0;
        if (fs::exists(p))
            for (auto const& e : fs::recursive_directory_iterator(p))
                if (e.is_regular_file()) ++count;
        const bool ok = count >= min_count;
        std::cout << "  [" << (ok ? "OK" : "MISSING") << "] " << desc << " (" << count << " files in " << p.string() << ")\n";
    };

    const bool pal = !fs::exists(root / GAME_ISO) && fs::exists(root / GAME_ISO_PAL);
    const fs::path link = root / (pal ? GAME_ISO_PAL : GAME_ISO);
    check_file("Disc image", fs::exists(link) || !fs::exists(root / "iso/disc-path.txt") ? link : fs::path(disc_path()));
    check_file("The disc's files", root / "disc/layout.txt");
    check_file("Boot executable", root / (pal ? "dumps/SCES_509.16" : "dumps/SCUS_971.99"));
    count_dir("Moby models and textures", root / "generated/mrp/moby", 20);
    count_dir("World geometry and textures", root / "generated/mrp/world", 20);
    check_file("The flight between planets", root / "generated/mrp/moby/flight/textures.mrpt");
    count_dir("Overlay address maps", root / "generated/overlay_map", 20);
    count_dir("The level cache (each planet's overlay tables; also made at a level's first load)", root / "generated/level_cache", 19);
    std::cout << "\n";
}

// Makes the setup find the disc again: assets/iso/rac1-ntsc-u.iso (rac1-pal.iso for the PAL disc), a link to the
// image when it is elsewhere (the game reads the disc's files; the image only with RAC1_READ_ISO=1). A file the
// player put there is never replaced. The other region's link is removed when it is broken; a live one stays (the
// setup picks among every image in assets/iso/, tools/setup.py pick_discs; disc_path() takes the one the disc's files
// were extracted from). Where a link cannot be made (Windows, without Developer Mode or the administrator's right; an exFAT or FAT32 drive),
// the image's path goes into assets/iso/disc-path.txt instead, which the setup and RAC1_READ_ISO read
// (runtime/kernel/disc.cpp).
bool link_iso(const fs::path& assets, const fs::path& iso, const KnownDisc* disc) {
    const fs::path dest = assets / game_iso(disc);
    std::error_code ec;
    const fs::path other = assets / (game_iso(disc) == GAME_ISO ? GAME_ISO_PAL : GAME_ISO);
    if (fs::is_symlink(fs::symlink_status(other, ec)) && !fs::exists(other, ec)) fs::remove(other, ec);
    const fs::path target = fs::absolute(iso);
    if (fs::exists(dest, ec) && fs::equivalent(dest, target, ec)) return true;
    if (fs::is_symlink(fs::symlink_status(dest, ec))) {
        fs::remove(dest, ec);  // (a link to another image, or a broken one)
    } else if (fs::exists(fs::symlink_status(dest, ec))) {
        std::cerr << "[setup] Note: " << dest.string() << " is another file, and the game reads that one.\n"
                  << "        To play from " << target.string() << ", move that file away and run the setup again.\n";
        return true;
    }
    fs::create_directories(dest.parent_path(), ec);
    const fs::path path_file = dest.parent_path() / "disc-path.txt";
    fs::create_symlink(target, dest, ec);
    if (ec) {
        // no link: the path in a text file (UTF-8, the program's code page: its manifest)
        std::ofstream f(path_file, std::ios::binary | std::ios::trunc);
        f << target.string() << "\n";
        if (f.flush()) {
            std::cout << "[setup] Your disc image: " << target.string() << " (noted in " << path_file.string() << ")\n";
            return true;
        }
        std::cerr << "[setup] Error: cannot create " << dest.string() << ": " << ec.message() << "\n";
        return false;
    }
    fs::remove(path_file, ec);  // (an older note of the path: the link is used now)
    std::cout << "[setup] Your disc image: " << dest.string() << "\n";
    return true;
}

// The repository's root: the directory above build/ holding this executable, else the current directory.
fs::path repo_root() {
    const fs::path exe = platform::executable_path();
    if (!exe.empty()) {
        const fs::path root = exe.parent_path().parent_path();
        if (fs::exists(root / "tools/overlay_match/overlay_match.py")) return root;
    }
    return fs::current_path();
}

// Runs a program (looked up in PATH) with its standard output discarded; returns its exit code (-1: not started).
int run_quiet(const std::vector<std::string>& args) { return platform::run_quiet(args); }

bool overlay_maps(const fs::path& assets, const std::string& iso_path, const KnownDisc* disc) {
    const fs::path tools = repo_root() / "tools/overlay_match";
    const fs::path out = assets / "generated/overlay_map";
    if (!fs::exists(tools / "overlay_match.py")) {
        std::cerr << "\n[setup] Error: " << (tools / "overlay_match.py").string() << " not found. Run the setup from the repository.\n";
        return false;
    }
    fs::create_directories(out);
    const fs::path elf = assets / "dumps" / disc->boot_file;
    const std::string py = platform::python_program();
    int r = 0;
    if (std::string(disc->region) != "NTSC-U") {
        // another region's disc: through its region table (data/regions/<serial>.txt): the game's maps, then the code
        // generators' (tools/setup.py does the same)
        const fs::path table = repo_root() / "data/regions" / (std::string(disc->serial) + ".txt");
        std::cout << " (region table)" << std::flush;
        r = run_quiet({py, (tools / "region_maps.py").string(), "apply", "--iso", iso_path, "--elf", elf.string(),
                       "--table", table.string(), "-o", out.string()});
        if (r == 0)
            r = run_quiet({py, (tools / "region_view.py").string(), "maps", "--iso", iso_path, "--table", table.string(),
                           "-o", (out / "codegen").string()});
    } else {
        // the boot module (the title and its menu) first, then each level against Veldin's (level 0)
        std::cout << " title" << std::flush;
        r = run_quiet({py, (tools / "front_match.py").string(), "--elf", elf.string(), "--iso", iso_path, "--out",
                       out.string()});
    }
    for (int lv = 1; lv <= 18 && r == 0 && std::string(disc->region) == "NTSC-U"; ++lv) {
        std::cout << " " << lv << std::flush;
        r = run_quiet({platform::python_program(), (tools / "overlay_match.py").string(), "--iso", iso_path, "--out", out.string(),
                       "--levels", std::to_string(lv)});
    }
    // the extents of the engine's data objects in each level (levelN.ext: the open engine's classification of engine
    // and own data, docs/open-engine.md); the North American disc's maps only
    if (r == 0 && std::string(disc->region) == "NTSC-U") {
        std::cout << " extents" << std::flush;
        r = run_quiet({py, (tools / "extents.py").string(), "--iso", iso_path, "--maps", out.string()});
    }
    if (r != 0) {
        std::cerr << "\n[setup] Error: the overlay matcher failed (" << (r < 0 ? platform::python_program() + " not found"
                                                                             : "exit code " + std::to_string(r)) << ").\n";
        return false;
    }
    return true;
}

// Every sector of the disc read through the image and through the extracted files (assets/disc/, tools/disc_extract.py),
// the two compared: reads of 1 to 67 sectors one after the other, so that they start and end everywhere (across two
// files, inside one, where no file is), then reads past the end, which both refuse. 0 when all are the same.
int compare_disc() {
    const uint64_t bytes = disc_size(DiscSource::Image), files_bytes = disc_size(DiscSource::Files);
    if (files_bytes == 0) {
        std::cerr << "[setup] Error: cannot read the disc's files (" << disc_files_dir() << "): run the setup to extract them\n";
        return 1;
    }
    if (bytes == 0 || bytes != files_bytes || bytes % 2048 != 0) {
        std::cerr << "[setup] Error: the image is " << bytes << " bytes, the disc's files " << files_bytes << ": extract them again\n";
        return 1;
    }
    const uint32_t sectors = static_cast<uint32_t>(bytes / 2048);
    std::vector<char> a(67 * 2048), b(67 * 2048);
    uint32_t lba = 0, reads = 0, step = 0, last_pct = 0;
    std::cout << "[setup] Comparing the disc's " << sectors << " sectors: 0%" << std::flush;
    while (lba < sectors) {
        const uint32_t n = std::min<uint32_t>(1 + (step++ * 37) % 67, sectors - lba);
        const bool ra = disc_read_from(DiscSource::Image, lba, n, a.data()), rb = disc_read_from(DiscSource::Files, lba, n, b.data());
        if (!ra || !rb || std::memcmp(a.data(), b.data(), size_t{n} * 2048) != 0) {
            std::cerr << "\n[setup] Error: sectors " << lba << " to " << lba + n - 1 << " differ (" << (ra ? "" : "the image cannot be read, ")
                      << (rb ? "" : "the files cannot be read, ") << "extract the disc again)\n";
            return 1;
        }
        lba += n;
        ++reads;
        const uint32_t pct = static_cast<uint32_t>(uint64_t{lba} * 100 / sectors);
        if (pct / 10 != last_pct / 10) std::cout << " " << pct << "%" << std::flush;
        last_pct = pct;
    }
    for (const uint32_t at : {sectors - 1, sectors, sectors + 1}) {  // (past the end: refused by both)
        if (disc_read_from(DiscSource::Image, at, 2, a.data()) || disc_read_from(DiscSource::Files, at, 2, b.data())) {
            std::cerr << "\n[setup] Error: a read past the disc's end (sector " << at << ") was not refused\n";
            return 1;
        }
    }
    std::cout << "\n[setup] The disc's files read the same as the image: " << sectors << " sectors in " << reads << " reads\n";
    return 0;
}

// orig: (host) a file read whole (empty when it cannot be read)
std::vector<uint8_t> read_file(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return {};
    return std::vector<uint8_t>((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
}

// orig: (host) --movie-tracks: the sound tracks of a movie file, "tracks 0 2 3 4 5" (none: "tracks")
int movie_tracks(const std::string& pss) {
    const std::vector<uint8_t> d = read_file(pss);
    if (d.empty()) {
        std::cerr << "[setup] Error: cannot read " << pss << "\n";
        return 1;
    }
    std::cout << "tracks";
    for (const int t : movie_hw_file_tracks(d.data(), d.size())) std::cout << " " << t;
    std::cout << "\n";
    return 0;
}

// orig: (host) --movie-audio: sound track `track` of a movie file to `wav`, 16 kHz mono s16 (the two channels mixed, a
// windowed-sinc low-pass at 7 kHz, every third sample of 48 kHz): what speech to text takes
int movie_audio(const std::string& pss, int track, const std::string& wav) {
    const std::vector<uint8_t> d = read_file(pss);
    if (d.empty()) {
        std::cerr << "[setup] Error: cannot read " << pss << "\n";
        return 1;
    }
    std::vector<int16_t> pcm48;
    if (!movie_hw_file_track(d.data(), d.size(), track, pcm48)) {
        std::cerr << "[setup] Error: " << pss << " has no sound track " << track << "\n";
        return 3;
    }
    const size_t n48 = pcm48.size() / 2;
    std::vector<float> mono(n48);
    for (size_t i = 0; i < n48; ++i) mono[i] = (static_cast<float>(pcm48[i * 2]) + static_cast<float>(pcm48[i * 2 + 1])) * 0.5f;
    constexpr int kTaps = 47;  // (odd: centred)
    float taps[kTaps];
    float sum = 0.0f;
    for (int k = 0; k < kTaps; ++k) {
        const double x = k - (kTaps - 1) / 2.0, fc = 7000.0 / 48000.0;
        const double sinc = x == 0.0 ? 2.0 * fc : std::sin(2.0 * 3.14159265358979 * fc * x) / (3.14159265358979 * x);
        const double win = 0.42 - 0.5 * std::cos(2.0 * 3.14159265358979 * k / (kTaps - 1)) + 0.08 * std::cos(4.0 * 3.14159265358979 * k / (kTaps - 1));
        taps[k] = static_cast<float>(sinc * win);
        sum += taps[k];
    }
    std::vector<int16_t> out(n48 / 3);
    for (size_t o = 0; o < out.size(); ++o) {
        const long c = static_cast<long>(o * 3);
        float acc = 0.0f;
        for (int k = 0; k < kTaps; ++k) {
            const long j = c + k - (kTaps - 1) / 2;
            if (j >= 0 && j < static_cast<long>(n48)) acc += mono[static_cast<size_t>(j)] * taps[k];
        }
        out[o] = static_cast<int16_t>(std::clamp(acc / sum, -32768.0f, 32767.0f));
    }
    std::ofstream f(wav, std::ios::binary);
    if (!f) {
        std::cerr << "[setup] Error: cannot write " << wav << "\n";
        return 1;
    }
    auto u32 = [&f](uint32_t v) { f.write(reinterpret_cast<const char*>(&v), 4); };
    auto u16 = [&f](uint16_t v) { f.write(reinterpret_cast<const char*>(&v), 2); };
    const uint32_t data = static_cast<uint32_t>(out.size() * 2);
    f.write("RIFF", 4);
    u32(36 + data);
    f.write("WAVEfmt ", 8);
    u32(16);
    u16(1);
    u16(1);
    u32(16000);
    u32(32000);
    u16(2);
    u16(16);
    f.write("data", 4);
    u32(data);
    f.write(reinterpret_cast<const char*>(out.data()), static_cast<std::streamsize>(data));
    if (!f) {
        std::cerr << "[setup] Error: cannot write " << wav << "\n";
        return 1;
    }
    std::cout << "[setup] " << wav << ": track " << track << ", " << static_cast<double>(out.size()) / 16000.0 << " s\n";
    return 0;
}

} // namespace

int run_setup(int argc, char** argv) {
    std::string iso_path;
    std::string assets_dir;  // (--output-dir; empty: io::asset_root(), the game's own choice)
    std::string step = "all", level_arg = "all";
    bool remember = false, forget = false;
    bool force = false;
    bool status_only = false;
    bool check_only = false;
    bool compare = false;
    std::string movie_tracks_of, movie_audio_of, wav;
    int track = -1;
    bool level_mods = false, mod_plugins = false, pool = false, pool_report_only = false;
    std::string mod_plugin, allow;
    bool waiting = false;
    std::string level_mod;

    if (const char* env_iso = std::getenv("RAC1_ISO")) iso_path = env_iso;

    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--setup" || a == "-s") {
            continue;
        } else if ((a == "--iso" || a == "-i") && i + 1 < argc) {
            iso_path = argv[++i];
        } else if ((a == "--output-dir" || a == "--assets" || a == "-a") && i + 1 < argc) {
            assets_dir = argv[++i];
        } else if (a == "--remember") {
            remember = true;
        } else if (a == "--forget") {
            forget = true;
        } else if (a == "--level" && i + 1 < argc) {
            level_arg = argv[++i];
        } else if (a == "--force" || a == "-f") {
            force = true;
        } else if (a == "--step" && i + 1 < argc) {
            step = argv[++i];
        } else if (a == "--status") {
            status_only = true;
        } else if (a == "--check-iso") {
            check_only = true;
        } else if (a == "--compare-disc") {
            compare = true;
        } else if (a == "--movie-tracks" && i + 1 < argc) {
            movie_tracks_of = argv[++i];
        } else if (a == "--movie-audio" && i + 1 < argc) {
            movie_audio_of = argv[++i];
        } else if (a == "--track" && i + 1 < argc) {
            track = std::atoi(argv[++i]);
        } else if (a == "--wav" && i + 1 < argc) {
            wav = argv[++i];
        } else if (a == "--level-mods") {
            level_mods = true;
        } else if (a == "--level-mod" && i + 1 < argc) {
            level_mod = argv[++i];
        } else if (a == "--pool") {
            pool = true;
        } else if (a == "--pool-report") {
            pool_report_only = true;
        } else if (a == "--mod-plugins") {
            mod_plugins = true;
        } else if (a == "--mod-plugin" && i + 1 < argc) {
            mod_plugin = argv[++i];
        } else if (a == "--allow-plugin" && i + 1 < argc) {
            allow = argv[++i];
        } else if (a == "--plugins-waiting") {
            waiting = true;
        } else if (a == "--help" || a == "-h") {
            print_usage(argv[0]);
            return 0;
        } else {
            std::cerr << "Unknown option: " << a << "\n";
            print_usage(argv[0]);
            return 1;
        }
    }
    if (step != "all" && step != "elf" && step != "moby" && step != "world" && step != "flight" &&
        step != "overlay" && step != "cache") {
        std::cerr << "Unknown step: " << step << " (elf, moby, world, flight, overlay, cache or all)\n";
        return 1;
    }
    if (level_arg != "all" && ((step != "moby" && step != "world") || (level_arg != "title" && (level_arg.empty() || level_arg.find_first_not_of("0123456789") != std::string::npos ||
                                                                                                std::atoi(level_arg.c_str()) > 18)))) {
        std::cerr << "--level needs --step moby or world, and a level from 0 to 18 (or title)\n";
        return 1;
    }
    // the data's folder, before anything reads a path (src/io/asset_paths.h): every step, the pool, the mods' builds and the
    // disc's files then go there
    if (!assets_dir.empty() && !io::asset_root_set(assets_dir)) return 1;
    // the setup's Python children (tools/overlay_match/deps.py, run by the level composition: tools/asset_root.py) read the
    // same folder; the default root leaves the environment as it is
    if (io::asset_root_source() != "default") platform::set_environment("RAC1_ASSETS", fs::absolute(io::asset_root()).string());
    if (forget) {
        std::string why;
        if (!io::asset_root_forget(why)) {
            std::cerr << "[setup] Error: " << why << "\n";
            return 1;
        }
        std::cout << "[setup] The game reads its data from assets/ in the current folder again (or RAC1_ASSETS)\n";
        return 0;
    }
    if (remember) {
        std::string why;
        if (assets_dir.empty()) {
            std::cerr << "[setup] Error: --remember needs --output-dir <dir>\n";
            return 1;
        }
        if (!io::asset_root_remember(io::asset_root(), why)) {
            std::cerr << "[setup] Error: " << why << "\n";
            return 1;
        }
        std::cout << "[setup] The game reads its data from " << io::asset_root() << " from now on (" << io::asset_root_pointer_file()
                  << "; --forget undoes it)\n";
    }

    if (!level_mod.empty()) return compose_level_mod(level_mod, true) ? 0 : 1;  // (from the player's extracted disc files: no image)
    if (pool || pool_report_only) {  // (the asset pool, from the game's disc: docs/open-engine.md)
        if (!disc_open()) {
            std::cerr << "[setup] Error: the game's disc cannot be read (./setup.sh first)\n";
            return 1;
        }
        if (pool) {
            std::string why;
            if (!pool_build(&why)) {
                std::cerr << "[setup] Error: the asset pool: " << why << "\n";
                return 1;
            }
        }
        if (pool_report_only) pool_report();
        return 0;
    }
    if (!allow.empty()) return allow_plugin(allow) ? 0 : 1;
    if (waiting) {
        for (const std::string& f : plugins_waiting()) std::cout << "waiting: " << f << "\n";  // (tools/setup.py reads these lines)
        return 0;
    }
    if (!mod_plugin.empty()) return allow_plugin(mod_plugin) && build_mod_plugin(mod_plugin, true) ? 0 : 1;  // (typed by the player)
    if (mod_plugins) return build_mod_plugins(force) ? 0 : 1;
    if (level_mods) {
        const bool levels = compose_level_mods(force);
        return build_mod_plugins(force) && levels ? 0 : 1;
    }
    if (!movie_tracks_of.empty()) return movie_tracks(movie_tracks_of);
    if (!movie_audio_of.empty()) {
        if (track < 0 || wav.empty()) {
            std::cerr << "--movie-audio needs --track <n> and --wav <out.wav>\n";
            return 1;
        }
        return movie_audio(movie_audio_of, track, wav);
    }
    const fs::path assets_path = fs::absolute(io::asset_root());
    if (status_only) {
        print_status(assets_path);
        return 0;
    }

    if (iso_path.empty()) {
        fs::path default_iso = assets_path / GAME_ISO;
        if (!fs::exists(default_iso)) default_iso = assets_path / GAME_ISO_PAL;
        if (!fs::exists(default_iso)) {
            std::cerr << "[setup] Error: no disc image given.\n"
                      << "  Run ./setup.sh, or give the path to your Ratchet & Clank ISO (NTSC-U or PAL):\n"
                      << "    " << argv[0] << " --setup --iso <path/to/game.iso>\n";
            return 1;
        }
        iso_path = default_iso.string();
    }
    iso_path = fs::absolute(iso_path).string();

    const auto val = validate_iso(iso_path);
    if (!val.valid) {
        std::cerr << "[setup] Error: " << iso_path << "\n  " << val.message << "\n";
        return 2;  // (tools/setup.py: a disc that cannot be used)
    }
    // (the setup's steps read the image they were given, not the disc's files)
    if (!disc_open(iso_path)) {
        std::cerr << "[setup] Error: cannot read " << iso_path << "\n";
        return 1;
    }
    if (compare) return compare_disc();
    const bool verbose = step == "all" || check_only;  // (tools/setup.py checks the disc once, then runs the steps one by one)
    if (verbose) {
        std::cout << "[setup] Disc image: Ratchet & Clank, " << val.disc->region << " (" << val.disc->serial << ")\n";
        if (!val.message.empty()) std::cout << "[setup] Warning: " << val.message << "\n";
    }
    if (!link_iso(assets_path, iso_path, val.disc)) return 1;
    {
        std::error_code ec;
        const fs::path old_wads = assets_path / "extracted/level_wads";
        if (fs::exists(old_wads, ec)) {
            fs::remove_all(old_wads, ec);
            fs::remove(assets_path / "extracted", ec);
        }
    }
    if (check_only) return 0;

    MappedFile iso_file(iso_path);
    if (!iso_file) {
        std::cerr << "[setup] Error: cannot read " << iso_path << "\n";
        return 1;
    }
    const auto iso_span = iso_file.span();
    fs::create_directories(assets_path);

    auto want = [&](const char* s) { return step == "all" || step == s; };
    auto begin = [](int n, const char* what) { std::cout << "[setup] [" << n << "/6] " << what << "..." << std::flush; };
    auto skip = [](int n, const char* what) { std::cout << "[setup] [" << n << "/6] " << what << ": already there\n"; };

    if (want("elf")) {
        const fs::path elf_dest = assets_path / "dumps" / val.disc->boot_file;
        if (!force && fs::exists(elf_dest)) {
            skip(1, "Boot executable");
        } else {
            begin(1, "Copying the boot executable");
            if (!extract_boot_elf(iso_span, elf_dest.string(), true, val.disc->boot_file)) {
                std::cerr << " failed\n";
                return 1;
            }
            std::cout << " done\n";
        }
    }

    // (the exporters skip, level by level, what already exists unless forced)
    if ((want("moby") || want("world") || want("flight")) && !read_draw_parameters(iso_span, *val.disc)) {
        std::cerr << "[setup] Cannot read draw parameters from the boot executable.\n";
        return 1;
    }
    if (want("world") || want("flight")) {
        std::string table;
        if (std::string(val.disc->region) != "NTSC-U") {
            std::string name = val.disc->serial;
            if (std::string(val.disc->version) != "1.00") name += std::string("-") + val.disc->version;
            table = (repo_root() / "data/regions" / (name + ".txt")).string();
        }
        if (!mrpw::read_trace_packets(table)) {
            std::cerr << "[setup] Cannot read Veldin's draw packets from the disc and region table.\n";
            return 1;
        }
    }

    if (want("moby")) {
        begin(2, "Converting the moby models and textures, level");
        if (!export_mrp_mobys(iso_span, (assets_path / "generated/mrp/moby").string(), level_arg, force)) {
            std::cerr << "\n[setup] Error: the moby export failed\n";
            return 1;
        }
        std::cout << " done\n";
    }

    if (want("world")) {
        begin(3, "Converting the world geometry and textures, level");
        if (!export_mrp_world(iso_span, (assets_path / "generated/mrp/world").string(), level_arg, force)) {
            std::cerr << "\n[setup] Error: the world export failed\n";
            return 1;
        }
        std::cout << " done\n";
    }

    if (want("flight")) {
        const fs::path moby = assets_path / "generated/mrp/moby", world = assets_path / "generated/mrp/world";
        if (!force && fs::exists(moby / "flight/textures.mrpt") && fs::exists(world / "flight/world.mrpw")) {
            skip(4, "The flight between planets");
        } else {
            begin(4, "Converting the flight between planets (the loading screen)");
            if (!export_flight(iso_span, moby.string(), world.string(), force)) {
                std::cerr << " failed\n";
                return 1;
            }
            std::cout << " done\n";
        }
    }

    if (want("overlay")) {
        const fs::path ovl = assets_path / "generated/overlay_map";
        bool present = fs::exists(ovl / "front_reloc.txt");
        const bool other = std::string(val.disc->region) != "NTSC-U";
        for (int lv = 1; lv <= 18; ++lv) {
            present = present && fs::exists(ovl / ("level" + std::to_string(lv) + ".txt"));
            if (other) present = present && fs::exists(ovl / ("codegen/level" + std::to_string(lv) + ".txt"));
        }
        if (!force && present) {
            skip(5, "Overlay address maps");
        } else {
            begin(5, "Matching each level's code to Veldin's, level");
            if (!overlay_maps(assets_path, iso_path, val.disc)) return 1;
            std::cout << " done\n";
        }
    }

    // (the overlays' tables, from the disc's files and the overlay maps: docs/formats/README.md, "The tables chunk"; a level
    // whose file is missing or stale is made again at its first load, so a step that cannot run is not an error)
    if (want("cache")) {
        begin(6, "The level cache (the overlays' tables), level");
        if (level_cache_setup_step(force)) std::cout << " done\n";
        else std::cout << "\n[setup] Warning: the level cache is not complete: the game makes each planet's at its first load\n";
    }

    if (verbose) std::cout << "[setup] The game's data is ready in " << assets_path.string() << "\n";
    return 0;
}

} // namespace rac1::setup
