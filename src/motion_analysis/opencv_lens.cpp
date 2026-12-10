#include "opencv_lens.hpp"
#include "opencv_patch.hpp"
#include "vecto/core/playback_cache.hpp"
#include <opencv2/imgproc.hpp>
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace vecto::motion_analysis {
namespace {
constexpr std::size_t kKept = 4; // frames kept (previous, next, a key, a relocalisation frame)
// An ideal frame's luma (what channel() and the pyramids read).
struct IdealLuma final : core::ExternalImage, core::AnalysisLumaCarrier {
  std::shared_ptr<const core::AnalysisLuma> luma;
  std::shared_ptr<void> accounting;
  std::size_t byte_size() const noexcept override { return luma ? luma->bytes.size() : 0; }
  std::shared_ptr<const core::ImagePixels> cpu_pixels() const override { return nullptr; }
  bool device_memory() const noexcept override { return false; }
  std::shared_ptr<const core::AnalysisLuma> analysis_luma() const noexcept override { return luma; }
};
template <class T> void keep(std::vector<std::pair<core::SourceFrameId, T>>& cache, const core::SourceFrameId& frame, T value) {
  cache.emplace_back(frame, std::move(value));
  if (cache.size() > kKept) cache.erase(cache.begin());
}
} // namespace
void LensDomain::set(const core::TrackingLens& lens) {
  std::lock_guard lock(mutex_);
  if (lens == lens_ && maps_) return;
  lens_ = lens; active_ = core::tracking_lens_active(lens);
  maps_.reset(); images_.clear(); masks_.clear();
}
const LensDomain::Maps& LensDomain::maps(std::uint32_t width, std::uint32_t height) {
  if (maps_ && maps_->width == width && maps_->height == height) return *maps_;
  images_.clear(); masks_.clear();
  auto maps = std::make_unique<Maps>();
  maps->width = width; maps->height = height;
  // The canvas: the ideal image of the whole raw frame (its boundary, densely), at most twice its size.
  double x0 = 1e300, y0 = 1e300, x1 = -1e300, y1 = -1e300;
  constexpr int steps = 256;
  const double w = width, h = height;
  for (int i = 0; i <= steps; ++i) {
    const double t = double(i) / steps;
    for (const core::Point p : {core::Point{t * w, 0}, core::Point{t * w, h}, core::Point{0, t * h}, core::Point{w, t * h}})
      if (const auto ideal = core::tracking_lens_undistort(lens_, p)) {
        x0 = std::min(x0, ideal->x); y0 = std::min(y0, ideal->y); x1 = std::max(x1, ideal->x); y1 = std::max(y1, ideal->y);
      }
  }
  if (!(x1 > x0) || !(y1 > y0)) throw std::runtime_error("The lens calibration cannot map this footage frame");
  x0 = std::max(x0, -.5 * w); y0 = std::max(y0, -.5 * h); x1 = std::min(x1, 1.5 * w); y1 = std::min(y1, 1.5 * h);
  maps->origin = {int(std::floor(x0)), int(std::floor(y0))};
  maps->canvas = {int(std::ceil(x1)) - maps->origin.x, int(std::ceil(y1)) - maps->origin.y};
  const auto& canvas = maps->canvas;
  // Remap tables (float map while building, fixed-point after), the validity map and the shared
  // frame mask (another byte per pixel), plus the outside coverage (an eighth of a byte per pixel).
  maps->accounting = core::PlaybackCache::instance().reserve(std::uint64_t(canvas.area()) * (8 + 4 + 1 + 1 + 1), false);
  if (!maps->accounting) throw std::runtime_error("No memory available for the lens mapping");
  cv::Mat map(canvas, CV_32FC2);
  maps->inside = cv::Mat(canvas, CV_8U);
  // Beyond the monotone branch the polynomial folds back: those canvas pixels show nothing.
  const double limit = core::tracking_lens_ideal_limit(lens_) * lens_.focal;
  for (int y = 0; y < canvas.height; ++y) {
    auto* row = map.ptr<cv::Vec2f>(y);
    auto* in = maps->inside.ptr<std::uint8_t>(y);
    for (int x = 0; x < canvas.width; ++x) {
      // Canvas pixel centre -> ideal source px -> raw source px -> raw pixel index coordinates.
      const core::Point ideal{x + .5 + maps->origin.x, y + .5 + maps->origin.y};
      const bool regular = std::hypot(ideal.x - lens_.center.x, ideal.y - lens_.center.y) < limit;
      const auto raw = regular ? core::tracking_lens_distort(lens_, ideal) : core::Point{-1e6, -1e6};
      row[x] = {float(raw.x - .5), float(raw.y - .5)};
      in[x] = regular && raw.x >= 0 && raw.y >= 0 && raw.x < w && raw.y < h ? 255 : 0;
    }
  }
  cv::convertMaps(map, cv::noArray(), maps->map1, maps->map2, CV_16SC2);
  auto outside = std::make_shared<core::PixelCoverage>();
  outside->build_zero(maps->inside.ptr<std::uint8_t>(0), canvas.width, canvas.height, maps->inside.step[0]);
  maps->outside = std::move(outside);
  auto frame = std::make_shared<core::AnalysisMask>();
  frame->width = std::uint32_t(canvas.width); frame->height = std::uint32_t(canvas.height);
  frame->usable.assign(maps->inside.datastart, maps->inside.dataend); // continuous: freshly allocated
  frame->outside = maps->outside;
  maps->frame = std::move(frame);
  maps_ = std::move(maps);
  return *maps_;
}
std::shared_ptr<const core::ImagePixels> LensDomain::image(const core::ImagePixels& raw) {
  if (!active_) return std::shared_ptr<const core::ImagePixels>(std::shared_ptr<const core::ImagePixels>(), &raw); // non-owning
  std::lock_guard lock(mutex_);
  if (raw.source_frame)
    for (const auto& [frame, image] : images_) if (frame == *raw.source_frame) return image;
  const auto& m = maps(raw.width, raw.height);
  const cv::Mat gray = channel(raw);
  auto luma = std::make_shared<core::AnalysisLuma>();
  luma->width = std::uint32_t(m.canvas.width); luma->height = std::uint32_t(m.canvas.height);
  luma->bytes.resize(std::size_t(m.canvas.area()));
  cv::Mat out(m.canvas, CV_8U, luma->bytes.data());
  cv::remap(gray, out, m.map1, m.map2, cv::INTER_LINEAR, cv::BORDER_REPLICATE);
  auto external = std::make_shared<IdealLuma>();
  external->accounting = core::PlaybackCache::instance().reserve(luma->bytes.size(), false);
  if (!external->accounting) throw std::runtime_error("No memory available for the lens-corrected frame");
  external->luma = std::move(luma);
  auto image = std::make_shared<core::ImagePixels>();
  image->width = std::uint32_t(m.canvas.width); image->height = std::uint32_t(m.canvas.height);
  image->source_width = raw.source_width; image->source_height = raw.source_height; image->orientation = raw.orientation;
  image->frame_begin = raw.frame_begin; image->frame_end = raw.frame_end; image->source_frame = raw.source_frame;
  image->pixel_aspect_num = raw.pixel_aspect_num; image->pixel_aspect_den = raw.pixel_aspect_den;
  image->external = std::move(external);
  std::shared_ptr<const core::ImagePixels> result = std::move(image);
  if (raw.source_frame) keep(images_, *raw.source_frame, result);
  return result;
}
std::shared_ptr<const core::AnalysisMask> LensDomain::mask(const core::ImagePixels& raw, std::shared_ptr<const core::AnalysisMask> raw_mask) {
  if (!active_) return raw_mask;
  std::lock_guard lock(mutex_);
  if (raw.source_frame)
    for (const auto& [frame, mask] : masks_) if (frame == *raw.source_frame) return mask;
  const auto& m = maps(raw.width, raw.height);
  // Without analysis masks every frame shares the frame validity.
  if (!raw_mask || !raw_mask->any() || raw_mask->width != raw.width || raw_mask->height != raw.height) return m.frame;
  struct Held final { core::AnalysisMask mask; std::shared_ptr<void> accounting; };
  auto held = std::make_shared<Held>();
  auto* mask = &held->mask;
  mask->width = std::uint32_t(m.canvas.width); mask->height = std::uint32_t(m.canvas.height);
  mask->usable.resize(std::size_t(m.canvas.area()));
  cv::Mat out(m.canvas, CV_8U, mask->usable.data());
  {
    const cv::Mat source(int(raw.height), int(raw.width), CV_8U, const_cast<std::uint8_t*>(raw_mask->usable.data()));
    // The analysis masks alone first (outside the raw frame counts as unmasked): their coverage.
    cv::remap(source, out, m.map1, m.map2, cv::INTER_NEAREST, cv::BORDER_CONSTANT, 255);
    mask->coverage.build_zero(mask->usable.data(), m.canvas.width, m.canvas.height, std::size_t(m.canvas.width));
    held->accounting = core::PlaybackCache::instance().reserve(mask->usable.size() + mask->coverage.byte_size(), false);
    if (!held->accounting) throw std::runtime_error("No memory available for the lens-corrected analysis masks");
    cv::bitwise_and(out, m.inside, out);
    mask->outside = m.outside;
    // The analysis masks' own box, through the lens (conservative: the image of its boundary, padded).
    double x0 = 1e300, y0 = 1e300, x1 = -1e300, y1 = -1e300;
    for (int i = 0; i <= 32; ++i) {
      const double t = i / 32.;
      const double l = raw_mask->left, r = raw_mask->right, top = raw_mask->top, b = raw_mask->bottom;
      for (const core::Point p : {core::Point{l + t * (r - l), top}, core::Point{l + t * (r - l), b}, core::Point{l, top + t * (b - top)},
               core::Point{r, top + t * (b - top)}})
        if (const auto c = core::tracking_lens_undistort(lens_, p)) {
          x0 = std::min(x0, c->x); y0 = std::min(y0, c->y); x1 = std::max(x1, c->x); y1 = std::max(y1, c->y);
        }
    }
    if (x1 >= x0 && y1 >= y0) {
      mask->left = std::clamp(int(std::floor(x0)) - m.origin.x - 2, 0, m.canvas.width);
      mask->top = std::clamp(int(std::floor(y0)) - m.origin.y - 2, 0, m.canvas.height);
      mask->right = std::clamp(int(std::ceil(x1)) - m.origin.x + 2, 0, m.canvas.width);
      mask->bottom = std::clamp(int(std::ceil(y1)) - m.origin.y + 2, 0, m.canvas.height);
    }
  }
  std::shared_ptr<const core::AnalysisMask> result(held, mask);
  if (raw.source_frame) keep(masks_, *raw.source_frame, result);
  return result;
}
std::optional<core::Point> LensDomain::to_canvas(core::Point raw) const noexcept {
  if (!active_) return raw;
  const auto ideal = core::tracking_lens_undistort(lens_, raw);
  if (!ideal || !maps_) return std::nullopt;
  return core::Point{ideal->x - maps_->origin.x, ideal->y - maps_->origin.y};
}
core::TrackingExtent LensDomain::to_canvas(core::Point raw, core::TrackingExtent half) const noexcept {
  if (!active_) return half;
  // Central differences of the undistortion over +-1 raw px.
  const auto at = [&](double dx, double dy) { return core::tracking_lens_undistort(lens_, {raw.x + dx, raw.y + dy}); };
  const auto px = at(1, 0), nx = at(-1, 0), py = at(0, 1), ny = at(0, -1);
  if (!px || !nx || !py || !ny) return half;
  const double j00 = .5 * (px->x - nx->x), j10 = .5 * (px->y - nx->y), j01 = .5 * (py->x - ny->x), j11 = .5 * (py->y - ny->y);
  const core::TrackingExtent result{std::abs(j00) * half.x + std::abs(j01) * half.y, std::abs(j10) * half.x + std::abs(j11) * half.y};
  return std::isfinite(result.x) && std::isfinite(result.y) && result.x > 0 && result.y > 0 ? result : half;
}
core::Point LensDomain::to_raw(core::Point canvas) const noexcept {
  if (!active_ || !maps_) return canvas;
  return core::tracking_lens_distort(lens_, {canvas.x + maps_->origin.x, canvas.y + maps_->origin.y});
}
core::SurfaceQuad LensDomain::to_raw(const core::SurfaceQuad& quad) const noexcept {
  core::SurfaceQuad result{};
  for (std::size_t i = 0; i < 4; ++i) result[i] = to_raw(quad[i]);
  return result;
}
std::optional<core::SurfaceQuad> LensDomain::to_canvas(const core::SurfaceQuad& quad) const noexcept {
  core::SurfaceQuad result{};
  for (std::size_t i = 0; i < 4; ++i) {
    const auto p = to_canvas(quad[i]);
    if (!p) return std::nullopt;
    result[i] = *p;
  }
  return result;
}
} // namespace vecto::motion_analysis
