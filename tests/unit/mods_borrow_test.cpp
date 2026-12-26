// What a mod borrows from another of the player's games (runtime/kernel/mods_borrow.h): the mods folder, a Going Commando disc and
// the player's folders all made here, the textures asked for as the renderer does. mods_start runs once in a program, so one case a run:
//   mods_borrow_test <scratch folder> there | missing | wrong
#define STB_IMAGE_IMPLEMENTATION
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include <stb_image.h>
#include <stb_image_write.h>

#include <game/render/texture_mods.h>
#include <platform/platform.h>
#include <runtime/kernel/mods.h>

#include <tests/games/made_disc.h>  // (the engine's)

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using namespace rac1;

namespace {
int g_failed = 0;
void check(bool ok, const char* what) {
    std::printf("%s: %s\n", what, ok ? "ok" : "BAD");
    g_failed += ok ? 0 : 1;
}
void set(const char* name, const std::string& value) {
#ifdef _WIN32
    _putenv_s(name, value.c_str());
#else
    setenv(name, value.c_str(), 1);
#endif
}

constexpr uint32_t kSide = 32;
uint8_t texel(uint32_t i) { return static_cast<uint8_t>(i * 7 + i / kSide); }
uint32_t colour(uint32_t i) { return 0x80000000u | i * 0x010203u; }
// The palette's place of a texel's colour: the GS's CSM1 order (bits 3 and 4 swapped)
uint32_t place(uint32_t i) { return (i & 0xe7u) | (i & 8u) << 1 | (i & 16u) >> 1; }

// Going Commando's level 5 with one moby texture, 32 x 32 (the engine's tests/borrow has all the games')
void make_disc(const fs::path& path) {
    using made::Bytes;
    using made::put32;
    Bytes texels(kSide * kSide);
    for (uint32_t i = 0; i < texels.size(); ++i) texels[i] = texel(i);
    Bytes wad(16);  // (packed: literals alone)
    std::memcpy(wad.data(), "WAD", 3);
    for (size_t i = 0; i < texels.size(); i += 256) {
        wad.push_back(0);
        wad.push_back(256 - 18);
        wad.insert(wad.end(), texels.begin() + static_cast<std::ptrdiff_t>(i), texels.begin() + static_cast<std::ptrdiff_t>(i + 256));
    }
    const auto packed = static_cast<uint32_t>(wad.size());
    std::memcpy(&wad[3], &packed, 4);
    Bytes gs(1024);
    for (uint32_t i = 0; i < 256; ++i) put32(gs, 4 * i, colour(i));
    Bytes index(0x100);
    put32(index, 0x38, 1);
    put32(index, 0x3c, 0xe0);
    put32(index, 0xe4, kSide | kSide << 16);
    put32(index, 0xe8, 1);
    put32(index, 0xec, 0xffffffffu);
    put32(index, 0x88, packed);
    put32(index, 0x8c, static_cast<uint32_t>(texels.size()));
    Bytes file(0x80);
    const auto add = [&](size_t pair, const Bytes& b) {
        put32(file, 8 * pair, static_cast<uint32_t>(file.size()));
        put32(file, 8 * pair + 4, static_cast<uint32_t>(b.size()));
        file.insert(file.end(), b.begin(), b.end());
        file.resize((file.size() + 15) & ~size_t{15});
    };
    add(1, index);
    add(2, gs);
    add(9, wad);
    file.resize((file.size() + made::kSector - 1) / made::kSector * made::kSector);
    Bytes level(made::kSector);
    put32(level, 0, 0x60);
    put32(level, 0x10, 1);
    put32(level, 0x14, static_cast<uint32_t>(file.size() / made::kSector));
    level.insert(level.end(), file.begin(), file.end());
    made::Disc d("SCUS_972.68", "1.00");
    d.put_file(2000, level, "LEVEL5.WAD");
    d.put_file(1999, Bytes(4), "LEVELS.TXT");
    d.save(path);
}

std::vector<uint32_t> original(uint32_t n) { return std::vector<uint32_t>(16, n); }
std::string name(uint32_t n) {
    char s[17];
    std::snprintf(s, sizeof s, "%016llx", static_cast<unsigned long long>(texture_mods::hash(4, 4, original(n).data())));
    return s;
}
void write(const fs::path& path, const std::string& text) {
    fs::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary) << text;
}
void png(const fs::path& path) {
    fs::create_directories(path.parent_path());
    const std::vector<uint32_t> px(64, 0xff112233u);
    stbi_write_png(path.string().c_str(), 8, 8, 4, px.data(), 32);
}
const ModInfo* mod(const std::string& folder) {
    for (const ModInfo& m : mods_list())
        if (m.folder == folder) return &m;
    return nullptr;
}
bool borrowed(uint32_t n) {
    const auto img = texture_mods::find(4, 4, original(n).data(), nullptr);
    if (img == nullptr || img->w != kSide || img->h != kSide || img->mips.size() != 6 || !img->opaque) return false;
    for (uint32_t i = 0; i < kSide * kSide; ++i) {
        const uint8_t t = texel(i);
        if (img->mips[0][i] != colour(place(t))) return false;
    }
    return true;
}
uint32_t width(uint32_t n) {
    const auto img = texture_mods::find(4, 4, original(n).data(), nullptr);
    return img == nullptr ? 0 : img->w;
}
}  // namespace

