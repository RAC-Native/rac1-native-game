// orig: (none) — offline detail generation from the player's own texture dump.
#include <rac/skin/skin.h>
#define STBI_ONLY_PNG
#define STBI_MAX_DIMENSIONS 1024
#define STB_IMAGE_IMPLEMENTATION
#include <stb_image.h>
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include <stb_image_write.h>

#include <bit>
#include <cstring>
#include <set>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <stdexcept>

namespace fs = std::filesystem;
using namespace rac::skin;
static_assert(std::endian::native == std::endian::little);

// Dumped PNGs already carry alpha 0..255. Only the hash uses GS alpha.
static bool decode(const fs::path& path, Image& image, std::string& error) {
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    if (!in || in.tellg() <= 0 || in.tellg() > 16 * 1024 * 1024) {
        error = "missing or oversized file " + path.string();
        return false;
    }
    std::vector<unsigned char> data(static_cast<size_t>(in.tellg()));
    in.seekg(0);
    if (!in.read(reinterpret_cast<char*>(data.data()), data.size())) return error = "read failed", false;
    int w, h, n;
    auto* rgba = stbi_load_from_memory(data.data(), static_cast<int>(data.size()), &w, &h, &n, 4);
    if (!rgba) return error = "invalid PNG or dimensions above 1024 in " + path.string(), false;
    image.w = w;
    image.h = h;
    image.rgba.resize(size_t(w) * h);
    std::memcpy(image.rgba.data(), rgba, image.rgba.size() * 4);
    stbi_image_free(rgba);
    return true;
}

static uint64_t original_hash(const Image& image) {
    // Same word-wise FNV as texture_mods::hash, with the loader's 8-to-7 bit conversion.
    uint64_t hash = 14695981039346656037ull;
    auto mix = [&](uint32_t x) { hash = (hash ^ x) * 1099511628211ull; };
    mix(image.w);
    mix(image.h);
    for (auto pixel : image.rgba) {
        const auto a = ((pixel >> 24) * 128u + 127u) / 255u;
        mix((pixel & 0xffffffu) | (a << 24));
    }
    return hash;
}

static void generate(const fs::path& recipe, const fs::path& dump, const fs::path& output) {
    std::ifstream file(recipe / "skin.json", std::ios::binary);
    if (!file) throw std::runtime_error("missing skin.json");
    std::string json{std::istreambuf_iterator<char>(file), {}}, error;
    Skin skin;
    if (!parse_skin(json, skin, error)) throw std::runtime_error(error);
    if (!skin.for_game("rac1") || skin.textures.empty()) throw std::runtime_error("no recipes for this game");
    skin.dir = recipe;
    skin.id = "details";
    Catalog catalog("rac1", decode);
    const auto textures = output / "detail" / "textures";
    fs::create_directories(textures);
    std::set<uint64_t> seen;
    for (const auto& r : skin.textures) {
        if (r.layers.empty() || !r.png.empty() || !r.diff.empty() || !r.recolour.empty() || !seen.insert(r.texture).second)
            throw std::runtime_error("expected unique detail recipes only");
        char name[21];
        std::snprintf(name, sizeof name, "%016llx.png", static_cast<unsigned long long>(r.texture));
        Image original;
        if (!decode(dump / name, original, error)) throw std::runtime_error(error);
        if (original_hash(original) != r.texture) throw std::runtime_error(std::string("original hash mismatch: ") + name);
        if (original.w * r.scale > 1024 || original.h * r.scale > 1024) throw std::runtime_error("output exceeds 1024");
        const auto result = catalog.texture(skin, r.texture, &original);
        if (!result) {
            for (const auto& line : catalog.take_log()) std::cerr << line << '\n';
            throw std::runtime_error("composition failed");
        }
        std::ofstream png(textures / name, std::ios::binary);
        auto write = [](void* ctx, void* data, int bytes) {
            static_cast<std::ofstream*>(ctx)->write(static_cast<char*>(data), bytes);
        };
        if (!stbi_write_png_to_func(write, &png, result->w, result->h, 4, result->rgba.data(), result->w * 4))
            throw std::runtime_error("encoding failed");
        png.close();
        if (!png) throw std::runtime_error("writing texture failed");
        catalog.forget_textures();
    }
    std::ofstream manifest(output / "mod.json");
    manifest << R"({"name":"Local detail layers","description":"Enable Detail layers in Display and restart."})";
    manifest.close();
    if (!manifest) throw std::runtime_error("writing manifest failed");
}

int main(int argc, char** argv) {
    if (argc != 4) {
        std::cerr << "usage: rac1-details RECIPE_FOLDER DUMP_TEXTURES NEW_MOD_FOLDER\n";
        return 2;
    }
    try {
        fs::path out(argv[3]);
        if (!fs::create_directory(out)) throw std::runtime_error("use a new mod folder");
        try {
            generate(argv[1], argv[2], out);
        } catch (...) {
            fs::remove_all(out);
            throw;
        }
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
