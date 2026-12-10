#include "vecto/core/gpu_memory_pressure.hpp"

#include <algorithm>

namespace vecto::core {
namespace {
constexpr std::uint64_t mib = 1024ULL * 1024ULL;
constexpr std::uint64_t gib = 1024ULL * mib;

GpuMemoryStatus next(GpuMemoryStatus s, GpuMemoryReading reading) {
  if (!reading.budget) {
    GpuMemoryStatus unknown;
    unknown.episode = s.episode;
    unknown.growth_allowance = UINT64_MAX;
    return unknown;
  }
  s.known = true;
  s.peak_budget = std::max(s.peak_budget, reading.budget);
  s.free = reading.budget > reading.usage ? reading.budget - reading.usage : 0;
  // Pause below half the playback cache's reserve (at least 1.5 GiB), resume
  // above the reserve plus a margin. The playback cache itself stops filling at
  // its reserve and 3D growth stops at resume_free, so ordinary work never
  // reaches the pause: only another application, another Vecto or untracked
  // memory does.
  const auto reserve = gpu_cache_reserve(reading.budget);
  s.pause_free = std::max<std::uint64_t>(3 * gib / 2, reserve / 2);
  s.resume_free = reserve + 512 * mib;
  if (!s.waiting && s.free < s.pause_free) {
    s.waiting = true;
    ++s.episode;
  } else if (s.waiting && s.free >= s.resume_free) {
    s.waiting = false;
  }
  s.growth_allowance = s.waiting || s.free <= s.resume_free ? 0 : s.free - s.resume_free;
  return s;
}
}  // namespace

std::uint64_t gpu_cache_reserve(std::uint64_t budget) noexcept { return std::max<std::uint64_t>(2 * gib, budget / 8); }

GpuMemoryPressure& GpuMemoryPressure::instance() {
  static GpuMemoryPressure pressure;
  return pressure;
}

GpuMemoryStatus GpuMemoryPressure::update(GpuMemoryReading reading) {
  std::function<void(std::uint64_t)> follower;
  GpuMemoryStatus result;
  {
    const std::scoped_lock lock(mutex_);
    follower = follower_;
    result = next(status_, reading);
    status_ = result;
  }
  if (follower) follower(result.growth_allowance);
  return result;
}

void GpuMemoryPressure::follow_growth(std::function<void(std::uint64_t)> follower) {
  const std::scoped_lock lock(mutex_);
  follower_ = std::move(follower);
}

GpuMemoryStatus GpuMemoryPressure::status() const {
  const std::scoped_lock lock(mutex_);
  return status_;
}

}  // namespace vecto::core
