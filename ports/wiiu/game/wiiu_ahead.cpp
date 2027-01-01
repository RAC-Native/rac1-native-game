// wiiu_ahead.cpp: the next level's files read while its flight, its cards and its movies play
//
// ((2026-12-30) Daino: some loads are really slow) On the way to Novalis the picture stood still for 11 s in all, on the way to Kerwan for 14: most of it the
// SD card, ~20 MB a second, read on the main thread at the moment each file was needed - the level's sound banks and voices whole (39 MB) before
// the flight had shown a picture, its data (19 MB) at the flight's first one, its characters (18 MB) once it was over. The level is known before any of
// it: from then on a thread of core 0 reads them, below everything the game does, while the flight (11 s), the cards or the movies play.
// Nothing of the game's state is touched here: its own reads happen where they always did, and find the bytes in memory, or on their way. What is made
// of the files alone is made here too, once they are read: the level's core unpacked (wiiu_unpack.cpp), its characters' classes and textures and the
// flight's (mrp_moby_renderer.cpp); the main thread takes them when their turn comes.
//
// RAC1_WIIU_AHEAD, bits (default 123: all but 4; 0: every file read when it is asked for, as before): 1 the level's data (levels/levelNN/data.wad), 16 its
// world (generated/mrp/world/levelN/world.mrpw), 2 its characters (generated/mrp/moby/levelN/files.pack; the armours' and the flight's packs, once), 8 what
// its restored content reads from another level (cut_content.cpp), 4 its sound banks and voices (levels/levelNN/hdr.pack), last, once there is room for
// them; 32 its characters made, 64 its core unpacked.
// A level mod's level and a session's own memory: as before.
#include <ports/wiiu/game/wiiu_pack.h>
#include "wiiu_ahead.h"

#include <cstdio>
#include <cstdlib>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include <coreinit/thread.h>

#include <game/enhance/cut_content.h>
#include <game/render/mrp_moby_renderer.h>
#include <game/render/mrp_world_assets.h>
#include <host/level_slots.h>
#include <runtime/kernel/disc.h>
#include <platform/pinned_thread.h>
#include <platform/platform.h>
#include <io/asset_paths.h>

#if defined(RAC1_NET_LOBBY)
#include <game/net/net_play.h>
#endif

