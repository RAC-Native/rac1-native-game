// The engine's vector and scalar maths as a list of calls on plain words, so that two builds of the same routines can be given the same
// operands: engine_forms.cpp has the engine's own headers, console_forms.cpp the console's (../over_engine/rac/math).
#pragma once
#include <cstdint>

namespace mathtest {
struct Form {
    const char* name;
    void (*call)(const uint32_t* in, uint32_t* out);  // 24 words in, 16 out
    bool wild;                                        // operands of any kind, not only numbers of a game's size
};
struct Forms {
    const Form* list;
    int count;
    void (*enter)();  // the EE's float mode, as this build's own headers set it
};
Forms engine_forms();
Forms console_forms();
}  // namespace mathtest