int main(int argc, char** argv) {
    if (argc != 3) return 2;
    const std::string which = argv[2];
    const fs::path top = fs::absolute(argv[1]) / which;
    fs::remove_all(top);
    fs::create_directories(top / "home");
    for (const char* v : {"HOME", "XDG_CONFIG_HOME", "XDG_DATA_HOME", "APPDATA", "LOCALAPPDATA", "USERPROFILE"}) set(v, (top / "home").string());
    for (const char* g : {"RAC1", "RAC2", "RAC3", "DL"})
        for (const char* v : {"_ISO", "_GAME_DIR"}) set((std::string(g) + v).c_str(), "none");
    const fs::path mods = top / "mods";
    set("RAC1_MODS_DIR", mods.string());
    set("RAC1_MODS", "1");
    const std::string borrow = R"("borrows": {"crate": {"from": ["rac2:5:texture:moby.0"]REQUIRED}}, "textures": {)";
    const auto manifest = [&](int priority, bool required, const std::string& textures) {
        std::string s = "{\"priority\": " + std::to_string(priority) + ", " + borrow + textures + "}}";
        return s.replace(s.find("REQUIRED"), 8, required ? ", \"required\": true" : "");
    };
    const auto takes = [](uint32_t n) { return "\"" + name(n) + "\": \"crate\""; };
    // two mods that borrow, one between them in the load order with PNGs of its own
    write(mods / "a" / "mod.json", manifest(2, true, takes(1) + ", " + takes(2) + ", " + takes(3)));
    png(mods / "a" / "textures" / (name(3) + ".png"));  // (its own PNG of the same texture: the PNG)
    write(mods / "b" / "mod.json", "{\"priority\": 1}");
    png(mods / "b" / "textures" / (name(2) + ".png"));
    png(mods / "b" / "textures" / (name(4) + ".png"));
    write(mods / "c" / "mod.json", manifest(0, false, takes(4) + ", " + takes(5)));
    const fs::path cache = platform::data_dir() / "borrowed";

    if (which == "there") {
        make_disc(top / "gc.iso");
        set("RAC2_ISO", (top / "gc.iso").string());
        mods_start(true);
        check(mod("a")->active && mod("a")->borrow_wait.empty() && mod("c")->active, "the mods are on");
        check(borrowed(1), "a texture of the other game, its colours");
        check(borrowed(2), "before a later mod's PNG");
        check(width(3) == 8, "after the same mod's PNG");
        check(width(4) == 8, "after an earlier mod's PNG");
        check(borrowed(5), "a second mod's");
        check(width(6) == 0, "a texture nobody replaces");
        size_t kept = 0;
        for (const auto& e : fs::recursive_directory_iterator(cache)) kept += e.is_regular_file();
        check(kept == 1, "kept in the player's data folder");
        size_t in_mods = 0;
        for (const auto& e : fs::recursive_directory_iterator(mods)) in_mods += e.is_regular_file();
        check(in_mods == 6, "nothing written in the mods");
    } else if (which == "missing") {
        mods_start(true);
        check(!mod("a")->active && mod("a")->enabled && mod("a")->borrow_wait == "Needs Going Commando", "a mod that needs it is off, with why");
        check(mod("c")->active && mod("c")->borrow_wait.empty(), "one that can do without is on");
        check(width(1) == 0 && width(3) == 0 && width(5) == 0, "the original's textures stay");
        check(width(2) == 8 && width(4) == 8, "the other mod's PNGs are there");
        check(!mods_restart_pending(), "no restart asked for");
        check(!fs::exists(cache), "nothing written");
    } else if (which == "wrong") {
        const char* bad[] = {R"({"borrows": 5})",
                             R"({"borrows": {"x": {"from": ["rac2:5:texture:moby.0"]}}, "textures": []})",
                             R"({"borrows": {"x": {"from": ["rac2:5:texture:moby.0"]}}, "textures": {"12": "x"}})",
                             R"({"borrows": {"x": {"from": ["rac2:5:texture:moby.0"]}}, "textures": {"0123456789abcdef": "y"}})",
                             R"({"borrows": {"x": {"from": ["rac2:5:texture:moby.0"]}}, "textures": {"0123456789abcdef": 1}})"};
        for (size_t i = 0; i < std::size(bad); ++i) write(mods / ("w" + std::to_string(i)) / "mod.json", bad[i]);
        write(mods / "plain" / "mod.json", R"({"textures": "a word of its own"})");
        mods_start(true);
        bool refused = true;
        for (size_t i = 0; i < std::size(bad); ++i) {
            const ModInfo* m = mod("w" + std::to_string(i));
            if (m->active || m->error.empty()) refused = false;
            std::printf("  %s\n", m->error.c_str());
        }
        check(refused, "manifests written wrong, not loaded, with why");
        check(mod("plain")->active && !mod("plain")->borrows, "a mod that borrows nothing is as before");
    } else {
        return 2;
    }
    fs::remove_all(top);
    return g_failed == 0 ? 0 : 1;
}
