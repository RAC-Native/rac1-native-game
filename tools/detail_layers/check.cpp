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
        if (image->generated != (mode == "on")) return 1;
        const unsigned color = mode == "override" ? 0x121212 : 0x21160b;
        for (unsigned a = 0; a <= 128; ++a)
            if (image->mips[0][a] != ((a << 24) | color)) return 1;
    }
    // Synthetic atlas: first cell red with transparent blue padding,
    // second cell solid green. No cross-cell or transparent colour bleed.
    for (unsigned k = 2; k <= 8; ++k) {
        auto atlas = std::make_shared<Image>();
        atlas->w = 2*k;
        atlas->h = k;
        auto& pixels = atlas->mips.emplace_back(2*k*k, 0x8000ff00);
        for (unsigned y = 0; y < k; ++y)
            for (unsigned x = 0; x < k; ++x)
                pixels[y*2*k + x] = x == 0 ? 0x00ff0000 : 0x800000ff;
        if (prefilter_2d(atlas, 2, 1, 1) != atlas) return 1;
        atlas->generated = true;
        if (prefilter_2d(atlas, 2, 1, k) != atlas) return 1;
        for (unsigned s = 1; s < k; ++s) {
            auto result = prefilter_2d(atlas, 2, 1, s);
            if (result->w != 2*s || result->h != s || result->opaque) return 1;
            for (unsigned i = 0; i < 2*s*s; ++i) {
                const auto pixel = result->mips[0][i];
                if (i % (2*s) < s) {
                    if ((pixel & 0xffffff) != 255 || !(pixel >> 24)) return 1;
                } else if (pixel != 0x8000ff00) return 1;
            }
        }
    }
}
