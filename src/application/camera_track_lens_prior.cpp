#include "camera_track_lens_prior.hpp"

#include "dense_cloud_frames.hpp"
#include "vecto/core/multi_view_depth.hpp"
#include "vecto/core/video_intent.hpp"

#include <algorithm>
#include <exception>
#include <memory>
#include <stop_token>
#include <utility>
#include <vector>

namespace vecto::core {
std::optional<MultiViewFocalPrior> multi_view_focal_prior(const VideoFrameSource& source, std::span<const double> seconds,
    std::uint32_t width, std::uint32_t height, std::stop_token stop) {
  if (seconds.size() < 2 || width == 0 || height == 0) return std::nullopt;
  try {
    std::shared_ptr<MultiViewDepthEstimator> model = start_multi_view_depth();
    if (!model) return std::nullopt;
    const std::stop_callback cancel(stop, [model] { model->cancel(); });
    const std::size_t count = std::min(std::max<std::size_t>(model->max_window(), 2), seconds.size());

    // Frames evenly spread over the range, ends included: the widest views of the scene.
    const auto reader = source.make_job_reader(stop);
    if (!reader) return std::nullopt;
    const auto size = multi_view_depth_input_size(width, height);
    std::vector<MultiViewDepthFrame> frames;
    for (std::size_t i = 0; i < count; ++i) {
      const std::size_t at = count == 1 ? 0 : i * (seconds.size() - 1) / (count - 1);
      const auto pixels = reader->frame(seconds[at]);
      if (stop.stop_requested() || !pixels) return std::nullopt;
      auto reduced = dense_cloud_frame(*pixels, size[0], size[1], true);
      frames.push_back({size[0], size[1], std::move(reduced.rgb)});
    }
    const auto results = model->estimate(frames);
    std::vector<double> focals;
    for (const auto& result : results) {
      if (result.focal > 0 && result.width > 0) focals.push_back(result.focal * double(width) / double(result.width));
    }
    if (focals.empty()) return std::nullopt;
    std::nth_element(focals.begin(), focals.begin() + std::ptrdiff_t(focals.size() / 2), focals.end());
    return MultiViewFocalPrior{focals[focals.size() / 2], frames.size(), model->device()};
  } catch (const std::exception&) {
    // The model is optional: a failure leaves the solve to its broad field-of-view prior.
    return std::nullopt;
  }
}
}  // namespace vecto::core
