// Feed sky records from the player's level WAD to pack.py. Reuse the game's decompressor.
#include <formats/level_core.h>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>

int main(int argc, char** argv) {
    if (argc != 2) return 1;
    std::ifstream in(argv[1], std::ios::binary);
    std::vector<char> wad(std::istreambuf_iterator<char>{in}, {});
    std::vector<uint8_t> index, core;
    if (!rac1::extract_core_from_level_wad(std::as_bytes(std::span(wad)), index, core) || index.size() < 20) return 1;
    uint32_t sky;
    std::memcpy(&sky, index.data() + 16, 4);
    if (!sky) return 0;
    if (sky >= core.size()) return 1;
    return std::fwrite(core.data() + sky, 1, core.size() - sky, stdout) != core.size() - sky;
}
