#pragma once
// A run's analysis masks (TRACK-002; spec 9): the analyzer asks for an analysed frame's mask and
// gets the tracker's mask stack rasterised at that frame's (source) resolution, on the calling
// (job) thread, from the run's immutable snapshot. A source frame's mask is the stack at the
// fractional timeline time whose source time is the frame's own start (its presentation instant),
// found around the earliest timeline frame of the run's correspondence that shows it (the nearest
// one otherwise): footage at another rate than the timeline never takes a neighbour's pose.
// The last few frames are kept (previous, next, a key); the cost is accumulated for diagnostics.
// Auto Masks (tracking_auto_masks.hpp), when the tracker uses them, are merged into the same mask.
#include "vecto/core/motion_analysis.hpp"
#include "vecto/core/tracking_masks.hpp"
#include "tracking_auto_masks.hpp"
#include <atomic>
#include <memory>
#include <mutex>
#include <utility>
#include <vector>

namespace vecto::core {
class TrackingMaskFrames final {
 public:
  // `display`: (source seconds, timeline frame) sorted by source time.
  TrackingMaskFrames(std::shared_ptr<const TrackingMaskSampler>, std::vector<std::pair<double, int>> display,
                     std::shared_ptr<TrackingAutoMaskProducer> automatic = nullptr);
  [[nodiscard]] std::shared_ptr<const AnalysisMask> operator()(const ImagePixels&);
  [[nodiscard]] std::size_t frames() const noexcept { return frames_.load(); }
  [[nodiscard]] double seconds() const noexcept { return double(nanoseconds_.load()) * 1e-9; }
  [[nodiscard]] double timeline_frame(const SourceFrameId&) const;
 private:
  std::shared_ptr<const TrackingMaskSampler> sampler_;
  std::shared_ptr<TrackingAutoMaskProducer> automatic_;
  std::vector<std::pair<double, int>> display_;
  int first_{};                 // the first timeline frame of `by_frame_`
  std::vector<double> by_frame_; // source seconds per timeline frame (NaN: not in the correspondence)
  std::mutex mutex_;
  std::vector<std::pair<std::int64_t, std::shared_ptr<const AnalysisMask>>> recent_; // by pts, newest last
  std::shared_ptr<void> memory_; // ledger reservation for the kept frames
  std::atomic<std::size_t> frames_{};
  std::atomic<std::int64_t> nanoseconds_{};
};
} // namespace vecto::core
