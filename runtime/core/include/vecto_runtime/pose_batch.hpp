#pragma once

// GAME-061: posing many instances from a game's job system.
//
// Thread rule. A loaded Character is read-only: any number of threads may pose different
// Instances of the same Character at the same time, and the results are the bits one thread
// gives. The one thing a Character builds lazily, the Live Mesh factors and located render
// points of a solve mesh (live_mesh.hpp), is built under std::call_once on the first pose
// that needs it; a thread arriving meanwhile waits for it. Character::prepare_solve() on a
// loading thread builds them ahead and avoids that wait. An Instance and the Pose it writes
// belong to one thread at a time (the mixer, secondary motion, solver scratch and sleep
// state are the Instance's own). The core starts no thread and owns no thread pool.

#include "vecto_runtime/instance.hpp"

#include <cstddef>
#include <span>

namespace vecto_runtime {

struct PoseJob {
  Instance* instance;
  Pose* pose;
};

// Poses jobs [first, first + count) in order: instance->pose(*pose) for each. A job system
// splits a frame's jobs into ranges and runs them on its workers; how it splits them does
// not change any result. The instances of one range must not appear in another range that
// runs at the same time.
void pose_jobs(std::span<const PoseJob> jobs, std::size_t first, std::size_t count);

}  // namespace vecto_runtime
