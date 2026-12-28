// The EE's memory at a fixed place of the console's address space (wiiu_ee_map.cpp), for the accessors that add a constant and load
// (RAC_KNOB_EE_DIRECT_BASE: rac/ps2/ee_memory.h, "The direct form"), and what an access outside it does.
#pragma once
#include <cstdint>

// The RAM's place in MEM2 (malloc's heap grows around it), the scratchpad's page mapped, the faults' handler set on the three cores: on the
// main thread, before the game's init_memory. False, the reason said, when one of them cannot be had: the game must not start then.
// `say`: where its lines go (nullptr: stderr)
bool wiiu_ee_map_start(void (*say)(const char*) = nullptr);
// The scratchpad's page given back, at the program's end (the faults' handler stays: whatever still reads it then reads 0)
void wiiu_ee_map_stop();
// The accesses outside the EE's memory since the last call, said (each place in the code once): now and then from the main loop, and at the end
void wiiu_ee_faults_log();
// Where a thread goes whose fault no handler can carry out (a jump to no code, the host's own null pointer, an instruction that is no load
// or store): `fn`, called on it and not returning. nullptr: its place said, and abort()
void wiiu_ee_fault_end(void (*fn)());
