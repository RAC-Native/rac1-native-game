// The folder the game is started from, and a failed start's message: see start_folder.h. Host code.
#include "start_folder.h"

#include <io/asset_paths.h>
#include <platform/platform.h>

#include <cstdio>
#include <system_error>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace rac1 {

namespace fs = std::filesystem;

fs::path start_folder(const fs::path& current, const fs::path& program) {
    std::error_code ec;
    if (program.empty() || fs::is_directory(current / "assets", ec) || fs::is_directory(current / "data", ec)) return {};
    const fs::path up = program.parent_path().parent_path();
    return !up.empty() && fs::is_directory(up / "data", ec) ? up : fs::path();
}

void start_in_game_folder() {
    std::error_code ec;
    const fs::path here = fs::current_path(ec);
    if (ec) return;
    const fs::path to = start_folder(here, platform::executable_path());
    if (to.empty()) return;
    (void)io::asset_root();  // (a relative RAC1_ASSETS is the caller's folder's: decided before we leave it)
    fs::current_path(to, ec);
    if (ec) return;
    const std::u8string name = to.u8string();
    std::printf("[host] started from another folder: the game's files are looked for in %s\n", reinterpret_cast<const char*>(name.c_str()));
}

int start_failed(const std::string& text, bool quiet) {
    std::fprintf(stderr, "\nrac1-native: %s\n\n", text.c_str());
    std::fflush(stderr);
#ifdef _WIN32
    DWORD ids[2];
    if (!quiet && GetConsoleProcessList(ids, 2) <= 1) {
        const int n = MultiByteToWideChar(CP_UTF8, 0, text.c_str(), -1, nullptr, 0);
        std::wstring wide(n > 0 ? static_cast<size_t>(n) : 1, L'\0');
        if (n > 0) MultiByteToWideChar(CP_UTF8, 0, text.c_str(), -1, wide.data(), n);
        CharUpperBuffW(wide.data(), 1);
        MessageBoxW(nullptr, wide.c_str(), L"Ratchet & Clank", MB_OK | MB_ICONERROR | MB_SETFOREGROUND);
    }
#else
    (void)quiet;
#endif
    return 1;
}

}  // namespace rac1
