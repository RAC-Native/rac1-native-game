// wiiu_ahead.h: the next level's files read while its flight, its cards and its movies play (wiiu_ahead.cpp)
#pragma once

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace rac1 {
// `level` chosen, the level before not left yet: its files read ahead from now on, on a thread of core 0
void wiiu_ahead(int level);
// The load's first step has to wait: the level's data still on its way (never in a session: its machines' steps are the same)
bool wiiu_ahead_waits();
// The level's data copied: let go
void wiiu_ahead_data_done();
// The level's characters' files read: their folder's pack let go
void wiiu_ahead_mobys_done(const std::string& folder);
// Whether things are also made of the files read ahead, not only read
bool wiiu_ahead_makes();
// Somebody waits for what the thread is making: it goes on at once, until that is made
void wiiu_ahead_hurry();
// `what` destroyed on a thread of core 0, below everything the game does
void wiiu_let_go(std::shared_ptr<void> what);

// wiiu_unpack.cpp: the core of the level whose data is the file `path` (read ahead) unpacked, on this thread
void wiiu_unpack_ahead(const std::string& path, const std::atomic<bool>& stop);
// The block at `src` of the EE's memory unpacked to `dst` if it is that one: its size; -1: it is not
std::int32_t wiiu_unpacked(std::uint32_t src, std::uint32_t dst);
}  // namespace rac1

// (the console's own platform layer, over_engine/rac/platform/platform_wiiu.cpp)
namespace rac::platform {
// The files to be read ahead, in their order, the ones planned before and not among them let go: `folder`'s level's `data` (each let go by its reader),
// then its `banks` (kept while the level is played, keep_in_memory's group 0). False: nothing to read
bool ahead_plan(const std::string& folder, const std::vector<std::filesystem::path>& data, const std::vector<std::filesystem::path>& banks);
// The next of them read, on this thread; false: none left. `stop`: the rest let go
bool ahead_read(const std::atomic<bool>& stop);
bool ahead_on_its_way(const std::string& path);
// The whole of a file of the list, waited for; false: it is not in it
bool ahead_whole(const std::string& path, std::vector<std::uint8_t>& out);
// The bytes of a file of the list, all of them there: the holder keeps them; null: it is not in it, or still on its way
std::shared_ptr<const std::uint8_t> ahead_bytes(const std::string& path, std::size_t& n);
// The files of a folder, the single ones and its pack's, by name; none: no such folder
std::set<std::string> folder_names(const std::string& dir);
// A folder's pack under 4 MB, read and kept for good
void ahead_small(const std::string& dir, const std::atomic<bool>& stop);
void ahead_let_go(const std::string& path);
}  // namespace rac::platform