namespace rac1 {
namespace {
int parts() {
    static const int v = std::getenv("RAC1_WIIU_AHEAD") != nullptr ? std::atoi(std::getenv("RAC1_WIIU_AHEAD")) : 123;
    return v;
}
// (as the renderers name them)
std::string mobys_dir() { return std::getenv("RAC1_MRP_DIR") != nullptr ? std::getenv("RAC1_MRP_DIR") : io::asset_path("generated/mrp/moby"); }
std::string worlds_dir() { return std::getenv("RAC1_MRPW_DIR") != nullptr ? std::getenv("RAC1_MRPW_DIR") : io::asset_path("generated/mrp/world"); }
PinnedThread g_thread;
std::atomic<bool> g_stop{false};
std::string g_data;        // (the level's data.wad, while it is planned or kept)
bool g_may_wait = false;  // (not in a session)
int g_waits = 0;          // (the frames waited)
constexpr int kPriority = 28;
constexpr std::uint64_t kRoom = 96ull << 20;  // (left to the game, whatever is made here)
void as_ever() { OSSetThreadPriority(OSGetCurrentThread(), kPriority); }  // (after wiiu_ahead_hurry)

// (what is let go: destroyed one after another by a thread that ends when there is no more; before what is made ahead, which wants the memory)
struct LetGo {
    std::mutex m;
    std::vector<std::shared_ptr<void>> all;
    bool runs = false;
    PinnedThread thread;
} g_let_go;
}  // namespace

bool wiiu_ahead_makes() { return (parts() & 32) != 0 && !pack::enabled(); }

void wiiu_ahead_hurry() { g_thread.set_priority(15); }

void wiiu_let_go(std::shared_ptr<void> what) {
    std::scoped_lock lock(g_let_go.m);
    g_let_go.all.push_back(std::move(what));
    if (g_let_go.runs) return;
    if (g_let_go.thread.joinable()) g_let_go.thread.join();  // (it has ended, or is about to: it takes the lock no more)
    g_let_go.runs = g_let_go.thread.start(0, 27, "rac1 lets go", [] {
        for (;;) {
            std::shared_ptr<void> one;
            {
                std::scoped_lock lock(g_let_go.m);
                if (g_let_go.all.empty()) {
                    g_let_go.runs = false;
                    return;
                }
                one = std::move(g_let_go.all.back());
                g_let_go.all.pop_back();
            }
        }
    }, 64u * 1024u);
    if (!g_let_go.runs) g_let_go.all.clear();  // (no thread: here)
}

void wiiu_ahead(int level) {
    if (parts() == 0) return;
    if (g_thread.joinable()) {  // (the level before's: its banks were still waiting for room, or it was left again at once)
        g_stop = true;
        g_thread.join();
        g_stop = false;
    }
    g_data.clear();
    g_waits = 0;
    const bool own = level >= 0 && level < 19 && disc_source() == DiscSource::Files && !(level_slots_on() && level_slots_story_to(level));
    if (!own) {
        rac::platform::ahead_plan("", {}, {});
        return;
    }
    char name[32];
    std::snprintf(name, sizeof name, "levels/level%02d/", level);
    const std::string folder = (std::filesystem::path(disc_files_dir()) / std::filesystem::path(name)).string();
    std::vector<std::filesystem::path> data, banks;
    if ((parts() & 1) != 0) data.push_back(g_data = folder + "data.wad");
    const std::string dir = "/level" + std::to_string(level);
    if ((parts() & 16) != 0) data.push_back(worlds_dir() + dir + "/world.mrpw");
    if ((parts() & 2) != 0) data.push_back(mobys_dir() + dir + "/files.pack");
    if ((parts() & 4) != 0) banks.push_back(folder + "hdr.pack");
#if defined(RAC1_NET_LOBBY)
    g_may_wait = !mp::net_play_active();
#else
    g_may_wait = true;
#endif
    const bool files = rac::platform::ahead_plan(folder, data, banks), more = (parts() & 8) != 0;
    if (!files && !more) return;
    g_thread.start(0, kPriority, "rac1 reads ahead", [level, n = data.size(), more, core = g_data] {  // (1 MB of stack: a level's core is unpacked on it)
        for (size_t i = 0; i < n; ++i) rac::platform::ahead_read(g_stop);
        if ((parts() & 2) != 0)
            for (const char* small : {"/armor", "/flight"}) rac::platform::ahead_small(mobys_dir() + small, g_stop);
        const auto room = [](std::uint64_t mb) { return rac::platform::memory_left() > kRoom + (mb << 20); };
        if ((parts() & 64) != 0 && !core.empty() && room(64)) wiiu_unpack_ahead(core, g_stop), as_ever();
        if (wiiu_ahead_makes() && room(64)) {
            mrp_moby_level_ahead(level, g_stop), as_ever();
            if (!g_stop.load()) wiiu_ahead_mobys_done(mobys_dir() + "/level" + std::to_string(level));  // (made: their file is not asked for again)
        }
        if (wiiu_ahead_makes() && room(32)) mrp_moby_level_ahead(mrpw::kFlightLevel, g_stop), as_ever();
        if (more && !g_stop.load()) cut_content_ahead(level);
        while (rac::platform::ahead_read(g_stop)) {
        }
    }, 1u << 20);
}

bool wiiu_ahead_waits() { return g_may_wait && !g_data.empty() && ++g_waits < 600 && rac::platform::ahead_on_its_way(g_data); }  // (10 s: then it is asked for)

void wiiu_ahead_data_done() {
    if (g_data.empty()) return;
    rac::platform::ahead_let_go(g_data);
    g_data.clear();
}

void wiiu_ahead_mobys_done(const std::string& folder) {
    if (parts() != 0) rac::platform::ahead_let_go(folder + "/files.pack");
}
}  // namespace rac1
