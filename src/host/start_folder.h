#pragma once
// The program's start for whoever opens it by hand (a double-click on build\rac1-native.exe): the folder the game's files
// are found from, and an error the player can read. Host code.

#include <filesystem>
#include <string>

namespace rac1 {

// The folder to go to so that assets/ and data/ are found: the one above the program's (the repository's root, the program
// in its build/), when it has data/ and `current` has neither. Empty: stay where we are.
std::filesystem::path start_folder(const std::filesystem::path& current, const std::filesystem::path& program);

// Goes there, saying so in the log. A player's start only (not a test's run, whose relative paths are its own). Before the
// first asset_path().
void start_in_game_folder();

// A start that failed: `text` on stderr. On Windows, when the console is only ours (opened with the program, it closes with
// it) or there is none, in a message box too, unless `quiet` (a headless run). Returns 1, main's status.
int start_failed(const std::string& text, bool quiet);

}  // namespace rac1
