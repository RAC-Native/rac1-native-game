#pragma once
// src/io/byte_reader.h — forwarding header: ByteReader, a bounds-checked little-endian reader over bytes (throws
// std::out_of_range past the end, with the wrap-safe check), lives in the shared engine now, engine/src/rac/io/byte_reader.h
// (rac::io, header-only; its docs/DESIGN.md section 7), this file's code apart from names. RAC1's code keeps the name
// rac1::ByteReader through the using-declaration below.
// (The game's units that include it, rac1_game's and the formats', have no engine include path: they reach the header by
// its place in the submodule, so their flags stay as they were.)
#if __has_include(<rac/io/byte_reader.h>)
#include <rac/io/byte_reader.h>
#else
#include "../../engine/src/rac/io/byte_reader.h"
#endif

namespace rac1 {
using ::rac::io::ByteReader;
}  // namespace rac1
