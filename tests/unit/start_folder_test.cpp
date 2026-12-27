// The folder the game goes to when it is started from another one (src/host/start_folder.h).
//   start_folder_test <folder for its files>
#include <host/start_folder.h>

#include <cstdio>
#include <filesystem>
#include <fstream>

namespace fs = std::filesystem;

static int g_failed = 0;
static void check(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) ++g_failed;
}

int main(int argc, char** argv) {
    const fs::path top = fs::absolute(argc > 1 ? argv[1] : "start_folder_test_files");
    fs::remove_all(top);
    const fs::path game = top / fs::path(u8"Ratchet è qui"), build = game / "build", other = top / "elsewhere", none = top / "no game" / "build";
    for (const fs::path& p : {game / "assets", game / "data", build, other, none}) fs::create_directories(p);
    const fs::path exe = build / "rac1-native";
    check(rac1::start_folder(build, exe) == game, "from build/ (a double-click): the folder above");
    check(rac1::start_folder(other, exe) == game, "from any other folder: the same");
    check(rac1::start_folder(game, exe).empty(), "from the game's own folder: stay");
    check(rac1::start_folder(other, none / "rac1-native").empty(), "no data/ above the program: stay");
    check(rac1::start_folder(other, {}).empty(), "the program's place unknown: stay");
    fs::create_directories(other / "assets");
    check(rac1::start_folder(other, exe).empty(), "from a folder with assets/ of its own: stay");
    fs::create_directories(none / "data");
    check(rac1::start_folder(none, exe).empty(), "from a folder with data/ of its own: stay");
    fs::remove_all(top);
    return g_failed == 0 ? 0 : 1;
}
