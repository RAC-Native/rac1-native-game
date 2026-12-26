// The replacement textures' bound (src/game/render/texture_mods.cpp, trim): with 1 MB allowed, every replacement asked for is its
// PNG's, first time or again, one a caller holds stays as it was, and those alive stay under the limit.
#define STB_IMAGE_IMPLEMENTATION
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include <stb_image.h>
#include <stb_image_write.h>

#include <game/render/texture_mods.h>
#include <runtime/kernel/mods.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace {
std::vector<std::pair<std::string, std::filesystem::path>> g_files;
}
// (the mods' folder, none here)
namespace rac1 {
std::filesystem::path mods_dir() { return {}; }
std::vector<std::pair<std::string, std::filesystem::path>> mods_files(const char* sub) {
    return std::string(sub) == "textures" ? g_files : std::vector<std::pair<std::string, std::filesystem::path>>{};
}
std::vector<BorrowedTexture> mods_borrowed_textures() { return {}; }
}  // namespace rac1

int main() {
    using namespace rac1;
#ifdef _WIN32
    _putenv_s("RAC1_TEX_MODS_MB", "1");
#else
    setenv("RAC1_TEX_MODS_MB", "1", 1);
#endif
    const std::filesystem::path dir = std::filesystem::temp_directory_path() / "rac1_texture_mods_test";
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir);
    constexpr uint32_t kN = 40, kSize = 128;  // (a replacement: 128 x 128 and its mips, 85 KB)
    const auto original = [](uint32_t i) { return std::vector<uint32_t>(16, i + 1); };
    for (uint32_t i = 0; i < kN; ++i) {
        char name[32];
        std::snprintf(name, sizeof name, "%016llx.png", static_cast<unsigned long long>(texture_mods::hash(4, 4, original(i).data())));
        const std::vector<uint32_t> px(kSize * kSize, 0xff000000u | i * 5);
        const std::string path = (dir / name).string();
        if (stbi_write_png(path.c_str(), kSize, kSize, 4, px.data(), kSize * 4) == 0) return std::printf("cannot write %s\n", path.c_str()), 1;
        g_files.emplace_back(name, dir / name);
    }
    int wrong = 0;
    size_t most = 0;
    std::map<uint32_t, std::weak_ptr<const texture_mods::Image>> alive;
    std::shared_ptr<const texture_mods::Image> held;
    for (uint32_t k = 0; k < 6 * kN; ++k) {
        const uint32_t i = k % 7 == 0 ? 3 : k * 11 % kN;  // (one asked for often)
        const auto img = texture_mods::find(4, 4, original(i).data(), nullptr);
        const bool ok = img != nullptr && img->w == kSize && img->h == kSize && img->mips.size() == 8 && img->mips.front().front() == (0x80000000u | i * 5) &&
                        img->mips.back().front() == (0x80000000u | i * 5);
        wrong += ok ? 0 : 1;
        if (i == 5 && held == nullptr) held = img;
        alive[i] = img;
        size_t bytes = 0;
        for (const auto& [j, w] : alive)
            if (const auto m = w.lock(); m != nullptr && m != held)
                for (const auto& mip : m->mips) bytes += mip.size() * 4;
        most = std::max(most, bytes);
    }
    wrong += held != nullptr && held->mips.front().back() == (0x80000000u | 25u) ? 0 : 1;
    const uint32_t none = 0;
    wrong += texture_mods::find(1, 1, &none, nullptr) == nullptr ? 0 : 1;
    wrong += texture_mods::replaced_count() == kN ? 0 : 1;
    std::filesystem::remove_all(dir);
    const bool ok = wrong == 0 && most <= (1u << 20);
    std::printf("replacement textures: %u asked for, %d wrong, at most %zu KB held (1024 allowed): %s\n", 6 * kN, wrong, most >> 10, ok ? "ok" : "BAD");
    return ok ? 0 : 1;
}
