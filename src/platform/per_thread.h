// A value of each thread where `thread_local` is not to be had (the Wii U): the engine's rac::platform::PerThread
// (engine rac/platform/per_thread.h), named here as rac1::platform's as before.
#pragma once
#if defined(__WIIU__)
#include <rac/platform/per_thread.h>

namespace rac1 {
namespace platform = ::rac::platform;
}  // namespace rac1
#endif
