// What the system wants from its main thread alone (core 1's): asked of it by the host's thread, where that is another (RAC1_WIIU_SWAP=1,
// wiiu_main.cpp); else, and from any other thread, done where it is called.
#pragma once
void wiiu_on_main(void (*fn)(void*), void* arg);  // fn(arg) there, waited for
bool wiiu_proc_running();                         // ProcUI's messages handled (the HOME menu meanwhile): false once the program is to close
