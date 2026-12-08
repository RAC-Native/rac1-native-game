// The save converter's command line: `rac1-native --save-list | --save-import | --save-export ...` (docs/saves.md,
// "Converting saves"). It moves the game's saves between memory cards (a raw card image, an emulator's folder card, the
// port's card folder) and the port's `.r1s` save files, without starting the game: no window, no sound, no emulated
// memory. Standard output holds only JSON lines (one object a line); a failure is one plain line on standard error and a
// non-zero status.
#ifndef RAC1_SETUP_SAVE_CLI_H
#define RAC1_SETUP_SAVE_CLI_H

#include <filesystem>
#include <functional>
#include <iosfwd>
#include <string>
#include <vector>

namespace rac1::save_cli {

// Whether `arg` is one of the three commands (the program hands its arguments over to run then)
bool is_command(const std::string& arg);

// What the caller supplies
struct Context {
    // The setup's disc folder (<data>/disc), when `--disc` is not given; empty: none
    std::function<std::filesystem::path()> disc_dir;
};

// The command in `args` (the program's arguments without its name) run; 0 on success, else 1 (2 for a usage error)
int run(const std::vector<std::string>& args, std::ostream& out, std::ostream& err, const Context& context = {});

// The three commands' help
void print_usage(std::ostream& out, const char* prog);

// The saves' folder: $RAC1_SAVES_DIR, else <data dir>/saves (nothing is made)
std::filesystem::path default_saves_dir();

}  // namespace rac1::save_cli

#endif
