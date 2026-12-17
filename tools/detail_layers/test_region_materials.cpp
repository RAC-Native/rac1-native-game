// orig: (none) — unit tests for locale-independent JSON number parsing and safe mask paths in region_materials.cpp.
#include <game/render/region_materials.h>
#include <game/render/texture_mods.h>
#include <runtime/kernel/mods.h>

#define STBI_ONLY_PNG
#define STB_IMAGE_IMPLEMENTATION
#include <stb_image.h>

#include <clocale>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace rac1 {
bool mods_on() { return false; }
std::vector<const ModInfo*> mods_active() { return {}; }
namespace texture_mods {
bool is_explicit_override(uint64_t) { return false; }
}  // namespace texture_mods
}  // namespace rac1

namespace {

int g_fails = 0;

void check(bool ok, const char* msg) {
    if (!ok) {
        std::fprintf(stderr, "FAIL: %s\n", msg);
        ++g_fails;
    }
}

bool near(float a, float b, float eps = 1e-5f) {
    return std::fabs(a - b) <= eps;
}

void test_safe_mask_paths() {
    const std::filesystem::path base = "/tmp/fake_mod/detail/materials";
    std::filesystem::path out;

    check(rac1::region_materials::resolve_safe_mask_path(base, "masks/0123456789abcdef.png", out),
          "valid relative mask path accepted");
    check(out == base / "masks/0123456789abcdef.png", "resolved path matches base / rel");

    check(rac1::region_materials::resolve_safe_mask_path(base, "./masks/a.png", out),
          "dot-prefixed relative path accepted");
    check(out == base / "masks/a.png", "dot-prefixed path normalized cleanly");

    const char* bad[] = {
        "",
        "/",
        "/etc/passwd",
        "/tmp/fake_mod/detail/materials/masks/a.png",
        "\\Windows\\System32\\a.png",
        "C:/masks/a.png",
        "C:\\masks\\a.png",
        "..",
        "../outside.png",
        "masks/../../outside.png",
        "masks\\..\\..\\outside.png",
        "masks/../secret.png",
    };
    for (const char* p : bad) {
        std::filesystem::path bad_out;
        if (rac1::region_materials::resolve_safe_mask_path(base, p, bad_out)) {
            std::fprintf(stderr, "FAIL: unsafe mask path accepted: '%s' -> '%s'\n", p, bad_out.string().c_str());
            ++g_fails;
        }
    }
}

void test_locale_independent_manifest_and_traversal() {
    namespace fs = std::filesystem;
    const fs::path tmp = fs::temp_directory_path() / "rac1_test_region_materials";
    std::error_code ec;
    fs::remove_all(tmp, ec);
    const fs::path mod_mat = tmp / "mod" / "detail" / "materials";
    fs::create_directories(mod_mat / "masks", ec);
    fs::create_directories(mod_mat / "aux", ec);
    // Put a real file both inside masks/ and outside mod/ so check_exists=true verifies path refusal, not missing file.
    {
        std::ofstream f(mod_mat / "masks" / "0123456789abcdef.png", std::ios::binary);
        f << "stub";
    }
    {
        std::ofstream f(mod_mat / "aux" / "0123456789abcdef.png", std::ios::binary);
        f << "stub";
    }
    {
        std::ofstream f(tmp / "outside.png", std::ios::binary);
        f << "secret";
    }

    // Try switching LC_NUMERIC to a comma-decimal locale (e.g. Italian / German / French).
    const char* comma_locales[] = {
        "it_IT.UTF-8", "it_IT.utf8", "de_DE.UTF-8", "de_DE.utf8", "fr_FR.UTF-8", "fr_FR.utf8", "es_ES.UTF-8"
    };
    bool set_comma = false;
    for (const char* loc : comma_locales) {
        if (std::setlocale(LC_NUMERIC, loc) != nullptr) {
            const std::lconv* lc = std::localeconv();
            if (lc != nullptr && lc->decimal_point != nullptr && lc->decimal_point[0] == ',') {
                set_comma = true;
                std::printf("[test_region_materials] testing under comma-decimal locale: %s\n", loc);
                break;
            }
        }
    }
    if (!set_comma) {
        std::printf("[test_region_materials] note: no comma-decimal locale installed; testing in current locale\n");
    }

    const std::string manifest = R"JSON({
  "version": 1,
  "textures": {
    "0123456789abcdef": {
      "mask": "masks/0123456789abcdef.png",
      "aux": "aux/0123456789abcdef.png",
      "regions": [
        {
          "id": 1,
          "shader": {
            "roughness": 0.44,
            "specular": 1.15,
            "metallic": 0.92,
            "rim_sheen": 0.48,
            "rim_power": 2.6,
            "env_strength": 1.75,
            "normal_strength": 1.4e-1,
            "f0": 0.055,
            "fur_weight": 0.0,
            "wrap_light": 0.45,
            "aniso_strength": 0.65,
            "height_strength": 1.0
          }
        }
      ]
    },
    "1111111111111111": {
      "mask": "../../../outside.png",
      "regions": [
        { "id": 1, "shader": { "roughness": 0.5 } }
      ]
    },
    "2222222222222222": {
      "mask": "/etc/passwd",
      "regions": [
        { "id": 1, "shader": { "roughness": 0.5 } }
      ]
    },
    "3333333333333333": {
      "mask": "masks/0123456789abcdef.png",
      "aux": "../../../outside.png",
      "regions": [
        { "id": 1, "shader": { "roughness": 0.5 } }
      ]
    }
  }
})JSON";

    std::vector<rac1::region_materials::ParsedTexture> parsed;
    std::string err;
    check(rac1::region_materials::parse_manifest_text(manifest, mod_mat, parsed, &err, true),
          "manifest parses cleanly under comma-decimal locale");
    check(parsed.size() == 1, "only the confined relative-path texture is accepted (3 unsafe paths rejected)");
    if (parsed.size() == 1) {
        const auto& pt = parsed[0];
        check(pt.hash == 0x0123456789abcdefULL, "texture hash parsed");
        check(pt.aux_path == mod_mat / "aux/0123456789abcdef.png", "aux path resolved cleanly");
        check(pt.max_region_id == 1 && pt.entries.size() == 2 && pt.has_entry[1] == 1, "region 1 present");
        const auto& e = pt.entries[1];
        check(near(e.p0[0], 0.44f), "roughness 0.44 parsed under comma locale");
        check(near(e.p0[1], 1.15f), "specular 1.15 parsed under comma locale");
        check(near(e.p0[2], 0.92f), "metallic 0.92 parsed under comma locale");
        check(near(e.p0[3], 0.48f), "rim_sheen 0.48 parsed under comma locale");
        check(near(e.p1[0], 2.6f), "rim_power 2.6 parsed under comma locale");
        check(near(e.p1[1], 1.75f), "env_strength 1.75 parsed under comma locale");
        check(near(e.p1[2], 0.14f), "normal_strength 1.4e-1 parsed under comma locale");
        check(near(e.p1[3], 0.055f), "f0 0.055 parsed under comma locale");
        check(near(e.p2[0], 0.0f), "fur_weight 0.0 parsed");
        check(near(e.p2[1], 0.45f), "wrap_light 0.45 parsed");
        check(near(e.p2[2], 0.65f), "aniso_strength 0.65 parsed");
        check(near(e.p2[3], 1.0f), "height_strength 1.0 parsed");
    }

    // Invalid JSON numbers must be rejected cleanly.
    const char* bad_nums[] = {
        R"({"version": 1, "textures": {"0123456789abcdef": {"mask": "masks/0123456789abcdef.png", "regions": [{"id": 1, "shader": {"roughness": 0,44}}]}}})",
        R"({"version": 1, "textures": {"0123456789abcdef": {"mask": "masks/0123456789abcdef.png", "regions": [{"id": 1, "shader": {"roughness": .5}}]}}})",
        R"({"version": 1, "textures": {"0123456789abcdef": {"mask": "masks/0123456789abcdef.png", "regions": [{"id": 1, "shader": {"roughness": 01.5}}]}}})",
        R"({"version": 1, "textures": {"0123456789abcdef": {"mask": "masks/0123456789abcdef.png", "regions": [{"id": 1, "shader": {"roughness": 1.}}]}}})",
    };
    for (const char* bad_json : bad_nums) {
        std::vector<rac1::region_materials::ParsedTexture> dummy;
        std::string berr;
        check(!rac1::region_materials::parse_manifest_text(bad_json, mod_mat, dummy, &berr, false),
              "invalid JSON number syntax rejected");
    }

    std::setlocale(LC_NUMERIC, "C");
    fs::remove_all(tmp, ec);
}

}  // namespace

int main() {
    test_safe_mask_paths();
    test_locale_independent_manifest_and_traversal();
    if (g_fails != 0) {
        std::fprintf(stderr, "test_region_materials: %d failure(s)\n", g_fails);
        return 1;
    }
    std::printf("[test_region_materials] PASS\n");
    return 0;
}
