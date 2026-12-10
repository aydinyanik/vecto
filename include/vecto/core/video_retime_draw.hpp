#pragma once
#include "vecto/core/image_intent.hpp"
#include <functional>
#include <memory>

namespace vecto::core {
// Renderer-neutral request to synthesize a fractional source frame between two
// decoded samples. Frame A travels as DrawItem::image_pixels (the nearest-frame
// fallback every non-renderer consumer keeps using); this adds frame B.
struct VideoRetimeDraw final {
  std::shared_ptr<const ImagePixels> next;
  float fraction{};          // [0, 1) from A toward B
  VideoInterpolation interpolation{VideoInterpolation::optical_flow};
  VideoFlowQuality quality{VideoFlowQuality::balanced};
  VideoMotionRange range{VideoMotionRange::medium};
  float smoothness{.5F};     // [0, 1]
  bool cut_detect{true};
  float cut_threshold{.5F};  // [0, 1]
  float shutter{};           // exposure length in A->B frame steps, centered on fraction
  int blur_samples{8};
  bool final_quality{};
  std::string media;         // flow cache identity (content digest)
  friend bool operator==(const VideoRetimeDraw&, const VideoRetimeDraw&) = default;
};
// Value identity for item-reuse checks: two output frames between the same pair
// share frame A but differ in fraction, so A's pixels alone never identify them.
[[nodiscard]] inline bool same_video_retime(const std::shared_ptr<const VideoRetimeDraw>& a,
    const std::shared_ptr<const VideoRetimeDraw>& b) noexcept {
  return a == b || (a && b && *a == *b);
}
// Exact frame selection for a clip at timeline seconds. fetch(seconds, exact)
// returns the decoded sample covering seconds and reports whether it is the
// exact requested sample (false for held interactive previews).
struct RetimedFrame final {
  std::shared_ptr<const ImagePixels> pixels;
  std::shared_ptr<const VideoRetimeDraw> retime;
  bool exact{true};
  bool active{};
  // Source time of the sample after frame B (negative when none): live playback
  // prefetches it so the next pair is decoded before the playhead reaches it.
  double prefetch{-1};
};
using VideoSampleFetch = std::function<std::shared_ptr<const ImagePixels>(double source_seconds, bool& exact)>;
class Document;
struct VideoFrameCorrespondence final {
  bool active{}, pending{}, respaced{};
  double source{}, next{}, begin{}, end{};
};
[[nodiscard]] VideoFrameCorrespondence video_cadence_correspondence(double source, bool remove_duplicates,
    const VideoCadence*);
[[nodiscard]] VideoFrameCorrespondence video_frame_correspondence(const Document&, const ImageIntent&,
    double timeline_seconds, const VideoCadence* = nullptr);
// cadence: the source's duplicate-frame analysis (null when unsupported).
[[nodiscard]] RetimedFrame retimed_video_frame(const Document&, const ImageIntent&, double timeline_seconds,
    double timeline_fps, bool final_quality, const VideoSampleFetch& fetch, const VideoCadence* cadence = nullptr);
} // namespace vecto::core
