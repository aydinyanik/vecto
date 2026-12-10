#pragma once
#include <cstdint>
#include <memory>
#include <string>
#include <stop_token>
#include <vector>
namespace vecto::core {
struct DrawItem;
struct RetimedFrame;
struct VideoCadence;
struct EvaluatedScene;
struct EvaluatedEffect;
class Document;
struct VideoFrameContributor final {
  std::string source; // Content identity, not a path or requested timeline time.
  double begin{}, end{}; // Actual decoded timestamp interval.
  friend bool operator==(const VideoFrameContributor&, const VideoFrameContributor&) = default;
};
struct VideoProvenance final {
  bool complete{true}, exact{true};
  std::vector<VideoFrameContributor> contributors;
  bool aggregated{}; // Complete metadata for a captured input tree, not just its root image.
  friend bool operator==(const VideoProvenance&, const VideoProvenance&) = default;
};
[[nodiscard]] std::shared_ptr<const VideoProvenance> video_provenance(const RetimedFrame&, const std::string& source, const VideoCadence* = nullptr);
[[nodiscard]] inline bool same_video_provenance(const std::shared_ptr<const VideoProvenance>& a,
    const std::shared_ptr<const VideoProvenance>& b) noexcept {
  return a == b || (a && b && *a == *b);
}
[[nodiscard]] VideoProvenance video_input_provenance(const DrawItem&, const Document* = nullptr, bool wait_for_cadence = false, std::stop_token = {});
[[nodiscard]] bool independent_video_inputs(const VideoProvenance&, const VideoProvenance&) noexcept;
[[nodiscard]] bool upstream_temporal_input(const DrawItem&, const EvaluatedEffect&);
} // namespace vecto::core
