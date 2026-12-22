// Short fur on Ratchet (fur.h).
#include <game/render/fur.h>

#include <platform/platform.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <string>

namespace rac1::fur {
namespace {

// orig: (none) — enhancement: a groom's file
rac::fur::Groom load(const char* name) {
    const char* dir = std::getenv("RAC1_FUR_DIR");
    const std::string path = std::string(dir != nullptr ? dir : "data/fur") + "/" + name;
    rac::fur::Groom g;
    std::FILE* f = platform::open_file(path, "rb");
    if (f == nullptr) {
        std::fprintf(stderr, "[fur] no %s\n", path.c_str());
        return g;
    }
    std::string text, error;
    char buf[4096];
    for (size_t n; (n = std::fread(buf, 1, sizeof buf, f)) > 0;) text.append(buf, n);
    std::fclose(f);
    if (!rac::fur::Groom::parse(text, g, error)) std::fprintf(stderr, "[fur] %s: %s\n", path.c_str(), error.c_str());
    else std::printf("[fur] %s: %zu guides, up to %g units\n", path.c_str(), g.guides().size(), static_cast<double>(g.max_length()));
    return g;
}

}  // namespace

// orig: (none) — enhancement (fur.h)
const Settings& settings() {
    static const Settings s = [] {
        Settings r;
        const char* v = std::getenv("RAC1_FUR");
        r.on = v != nullptr && std::atoi(v) != 0;
        if ((v = std::getenv("RAC1_FUR_LENGTH")) != nullptr) r.length = std::clamp(static_cast<float>(std::atof(v)), 0.0f, 10.0f);
        if ((v = std::getenv("RAC1_FUR_SHELLS")) != nullptr) r.most = std::clamp(std::atoi(v), 4, 64);
        if ((v = std::getenv("RAC1_FUR_LOOK")) != nullptr) {
            rac::fur::Look l;
            if (std::sscanf(v, "%f %f %f %f %f", &l.cell, &l.lean, &l.root, &l.tip, &l.vary) == 5 && l.cell >= 1.0f) r.look = l;
            else std::fprintf(stderr, "[fur] RAC1_FUR_LOOK is \"cell lean root tip vary\"\n");
        }
        return r;
    }();
    return s;
}

// orig: (none) — enhancement (fur.h)
const rac::fur::Groom* groom_of(int o_class) {
    if (!settings().on || o_class != 0) return nullptr;
    static const rac::fur::Groom hero = load("hero.txt");
    return hero.empty() ? nullptr : &hero;
}

}  // namespace rac1::fur
