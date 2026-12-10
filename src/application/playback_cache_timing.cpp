#include "vecto/core/playback_cache_timing.hpp"
#include "vecto/core/playback_cache.hpp"

namespace vecto::core {
void PlaybackCacheTiming::begin() {
  if (started_ == std::chrono::steady_clock::time_point{} || elapsed_ms_ >= 0.0)
    started_ = std::chrono::steady_clock::now();
  elapsed_ms_ = -1.0;
}

void PlaybackCacheTiming::reset() {
  started_ = {};
  elapsed_ms_ = -1.0;
}

void PlaybackCacheTiming::finish(const PlaybackCache& cache, const PlaybackSession& session) {
  if (started_ == std::chrono::steady_clock::time_point{}) return;
  const auto finished = std::chrono::steady_clock::now();
  const bool playback_range = session.playback_first <= session.playback_last;
  const auto first = playback_range ? session.playback_first : session.range_first;
  const auto last = playback_range ? session.playback_last : session.range_last;
  std::int64_t next = first;
  for (const auto& run : cache.coverage_runs(session.range, first, last)) {
    if (run.first != next || (run.state != PlaybackCoverage::resident && run.state != PlaybackCoverage::disk)) return;
    next = std::int64_t(run.last) + 1;
  }
  if (next == std::int64_t(last) + 1)
    elapsed_ms_ = std::chrono::duration<double, std::milli>(finished - started_).count();
}

double PlaybackCacheTiming::elapsed_ms() const { return elapsed_ms_.load(); }
} // namespace vecto::core
