// Port of rac-engine tests/ps2/memcard_test.cpp's cases of a host that fails: a write it cannot make, a save it cannot read. Then
// the game's own card machine (memory_card_ops.cpp, compiled in here with stand-ins for the rest of the game) over a folder whose
// save0.bin is gone, empty, cut short or cannot be read: the other saves stay.
#include <game/lib/libc.h>
#include <game/lib/libmc.h>
#include <game/save/save_system.h>
#include <runtime/kernel/ee_memory.h>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#if defined(_WIN32)
#include <share.h>
#else
#include <unistd.h>
#endif

#include "../../src/game/ovl/memory_card_ops.cpp"

namespace rac1 {
std::time_t g_host_clock_fixed = 0;
std::string disc_boot_elf_path() { return "/nonexistent"; }
void bridge_guard_init() {}
namespace save_system {
Format format() { return Format::Card; }
void menus_insert(const std::string&) { std::abort(); }
bool menus_on() { return false; }
void menus_step() { std::abort(); }
}
// What the card machine calls of the game: a save's blocks are kGame and kLevel bytes, save_game.bin is kImage's
constexpr uint32_t kGame = 0x40, kLevel = 0x20, kSaveSize = 8 + kGame + 20 * kLevel, kImage = 0x300000;
uint32_t g_ovl_gen = 1;
uint32_t ovl_xlate_data(uint32_t a) { return a; }
uint32_t save_list_size(uint32_t list) { return list == 0x001845c0 ? kGame : kLevel; }
bool save_block_check(uint32_t) { return true; }
int32_t save_block_read(uint32_t, int32_t, uint32_t) { return 0; }
int32_t save_block_write(uint32_t, int32_t, uint32_t list) { return static_cast<int32_t>(save_list_size(list)); }
int32_t level_buffer_room(uint32_t, uint32_t a, uint32_t b) {
    ee_write<uint32_t>(a, kImage), ee_write<uint32_t>(b, kImage);
    return 0;
}
int32_t stream_disc_read(uint32_t, uint32_t, uint32_t) { return 0; }
void debug_printf_stub() {}
void debug_trap() { std::abort(); }
uint32_t libc_strcpy(uint32_t d, uint32_t s) {
    for (uint32_t i = 0;; ++i) {
        const uint8_t c = ee_read<uint8_t>(s + i);
        ee_write<uint8_t>(d + i, c);
        if (c == 0) return d;
    }
}
uint32_t libc_strncpy(uint32_t d, uint32_t, uint32_t) { return d; }
int32_t libc_sprintf(uint32_t d, uint32_t, const std::vector<uint64_t>& a) {  // (only a save's name is asked for here)
    const std::string s = "/GAME/save" + std::to_string(a.at(0)) + ".bin";
    for (size_t i = 0; i <= s.size(); ++i) ee_write<uint8_t>(d + static_cast<uint32_t>(i), static_cast<uint8_t>(s.c_str()[i]));
    return static_cast<int32_t>(s.size());
}
int sections_save_begin() { return 0; }
void sections_save_end(int) {}
void setpieces_save_begin() {}
void setpieces_save_end() {}
void advanced_save_loaded(int32_t) {}
void advanced_save_written(int32_t) {}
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
static std::string text(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    return {std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>()};
}
static void put(const fs::path& p, const std::string& s) { std::ofstream(p, std::ios::binary) << s; }
// A file nobody else can open while this lives: held by a program (Windows), without permission (the others)
struct Held {
    fs::path path;
#if defined(_WIN32)
    std::FILE* f;
    explicit Held(const fs::path& p) : path(p), f(_wfsopen(p.c_str(), L"rb", _SH_DENYRW)) {}
    ~Held() { if (f != nullptr) std::fclose(f); }
#else
    explicit Held(const fs::path& p) : path(p) { fs::permissions(p, fs::perms::none); }
    ~Held() { fs::permissions(path, fs::perms::owner_all); }
#endif
};
static int unreadable(const fs::path& card) {
    std::vector<uint8_t> got;
    fs::create_directories(card / "HELD");
    put(card / "HELD/S", "a good save");
    int fd;
    {
        const Held held(card / "HELD/S");
        mc_card_insert(card.string());
        CHECK((mc_get_dir(0, 0, name("/HELD/S"), 0, 1, kBuf), result()) == 1 && ee_read<uint32_t>(kBuf + 0x10) == 11);
        fd = file("/HELD/S", 0x203);
        CHECK(fd >= 0 && (mc_read(fd, kBuf, 64), result()) == 0);
        CHECK((mc_write(fd, kBuf, 1), result()) == -5);
        CHECK((mc_close(fd), result()) == 0);
        CHECK((mc_delete(0, 0, name("/HELD/S")), result()) == -5);
        CHECK(!mc_card_file_write("HELD/S", {'Z'}) && !mc_card_file_read("HELD/S", got));
        CHECK(!mc_card_store_slot("HELD", 0, {'Z'}, {'Z'}) || text(card / "HELD/save0.bin") == "Z");
        CHECK((mc_format(0, 0), result()) == -5);
        // a session's card is the same on every machine: what could not be read is an empty file in it, and can be written
        const auto image = mc_net_image();
        mc_net_isolate();
        CHECK(mc_net_image() == image);
        CHECK((mc_get_dir(0, 0, name("/HELD/S"), 0, 1, kBuf), result()) == 1 && ee_read<uint32_t>(kBuf + 0x10) == 0);
        CHECK(mc_card_file_write("HELD/S", {'Z'}));
        mc_net_unmount(true);
        CHECK(!mc_card_file_write("HELD/S", {'Z'}));
    }
    CHECK(text(card / "HELD/S") == "a good save");
    // let go: read when it is opened, and a save again
    fd = file("/HELD/S", 3);
    CHECK((mc_read(fd, kBuf, 64), result()) == 11);
    CHECK((mc_seek(fd, 0, 0), result()) == 0);
    ee_write<uint8_t>(kBuf, 'A');
    CHECK((mc_write(fd, kBuf, 1), result()) == 1);
    CHECK((mc_close(fd), result()) == 0);
    CHECK(text(card / "HELD/S") == "A good save");
#if !defined(_WIN32)
    {  // the whole folder: nothing is made in it
        const Held held(card / "HELD");
        mc_card_insert(card.string());
        CHECK(file("/HELD/S", 0x203) == -5 && !mc_card_file_write("HELD/S", {'Z'}));
    }
    {  // the card's own
        const Held held(card);
        mc_card_insert(card.string());
        CHECK((mc_mkdir(0, 0, name("/HELD")), result()) == -5 && !mc_card_store_slot("HELD", 0, {'Z'}, {'Z'}));
    }
    CHECK(text(card / "HELD/S") == "A good save");
    // a delete the host cannot make: the file stays on the card
    mc_card_insert(card.string());
    fs::permissions(card / "HELD", fs::perms::owner_read | fs::perms::owner_exec);
    CHECK((mc_delete(0, 0, name("/HELD/S")), result()) == -5 && mc_card_get("HELD/S").size() == 11);
    fs::permissions(card / "HELD", fs::perms::owner_all);
    // the game's folder a link to one kept elsewhere: its saves are the card's
    fs::create_directory_symlink(card / "HELD", card / "LINK");
    mc_card_insert(card.string());
    CHECK(mc_card_get("LINK/S").size() == 11);
    fs::remove(card / "LINK");
#endif
#if defined(__linux__)
    // the disk full during a save: the game hears of it, the save before stays
    mc_card_insert(card.string());
    fd = file("/HELD/S", 2);
    fs::create_symlink("/dev/full", card / "HELD/S.tmp");
    ee_write<uint8_t>(kBuf, 'Q');
    CHECK((mc_write(fd, kBuf, 1), result()) == -5);
    CHECK(text(card / "HELD/S") == "A good save" && mc_card_get("HELD/S")[0] == 'A');
    CHECK((mc_close(fd), result()) == 0);
#endif
    mc_card_insert(card.string());
    CHECK((mc_format(0, 0), result()) == 0 && !fs::exists(card / "HELD"));
    return 0;
}
// The card machine run from the operation `op` to its end: the error it leaves
static uint32_t machine(uint32_t op) {
    ee_write<uint32_t>(0x13d290 + 0xd4, op);
    ee_write<uint32_t>(0x13d290 + 0xcc, 0);
    ee_write<uint32_t>(0x13d290 + 0xe4, 0);
    ee_write<uint32_t>(0x13d290 + 0xc4, 0);
    for (int i = 0; i < 2000 && (i == 0 || ee_read<uint32_t>(0x13d290 + 0xd4) != 0); ++i) card_machine();
    return ee_read<uint32_t>(0x13d290 + 0xe4);
}
static int five_slots(const fs::path& card) {
    const auto set = [](uint32_t a, const char* s) { for (size_t i = 0; i <= std::strlen(s); ++i) ee_write<uint8_t>(a + static_cast<uint32_t>(i), static_cast<uint8_t>(s[i])); };
    set(0x13d1d0, "/GAME"), set(0x13d1e8, "/GAME/*"), set(0x13d200, "/GAME/icon.sys"), set(0x13d220, "/GAME/static.ico"), set(0x13d240, "/GAME/set");
    // save_game.bin: the default save's bytes at +0x1000, 'd' after its two sizes
    ee_write<uint32_t>(kImage, 0x100), ee_write<uint32_t>(kImage + 8, 0x600), ee_write<uint32_t>(kImage + 0xc, 0x10), ee_write<uint32_t>(kImage + 0x10, 0x1000);
    std::string fresh(kSaveSize, 'd');
    std::memset(fresh.data(), 0, 8);
    fresh[0] = static_cast<char>(kGame), fresh[4] = static_cast<char>(kLevel);
    for (uint32_t i = 0; i < kSaveSize; ++i) ee_write<uint8_t>(kImage + 0x1000 + i, static_cast<uint8_t>(fresh[i]));
    const auto save = [&](int n) { return fresh.substr(0, 8) + std::string(kSaveSize - 8, static_cast<char>('0' + n)); };
    const fs::path dir = card / "GAME";
    const auto bin = [&](int n) { return dir / ("save" + std::to_string(n) + ".bin"); };
    const uint32_t state = 0x13d290 + 0x14;  // (-2: the game says there is no save, and asks to make one)
    const auto insert = [&] {
        mc_card_insert(card.string());
        for (uint32_t i = 0; i < 0xf8; i += 4) ee_write<uint32_t>(0x13d290 + i, 0);
        ee_write<uint32_t>(0x13d290 + 0xc, 8000), ee_write<uint32_t>(0x13d290 + 0x10, 1);
    };
    insert();
    CHECK(machine(7) == 0 && ee_read<int32_t>(state) == -2);  // no save at all: the five made
    CHECK(machine(9) == 0);
    for (int n = 0; n < 5; ++n) CHECK(text(bin(n)) == fresh);
    CHECK(machine(7) == 0 && ee_read<int32_t>(state) != -2);
    for (const int how : {0, 1, 2, 3}) {  // save0.bin gone, empty, cut short in its sizes, not readable; the others good
        for (int n = 0; n < 5; ++n) put(bin(n), save(n));
        if (how == 0) fs::remove(bin(0));
        if (how == 1) put(bin(0), "");
        if (how == 2) put(bin(0), save(0).substr(0, 5));
        if (how != 3) {
            insert();
            CHECK(machine(7) != 0 && ee_read<int32_t>(state) == -2);
            CHECK(machine(9) == 0);
            CHECK(text(bin(0)) == fresh);
        } else {
            {
                const Held held(bin(0));
                insert();
                CHECK(machine(7) != 0 && ee_read<int32_t>(state) == -2);
                CHECK(machine(9) != 0);  // (the game says it could not)
            }
            CHECK(text(bin(0)) == save(0));
            CHECK(machine(9) == 0);  // let go between the question and the answer
            CHECK(text(bin(0)) == save(0));
        }
        for (int n = 1; n < 5; ++n) CHECK(text(bin(n)) == save(n));
        CHECK(machine(7) == 0 && ee_read<int32_t>(state) != -2);
    }
    {  // another slot not readable: left out, the others made
        fs::remove(bin(0));
        const Held held(bin(3));
        insert();
        CHECK(machine(9) == 0);
    }
    for (int n = 0; n < 5; ++n) CHECK(text(bin(n)) == (n == 0 ? fresh : save(n)));
    // a good card: its saves read as they are, and nothing written
    for (int n = 0; n < 5; ++n) put(bin(n), save(n));
    insert();
    CHECK(machine(7) == 0);
    for (int n = 0; n < 5; ++n) {
        const std::vector<uint8_t> got = mc_card_get("GAME/save" + std::to_string(n) + ".bin");
        CHECK(std::string(got.begin(), got.end()) == save(n) && text(bin(n)) == save(n));
    }
    return 0;
}
int main() {
#if !defined(_WIN32)
    if (geteuid() == 0 && seteuid(65534) != 0) return 1;  // (root reads every file)
#endif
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
    const int bad = unreadable(card) + five_slots(card);
    mc_card_remove();
    fs::remove_all(card);
    return bad;
}
