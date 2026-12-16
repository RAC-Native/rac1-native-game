// orig: (none) — exercise the actual replacement index with a single test mod.
#include <game/render/texture_mods.h>
#include <runtime/kernel/mods.h>
#define STBI_ONLY_PNG
#define STB_IMAGE_IMPLEMENTATION
#include <stb_image.h>
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include <stb_image_write.h>

namespace fs = std::filesystem;
namespace rac1 {
static fs::path root;
fs::path mods_dir() { return root; }
std::vector<std::pair<std::string, fs::path>> mods_files(const char* sub) {
    std::vector<std::pair<std::string, fs::path>> files;
    if (fs::exists(root / sub))
        for (const auto& file : fs::directory_iterator(root / sub))
            files.emplace_back(file.path().filename().string(), file.path());
    return files;
}
}  // namespace rac1

int main(int argc, char** argv) {
    if (argc != 3) return 2;
    rac1::root = argv[1];
    const std::string mode = argv[2];
    using namespace rac1::texture_mods;
    enable_details(mode != "off");
    std::vector<uint32_t> input;
    for (unsigned a = 0; a <= 128; ++a) input.push_back((a << 24) | 0x121212);
    for (const char* kind : {"2d", "moby"}) {
        auto image = find(129, 1, input.data(), kind);
        if (mode == "off") {
            if (image) return 1;
            continue;
        }
        if (!image || image->w != 129 || image->h != 1 || image->mips.empty()) return 1;
        const unsigned color = mode == "override" ? 0x121212 : 0x21160b;
        for (unsigned a = 0; a <= 128; ++a)
            if (image->mips[0][a] != ((a << 24) | color)) return 1;
    }
}
