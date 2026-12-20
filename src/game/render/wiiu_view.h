// (testing, 2026-12-20) RAC1_WIIU_VIEW: 1 where the Wii U port's view of the chain reader and of program 7's port is compiled - the
// console, and a PC build configured with RAC1_WIIU_VIEW_PC=ON (off by default: the PC's objects as dev's), so that the reader's
// Wii U-only paths (RAC1_WIIU_VU7_HOST, RAC1_MRP_CHAIN_HASH, RAC1_VU1_FAST's port) can be checked headless on the PC.
// Used by mrp_chain.h / mrp_chain.cpp and shadows_vu1.h / shadows_vu1.cpp / shadows_vu1_body.inc only; the console's own
// platform calls (coreinit) stay under __WIIU__.
#ifndef RAC1_GAME_RENDER_WIIU_VIEW_H
#define RAC1_GAME_RENDER_WIIU_VIEW_H
#if defined(__WIIU__) || defined(RAC1_WIIU_VIEW_PC)
#define RAC1_WIIU_VIEW 1
#else
#define RAC1_WIIU_VIEW 0
#endif
#endif
