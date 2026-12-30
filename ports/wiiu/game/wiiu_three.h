// wiiu_three.h: a short piece of the game thread's work done in three parts at once, one on each core, and what can be done beside the game
// (wiiu_three.cpp). All of it asked for from the game's thread only
#pragma once

// part(with, 0) here and part(with, 1), part(with, 2) on the two other cores (the first core's and the second's); back once the three are done
extern "C" void rac1_wiiu_in_three(void (*part)(void* with, int third), void* with);
// the same with the parts 1 and 2 alone, begun: this core goes on with something else, and waits for them where it needs them done
extern "C" void rac1_wiiu_aside(void (*part)(void* with, int third), void* with);
extern "C" void rac1_wiiu_aside_wait();
// the same work in `pieces` pieces, each done by the core that is free first: the two others begin at once, the second core from piece 0 on and the
// first from the last one back; this core goes on with something else, and once it waits for them (rac1_wiiu_aside_wait) takes what is left too.
// piece(with, which, core): `core` 0 this one, 1 and 2 as above
extern "C" void rac1_wiiu_pieces(void (*piece)(void* with, int which, int core), void* with, int pieces);
// ... by some of the others only: `sides` bit 0 the first core, bit 1 the second
extern "C" void rac1_wiiu_pieces_on(void (*piece)(void* with, int which, int core), void* with, int pieces, int sides);
// a work still being found while it is done: its pieces are given one after another and the cores of `sides` take them in that order, until the wait for
// them (rac1_wiiu_aside_wait), where this core takes what is left too. Asked for again while it is open: with more sides, those join in
extern "C" void rac1_wiiu_stream(int sides);
// ... `count` pieces more: piece(with, which .. which + count - 1, core). The stream opened again when somebody waited for it meanwhile
extern "C" void rac1_wiiu_give(void (*piece)(void* with, int which, int core), void* with, int which, int count);
// ... and no more to come: the others stop once they have done what there is
extern "C" void rac1_wiiu_given_all();
// a longer work, one at a time, in the first core's idle time; begun once the one before it is done
extern "C" void rac1_wiiu_later(void (*work)(void* with), void* with);
extern "C" bool rac1_wiiu_later_done();
extern "C" void rac1_wiiu_later_wait();
// the threads ended (the game over: called once, before the way back to the menu)
void rac1_wiiu_in_three_end();
