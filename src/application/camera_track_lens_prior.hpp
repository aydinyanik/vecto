#pragma once
// Camera Track's focal-length prior from the multi-view depth model (motion-tracking.md 11.4). Without
// a known lens the solver estimates the focal length from the tracks alone, which a shot with little
// sideways movement leaves poorly determined (the dune shot settled 36 % long). The model reads a
// few frames spread over the solved range and estimates the field of view directly; the solve then
// refines the focal length under that prior instead of a broad one.
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <stop_token>
#include <string>

namespace vecto::core {
class VideoFrameSource;

// Relative standard deviation (log-normal) the solve gives the model's focal length: measured spread
// between windows of the same shot was about 5 %.
inline constexpr double kMultiViewFocalSigma = .1;

struct MultiViewFocalPrior final {
  double focal{};        // source px
  std::size_t frames{};  // frames the model read
  std::string device;    // "GPU" or "CPU"
};

// The model's focal length over frames at `seconds` (source times; evenly picked, as many as the model
// reads at once). None when no model is installed, the frames cannot be decoded or the model fails:
// the solve then runs as without the model.
[[nodiscard]] std::optional<MultiViewFocalPrior> multi_view_focal_prior(const VideoFrameSource& source,
    std::span<const double> seconds, std::uint32_t width, std::uint32_t height, std::stop_token stop);
}  // namespace vecto::core
