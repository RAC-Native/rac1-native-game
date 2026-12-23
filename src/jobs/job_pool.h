// src/jobs/job_pool.h — forwarding header: the host's job pool (the renderer's scene building spread over the cores;
// deterministic: a parallel_for's chunks depend on its size and grain only; RAC1_JOBS=1 runs every chunk on the caller) lives
// in the shared engine now, engine/src/rac/jobs/ (rac::jobs, the target rac::jobs; its docs/DESIGN.md section 7), this code
// apart from names, with RAC_KNOB_JOBS_ONE_CALLER 1 (two threads calling at once run one after the other) and
// RAC_KNOB_JOBS_PLACED 0 (the workers never placed on cores). RAC1's code keeps calling rac1::jobs:: through the alias below.
#pragma once

#include <rac/jobs/job_pool.h>

namespace rac1 {
namespace jobs = ::rac::jobs;
}  // namespace rac1
