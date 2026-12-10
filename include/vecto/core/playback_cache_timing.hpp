#pragma once

#include <atomic>
#include <chrono>

namespace vecto::core {
class PlaybackCache;
struct PlaybackSession;

// Wall time across the batches needed to fill a playback range. Mutations use
// PlaybackCache's lock; the status bar may read the completed duration directly.
class PlaybackCacheTiming final {
 public:
  void begin();
  void reset();
  void finish(const PlaybackCache&, const PlaybackSession&);
  // Negative until the whole range has finished evaluation and rendering.
  [[nodiscard]] double elapsed_ms() const;

 private:
  std::chrono::steady_clock::time_point started_{};
  std::atomic<double> elapsed_ms_{-1.0};
};
} // namespace vecto::core
