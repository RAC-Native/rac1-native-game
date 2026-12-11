// src/_devtools/dev_save_map.cpp - see dev_save_map.h.
#include "dev_save_map.h"

#include <game/ovl/ovl_reloc.h>
#include <game/save/save_items.h>
#include <runtime/kernel/ee_memory.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace rac1::devtools {

namespace {

constexpr uint32_t kLevelWord = 0x0015ed84u;  // (the level being played)
constexpr uint32_t kModeWord = 0x0015f5c4u;   // (the game mode, overlay data)
constexpr uint32_t kRamTop = 32u << 20;

struct Watched {
    save_items::List list = save_items::List::Game;
    uint32_t id = 0, size = 0, addr = 0;
    int level = 0;               // (the level list's copy)
    std::vector<uint8_t> last;
};

struct Map {
    bool read = false;
    FILE* out = nullptr;
    int32_t level = -2;          // the level the lists were read on
    std::vector<Watched> items;
    unsigned long long changes = 0;
};
Map m;

void take(Watched& w) {
    w.last.resize(w.size);
    std::memcpy(w.last.data(), ee_ram_ptr_read(w.addr), w.size);
}

void lists_read(unsigned long long frame, int32_t level) {
    m.items.clear();
    m.level = level;
    for (const save_items::List list : {save_items::List::Game, save_items::List::Level}) {
        save_items::Source from{};
        const std::vector<save_items::Item> its = save_items::items(list, &from);
        const int copies = list == save_items::List::Game ? 1 : save_items::kLevels;
        std::fprintf(m.out, "frame %llu level %d: the %s list, %zu items (from %s)\n", frame, level,
                     list == save_items::List::Game ? "game" : "level", its.size(), from == save_items::Source::Cache ? "the cache" : "memory");
        for (const save_items::Item& it : its) {
            std::fprintf(m.out, "  id %u size 0x%x at 0x%08x\n", it.id, it.size, it.addr);
            for (int n = 0; n < copies; ++n) {
                Watched w;
                w.list = list;
                w.id = it.id;
                w.size = it.size;
                w.level = n;
                w.addr = it.addr + static_cast<uint32_t>(n) * it.size;
                if (w.size == 0 || w.addr == 0 || w.addr + w.size > kRamTop) continue;
                take(w);
                m.items.push_back(std::move(w));
            }
        }
    }
    std::fflush(m.out);
}

}  // namespace

void dev_save_map(unsigned long long game_frame) {
    if (!m.read) {
        m.read = true;
        const char* p = std::getenv("RAC1_SAVE_MAP");
        if (p == nullptr || *p == 0) return;
        m.out = std::strcmp(p, "-") == 0 ? stderr : std::fopen(p, "w");
        if (m.out == nullptr) {
            std::fprintf(stderr, "[savemap] cannot write %s\n", p);
            return;
        }
        std::fprintf(stderr, "[savemap] the save's items watched each game frame into %s\n", p);
    }
    if (m.out == nullptr) return;
    const int32_t level = ee_read<int32_t>(kLevelWord);
    if (level != m.level) {  // (a level loaded: its lists, and every item's bytes, taken again)
        lists_read(game_frame, level);
        return;
    }
    const int32_t mode = ee_read<int32_t>(ovl_xlate_data(kModeWord));
    for (Watched& w : m.items) {
        const auto* now = static_cast<const uint8_t*>(ee_ram_ptr_read(w.addr));
        if (std::memcmp(now, w.last.data(), w.size) == 0) continue;
        std::string line;
        int shown = 0, more = 0;
        char b[48];
        for (uint32_t k = 0; k < w.size; ++k) {
            if (now[k] == w.last[k]) continue;
            if (shown < 12) {
                std::snprintf(b, sizeof b, " +%x %02x>%02x", k, w.last[k], now[k]);
                line += b;
                ++shown;
            } else {
                ++more;
            }
        }
        if (w.list == save_items::List::Game) std::snprintf(b, sizeof b, "game");
        else std::snprintf(b, sizeof b, "level[%d]", w.level);
        std::fprintf(m.out, "frame %llu level %d mode %d: %s id %u (size 0x%x):%s", game_frame, level, mode, b, w.id, w.size, line.c_str());
        if (more) std::fprintf(m.out, " (%d more)", more);
        std::fputc('\n', m.out);
        std::memcpy(w.last.data(), now, w.size);
        ++m.changes;
    }
    if (game_frame % 600 == 0) std::fflush(m.out);
}

}  // namespace rac1::devtools
