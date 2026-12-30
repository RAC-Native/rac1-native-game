// Where the host keeps its own copy of the level's render assets in EE memory (the static
// renderers and texture tables of the host GS stand-in read them there). EE RAM is 64 MB on the
// host; the game uses the low 32 MB, so these live above 0x02000000 and never overlap the
// game's own level layout.
#pragma once

#include <cstdint>

namespace rac1::host_layout {

inline constexpr std::uint32_t EE_END = 0x04000000;         // the end of the host's EE memory (64 MB)
// the open engine's hero sequences (src/game/enhance/hero_modes.cpp): another level's hero sequences put in a level mod's hero
// class's empty slots (Kalebo III's base: the magnetic walk), 3 MB
inline constexpr std::uint32_t HERO_SEQS = 0x02000000;
inline constexpr std::uint32_t HERO_SEQS_SIZE = 0x00300000;
// the debug menu's free hoverboard (src/_devtools/dev_hoverboard.cpp): the hero's board sequences of another level, 256 KB
inline constexpr std::uint32_t DEV_BOARD_SEQS = 0x02300000;
// Cut Content's Kerwan citizens (src/game/enhance/cut_content.cpp): the idle of another level's class, one sequence for
// each of the three Fred classes, 64 KB each
inline constexpr std::uint32_t CUT_CONTENT_SEQS = 0x02340000;
// a network game in another language than this machine's own (src/game/net/net_play.cpp own_text): this machine's own texts
// written for its drawing, a ring of 64 KB after Cut Content's three
inline constexpr std::uint32_t OWN_TEXTS = 0x02370000;
#if defined(__WIIU__)
inline constexpr std::uint32_t OWN_TEXTS_SIZE = 0x0000c000;
// the ring's last 16 KB there: the texts and glyph tables with the pads' own buttons (ports/wiiu/game/wiiu_buttons.h)
inline constexpr std::uint32_t WIIU_BUTTONS = OWN_TEXTS + OWN_TEXTS_SIZE;
inline constexpr std::uint32_t WIIU_BUTTONS_SIZE = 0x00004000;
#else
inline constexpr std::uint32_t OWN_TEXTS_SIZE = 0x00010000;
#endif
// the extra heroes' testing tools (src/_devtools/dev_multi_hero.cpp): each extra player's context (its hero block, bone
// nodes, cameras, animation layers...) laid here for the drawing, its mobys' links pointed at it (docs/multi-hero.md
// 33-35), 64 KB each: player 2 at MULTIHERO_FX, players 3 and 4 after it (docs/multi-hero-n.md 3), up to 0x023b0000
inline constexpr std::uint32_t MULTIHERO_FX = 0x02380000;
inline constexpr std::uint32_t MULTIHERO_FX_SIZE = 0x00010000;
inline constexpr std::uint32_t MULTIHERO_FX_PLAYERS = 3;
// each extra player's two buffers for the class of the item in hand (the game's own pair, *0x173e10, player 1's:
// item_class_load), 2 x 0x18000 each: player 2's first, up to 0x02440000 (docs/multi-hero-n.md 12)
inline constexpr std::uint32_t MULTIHERO_ITEMS = 0x023b0000;
inline constexpr std::uint32_t MULTIHERO_ITEMS_SIZE = 0x00030000;
inline constexpr std::uint32_t CORE = 0x024d4000;           // the level core (index + decompressed data)
inline constexpr std::uint32_t LOADER_ANCHOR = 0x02440000;  // written to 0x1940cc by the host loader
inline constexpr std::uint32_t CORE_TEMP = 0x024a4000;      // written to 0x1940d0 by the host loader
inline constexpr std::uint32_t STAGING = 0x028d4000;        // the level WAD read for a transition
inline constexpr std::uint32_t TEX_HEAP = 0x03500000;       // decoded texture headers / pixels
// 0x03c00000..0x03f00000: the moby pass's shadow run's packets and work area (the legacy host's GS packet ring before;
// src/game/render/mrp_lod.cpp shadow_packet_room)
inline constexpr std::uint32_t TEX_TABLE_TFRAG = 0x03f00000;
inline constexpr std::uint32_t TEX_TABLE_MOBY = 0x03f10000;
inline constexpr std::uint32_t TEX_TABLE_TIE = 0x03f20000;
inline constexpr std::uint32_t TEX_TABLE_SHRUB = 0x03f30000;
// 0x03f40000..0x04000000: the moby pass's shadow run's skinning records (mrp_lod.cpp shadow_packet_room)

}  // namespace rac1::host_layout
