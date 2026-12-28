// See progress.h. The file, the planets reached and the time are the engine's (rac/progress/progress.h); here, this game's planets.
#include "progress.h"

#include <platform/platform.h>
#include <rac/progress/progress.h>

#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <memory>

namespace rac1::progress {
namespace {

// Each level's planet (the disc's level numbers). Veldin counts once for its two levels.
constexpr ::rac::progress::Planet kLevels[19] = {
    {"veldin", "Veldin"},     {"novalis", "Novalis"},   {"aridia", "Aridia"},      {"kerwan", "Kerwan"},
    {"eudora", "Eudora"},     {"rilgar", "Rilgar"},     {"blarg", "Blarg Station"}, {"umbris", "Umbris"},
    {"batalia", "Batalia"},   {"gaspar", "Gaspar"},     {"orxon", "Orxon"},        {"pokitaru", "Pokitaru"},
    {"hoven", "Hoven"},       {"gemlik", "Gemlik Base"}, {"oltanis", "Oltanis"},    {"quartu", "Quartu"},
    {"kalebo", "Kalebo III"}, {"drek_fleet", "Drek's Fleet"}, {"veldin", "Veldin"},
};

std::unique_ptr<::rac::progress::Progress> g_progress;

}  // namespace

void start(bool headless) {
    std::filesystem::path path;
    if (const char* e = std::getenv("RAC1_PROGRESS"); e != nullptr) {
        if (std::strcmp(e, "0") != 0) path = e;
    } else if (!headless) {
        if (const std::filesystem::path d = platform::data_dir(); !d.empty()) path = d / "progress.json";
    }
    if (path.empty()) return;
    // (the file's write off the game's thread: a slow disc or a scanner made that frame late.
    // RAC1_PERF_PROGRESS_THREAD=0: on it, as before)
    const char* const e = std::getenv("RAC1_PERF_PROGRESS_THREAD");
    ::rac::progress::Config config;
    config.path = path;
    config.levels = kLevels;
    config.threaded = e == nullptr || std::atoi(e) != 0;
    g_progress = std::make_unique<::rac::progress::Progress>(config);
}

void finish() {
    if (g_progress != nullptr) g_progress->finish();
}

void frame(int level, bool title, bool exiting) {
    if (g_progress != nullptr) g_progress->frame(exiting ? -1 : level, title);
}

}  // namespace rac1::progress
