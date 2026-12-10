#pragma once
// Camera Track's feature stage (TRACK-003 T3a-1): decode the range once (decode-ahead reader),
// detect automatic features where coverage thinned, track every live feature to the next frame with
// the point tracker (masks and the known lens apply), end a feature at its first loss (automatic
// features are not relocalised) and keep the tracks that lived long enough.
#include "camera_track_job.hpp"
#include <functional>
#include <stop_token>
#include <string>
#include <utility>
#include <vector>

namespace vecto::core {
struct CameraFeatureProgress final {
  std::size_t frames{}, total{}, live{}, tracks{};
  std::shared_ptr<const ImagePixels> pixels;
  std::optional<int> timeline_frame;
  std::string stage;  // empty: "Tracking features"
};
struct CameraFeatureRun final {
  std::shared_ptr<const TrackingFrameTable> frames;  // the tracker's table extended by the decoded frames
  std::vector<PointTrackIntent> tracks;              // the new automatic tracks
  std::int64_t first_pts{}, last_pts{};              // the decoded range
  CameraTrackTiming timing;
  std::string algorithm;
};
// The automatic tracks' pattern half extent (source px) for a frame of this size.
[[nodiscard]] double camera_feature_pattern(unsigned width, unsigned height) noexcept;
// `display`: (source seconds, timeline frame) of the playback range, sorted by source time.
[[nodiscard]] CameraFeatureRun track_camera_features(const CameraTrackRequest&, const std::vector<std::pair<double, int>>& display,
                                                     std::stop_token, const std::function<void(const CameraFeatureProgress&)>& publish);
} // namespace vecto::core
