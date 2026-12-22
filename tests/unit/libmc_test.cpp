// Port of rac-engine tests/ps2/memcard_test.cpp's host-write failure cases.
#include <game/lib/libmc.h>
#include <game/save/save_system.h>
#include <runtime/kernel/ee_memory.h>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>

namespace rac1 {
std::time_t g_host_clock_fixed = 0;
std::string disc_boot_elf_path() { return "/nonexistent"; }
void bridge_guard_init() {}
namespace save_system {
Format format() { return Format::Card; }
void menus_insert(const std::string&) { std::abort(); }
}
}

namespace fs = std::filesystem;
using namespace rac1;
constexpr uint32_t kName = 0x100000, kOut = 0x100100, kBuf = 0x101000;
#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "libmc:%d %s\n", __LINE__, #x); return 1; } } while (0)
static uint32_t name(const std::string& s) {
    for (size_t i = 0; i <= s.size(); ++i) ee_write<uint8_t>(kName + i, s[i]);
    return kName;
}
static int32_t result() {
    mc_sync(0, 0, kOut);
    return ee_read<int32_t>(kOut);
}
static int32_t file(const char* n, int mode) { return mc_open(0, 0, name(n), mode), result(); }
int main() {
    init_memory();
    auto card = fs::temp_directory_path() / ("rac1-libmc-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    CHECK(fs::create_directory(card));
    fs::create_directory(card / "OWN");
    std::ofstream(card / "OWN/A") << "abc";
    mc_card_insert(card.string());
    const int fd = file("/OWN/A", 2);
    CHECK(fd >= 0);
    // Works as root too. Keep the original file but make the path unwritable.
    fs::rename(card / "OWN", card / "old");
    std::ofstream(card / "OWN") << "blocked";
    ee_write<uint8_t>(kBuf, 'X');
    CHECK((mc_write(fd, kBuf, 1), result()) == -5);
    CHECK(mc_card_get("OWN/A") == std::vector<uint8_t>({'a', 'b', 'c'}));
    CHECK(file("/OWN/NEW", 0x203) == -5);
    CHECK((mc_mkdir(0, 0, name("/OWN/DIR")), result()) == -5);
    CHECK(file("/OWN/DIR/F", 0x203) == -4);
    CHECK(!mc_card_file_write("OWN/A", {'Z'}) && mc_card_get("OWN/A")[0] == 'a');
    CHECK(!mc_card_file_write("OWN/NEW", {'Z'}));
    std::vector<uint8_t> got;
    CHECK(!mc_card_file_read("OWN/NEW", got));
    CHECK(std::ifstream(card / "old/A").get() == 'a');
    fs::remove(card / "OWN");
    fs::rename(card / "old", card / "OWN");
    CHECK((mc_write(fd, kBuf, 1), result()) == 1);  // same fd, same position
    CHECK(mc_card_get("OWN/A") == std::vector<uint8_t>({'X', 'b', 'c'}));
    CHECK(std::ifstream(card / "OWN/A").get() == 'X');
    mc_close(fd);
    CHECK(result() == 0);
    for (const auto* path : {"/OWN/a\\b", "/C:x"}) {
        CHECK(file(path, 0x203) == -4);
        CHECK((mc_mkdir(0, 0, name(path)), result()) == -4);
        CHECK(!mc_card_file_write(path, {'Z'}));
    }
    fs::remove_all(card);
}
