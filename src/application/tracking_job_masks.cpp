#include "vecto/platform/environment.hpp"
#include "tracking_job_masks.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/playback_cache.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <optional>
#include <ranges>
#include <stdexcept>

namespace vecto::core {
namespace {
constexpr std::size_t kKeptFrames = 4;
constexpr double kDisplayTolerance = 1e-6; // the decoder's rule (tracking_job.cpp)
bool traced() { static const bool on = vecto::platform::environment_set("VECTO_TRACKING_MASK_TRACE"); return on; }
} // namespace
TrackingMaskFrames::TrackingMaskFrames(std::shared_ptr<const TrackingMaskSampler> sampler, std::vector<std::pair<double, int>> display,
                                       std::shared_ptr<TrackingAutoMaskProducer> automatic)
    : sampler_(std::move(sampler)), automatic_(std::move(automatic)), display_(std::move(display)) {
  if (display_.empty()) return;
  const auto [low, high] = std::ranges::minmax(display_ | std::views::values);
  first_ = low;
  by_frame_.assign(std::size_t(high - low) + 1, std::numeric_limits<double>::quiet_NaN());
  for (const auto& [source, frame] : display_) by_frame_[std::size_t(frame - low)] = source;
}
double TrackingMaskFrames::timeline_frame(const SourceFrameId& frame) const {
  if (display_.empty()) return 0;
  const auto first = std::lower_bound(display_.begin(), display_.end(), frame.seconds() - kDisplayTolerance,
      [](const auto& entry, double t) { return entry.first < t; });
  std::optional<int> earliest;
  for (auto at = first; at != display_.end() && at->first + kDisplayTolerance < frame.end_seconds(); ++at)
    earliest = earliest ? std::min(*earliest, at->second) : at->second;
  if (!earliest) {
    const auto after = first == display_.end() ? std::prev(first) : first;
    const auto before = first == display_.begin() ? first : std::prev(first);
    earliest = std::abs(after->first - frame.seconds()) < std::abs(frame.seconds() - before->first) ? after->second : before->second;
  }
  // The local rate (source seconds per timeline frame) from the neighbouring timeline frames: the
  // fractional frame whose source time is this frame's start, within one frame of the display.
  const int f = *earliest;
  const auto source_at = [&](int at) {
    const auto index = std::int64_t(at) - first_;
    return index >= 0 && index < std::int64_t(by_frame_.size()) ? by_frame_[std::size_t(index)] : std::numeric_limits<double>::quiet_NaN();
  };
  const double here = source_at(f), next = source_at(f + 1), previous = source_at(f - 1);
  const double rate = std::isfinite(next) && next > here ? next - here : std::isfinite(previous) && here > previous ? here - previous : 0;
  if (!std::isfinite(here) || !(rate > 0)) return f;
  return std::clamp(f - (here - frame.seconds()) / rate, f - 1., f + 1.);
}
std::shared_ptr<const AnalysisMask> TrackingMaskFrames::operator()(const ImagePixels& image) {
  if ((!sampler_ && !automatic_) || !image.source_frame || !image.width || !image.height) return nullptr;
  const auto pts = image.source_frame->pts;
  std::lock_guard lock(mutex_);
  if (const auto at = std::ranges::find(recent_, pts, &std::pair<std::int64_t, std::shared_ptr<const AnalysisMask>>::first); at != recent_.end())
    if (at->second && at->second->width == image.width && at->second->height == image.height) return at->second;
  if (!memory_) {
    // Each kept mask: a byte per pixel plus its coverage index (a bit per pixel and a tile table).
    const auto pixels = std::size_t(image.width) * image.height;
    memory_ = PlaybackCache::instance().reserve(kKeptFrames * (pixels + pixels / 8 + pixels / 16), false);
    if (!memory_) throw std::runtime_error("No memory available for the analysis masks");
  }
  const auto start = std::chrono::steady_clock::now();
  const double frame = timeline_frame(*image.source_frame);
  AnalysisMask raster;
  if (sampler_) {
    raster = sampler_->raster(frame, image.width, image.height);
  } else {
    raster.width = image.width;
    raster.height = image.height;
  }
  if (automatic_) merge_auto_mask(raster, *automatic_->mask(image));
  auto mask = std::make_shared<const AnalysisMask>(std::move(raster));
  const auto elapsed = std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - start).count();
  ++frames_; nanoseconds_ += elapsed;
  if (traced())
    std::fprintf(stderr, "vecto tracking mask: pts %lld timeline %.3f %ux%u masked [%d,%d)-[%d,%d) %.3f ms\n", static_cast<long long>(pts), frame,
        image.width, image.height, mask->left, mask->top, mask->right, mask->bottom, double(elapsed) * 1e-6);
  recent_.emplace_back(pts, mask);
  if (recent_.size() > kKeptFrames) recent_.erase(recent_.begin());
  return mask;
}
} // namespace vecto::core
