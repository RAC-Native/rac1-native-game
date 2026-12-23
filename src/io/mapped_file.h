#pragma once
// src/io/mapped_file.h — forwarding header: MappedFile, a read-only memory-mapped file (the setup's tools, which once read
// the whole 4 GB ISO into a std::vector), lives in the shared engine now, engine/src/rac/io/mapped_file.h (rac::io,
// header-only, on rac::platform's map_file; its docs/DESIGN.md section 7), this file's code apart from names. RAC1's code
// keeps the name rac1::MappedFile through the using-declaration below.
// (The setup's library, which includes it, has no engine include path: it reaches the header by its place in the submodule,
// so its flags stay as they were. platform.h as before: rac1::platform.)
#if __has_include(<rac/io/mapped_file.h>)
#include <rac/io/mapped_file.h>
#else
#include "../../engine/src/rac/io/mapped_file.h"
#endif

#include <platform/platform.h>

namespace rac1 {
using ::rac::io::MappedFile;
}  // namespace rac1
