// GAME-061: the batch entry point for a game's job system (pose_batch.hpp).

#include "vecto_runtime/pose_batch.hpp"

#include <algorithm>

namespace vecto_runtime {

void pose_jobs(std::span<const PoseJob> jobs, std::size_t first, std::size_t count) {
  const std::size_t end = first < jobs.size() ? first + std::min(count, jobs.size() - first) : first;
  for (std::size_t index = first; index < end; ++index) {
    jobs[index].instance->pose(*jobs[index].pose);
  }
}

}  // namespace vecto_runtime
