#include "opencv_planar.hpp"
#include "opencv_patch.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/playback_cache.hpp"
#include <opencv2/calib3d.hpp>
#include <opencv2/core.hpp>
#include <opencv2/imgproc.hpp>
#include <opencv2/video/tracking.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <stdexcept>
#include <vector>

namespace vecto::motion_analysis {
namespace {
using Model = core::SurfaceMotionModel;
// Calibrated on synthetic homography sequences (tests/tracking_planar_tests.cpp) and real 1080p
// footage (CityHall facades, Big Buck Bunny). Recorded in planar_provenance().
constexpr int kMaxLevels = 5;              // pyramid levels of the direct refinement (coarse to fine)
constexpr int kMinLevelSize = 24;          // coarsest level keeps at least this many px per side
constexpr std::size_t kSampleBudget = 24000; // region samples per level (strided above it)
constexpr std::size_t kMinSamples = 200;   // a key region needs this many in-frame samples
constexpr double kMinDeviation = 2;        // region standard deviation, 8-bit sqrt luma
constexpr double kKeyGood = .8;            // a key fit at least this good is used as it is
constexpr double kReferenceGood = .75;     // internal reference fit accepted from here...
constexpr double kDriftKey = .5;           // ...when the key, refined from that result, still correlates this much
constexpr double kDriftLimit = .5;         // ...and moves no corner further than this (source px): the drift check
constexpr std::size_t kDriftLevels = 2;    // the drift check refines on the two finest levels
constexpr double kLossQuality = .55;       // below: lost (the region no longer matches)
constexpr double kMinCoverage = .25;       // below: lost (the region left the frame)
constexpr int kRefreshFrames = 8;          // key-verified good frames between internal reference refreshes
constexpr double kRefreshQuality = .8;
constexpr double kHeldMargin = 96;         // relocalisation crop margin around the held region (source px)
constexpr int kFeatures = 300;
constexpr double kFeatureThreshold = 2;    // RANSAC inlier distance, source px
constexpr double kBackwardLimit = 1;       // KLT forward-backward limit, source px

int parameters(Model model) noexcept {
  switch (model) {
    case Model::translation: return 2;
    case Model::similarity: return 4;
    case Model::affine: return 6;
    case Model::perspective: break;
  }
  return 8;
}
// d W / d p at the identity, in normalised template coordinates.
void jacobian(Model model, double x, double y, double* jx, double* jy) noexcept {
  switch (model) {
    case Model::translation: jx[0] = 1; jx[1] = 0; jy[0] = 0; jy[1] = 1; return;
    case Model::similarity:
      jx[0] = x; jx[1] = -y; jx[2] = 1; jx[3] = 0; jy[0] = y; jy[1] = x; jy[2] = 0; jy[3] = 1; return;
    case Model::affine: case Model::perspective:
      jx[0] = x; jx[1] = 0; jx[2] = y; jx[3] = 0; jx[4] = 1; jx[5] = 0;
      jy[0] = 0; jy[1] = x; jy[2] = 0; jy[3] = y; jy[4] = 0; jy[5] = 1;
      if (model == Model::perspective) { jx[6] = -x * x; jx[7] = -x * y; jy[6] = -x * y; jy[7] = -y * y; }
      return;
  }
}
cv::Matx33d increment(Model model, const double* p) noexcept {
  switch (model) {
    case Model::translation: return {1, 0, p[0], 0, 1, p[1], 0, 0, 1};
    case Model::similarity: return {1 + p[0], -p[1], p[2], p[1], 1 + p[0], p[3], 0, 0, 1};
    case Model::affine: return {1 + p[0], p[2], p[4], p[1], 1 + p[3], p[5], 0, 0, 1};
    case Model::perspective: break;
  }
  return {1 + p[0], p[2], p[4], p[1], 1 + p[3], p[5], p[6], p[7], 1};
}
bool finite(const cv::Matx33d& m) noexcept {
  for (int i = 0; i < 9; ++i) if (!std::isfinite(m.val[i])) return false;
  return std::abs(m(2, 2)) > 1e-12;
}
cv::Matx33d normalized(cv::Matx33d m) noexcept {
  const double s = m(2, 2);
  if (std::abs(s) > 1e-300) for (int i = 0; i < 9; ++i) m.val[i] /= s;
  return m;
}
cv::Point2d map(const cv::Matx33d& h, cv::Point2d p) noexcept {
  const double w = h(2, 0) * p.x + h(2, 1) * p.y + h(2, 2);
  return {(h(0, 0) * p.x + h(0, 1) * p.y + h(0, 2)) / w, (h(1, 0) * p.x + h(1, 1) * p.y + h(1, 2)) / w};
}
cv::Point2d point(core::Point p) noexcept { return {p.x, p.y}; }
core::SurfaceQuad quad_of(const cv::Matx33d& h, const core::SurfaceQuad& key) noexcept {
  core::SurfaceQuad result{};
  for (std::size_t i = 0; i < 4; ++i) { const auto p = map(h, point(key[i])); result[i] = {p.x, p.y}; }
  return result;
}
std::vector<cv::Point> polygon_px(const std::vector<cv::Point2d>& polygon, cv::Point origin, int shift) {
  std::vector<cv::Point> result;
  const double scale = double(1 << shift);
  // Source coordinates put pixel c's centre at c + .5; fillPoly takes pixel centres at integers.
  for (const auto& p : polygon) result.emplace_back(int(std::lround((p.x - .5 - origin.x) * scale)), int(std::lround((p.y - .5 - origin.y) * scale)));
  return result;
}
cv::Rect bounds(const std::vector<cv::Point2d>& polygon, double margin, cv::Size frame) {
  double x0 = 1e18, y0 = 1e18, x1 = -1e18, y1 = -1e18;
  for (const auto& p : polygon) { x0 = std::min(x0, p.x); y0 = std::min(y0, p.y); x1 = std::max(x1, p.x); y1 = std::max(y1, p.y); }
  if (polygon.empty() || !std::isfinite(x0) || !std::isfinite(x1) || !std::isfinite(y0) || !std::isfinite(y1)) return {};
  const auto clamp = [](double v, int high) { return static_cast<int>(std::clamp(v, 0., double(high))); };
  const int l = clamp(std::floor(x0 - margin), frame.width), t = clamp(std::floor(y0 - margin), frame.height);
  const int r = clamp(std::ceil(x1 + margin), frame.width), b = clamp(std::ceil(y1 + margin), frame.height);
  return r > l && b > t ? cv::Rect(l, t, r - l, b - t) : cv::Rect();
}
std::vector<cv::Point2d> mapped(const cv::Matx33d& h, const std::vector<cv::Point2d>& polygon) {
  std::vector<cv::Point2d> result; result.reserve(polygon.size());
  for (const auto& p : polygon) result.push_back(map(h, p));
  return result;
}
inline bool bilinear(const cv::Mat& m, double x, double y, float& out) noexcept {
  if (!(x >= 0 && y >= 0 && x < m.cols - 1 && y < m.rows - 1)) return false;
  const int x0 = int(x), y0 = int(y);
  const float fx = float(x - x0), fy = float(y - y0);
  const float* r0 = m.ptr<float>(y0) + x0;
  const float* r1 = m.ptr<float>(y0 + 1) + x0;
  out = (r0[0] * (1 - fx) + r0[1] * fx) * (1 - fy) + (r1[0] * (1 - fx) + r1[1] * fx) * fy;
  return true;
}
// A frame's float crop and its pyramid (level l: 2^l source px per pixel), and its analysis mask
// (null: every pixel usable): samples landing on masked pixels never vote.
struct Pyramid final {
  cv::Rect crop;
  std::vector<cv::Mat> levels;
  const core::AnalysisMask* mask{};
};
// Whether the source position (pixel centres at +.5) falls on a masked pixel.
inline bool masked_at(const core::AnalysisMask* mask, double x, double y) noexcept {
  if (!mask || mask->usable.empty() || !(x >= 0) || !(y >= 0)) return false;
  const auto ix = std::size_t(x), iy = std::size_t(y);
  return ix < mask->width && iy < mask->height && !mask->usable[iy * mask->width + ix];
}
// A sample's use under `mask` at a pyramid level of `scale` source px per pixel: its own pixel at
// the source level; at coarser levels every source pixel within `scale` of it (the downsampled
// pixels it interpolates blend them, review m7). Lens canvas pixels outside the raw frame make it
// unusable without counting as masked (the surface leaves the footage, review m9).
enum class SampleUse : std::uint8_t { usable, masked, outside };
inline SampleUse sample_use(const core::AnalysisMask* mask, double x, double y, double scale) noexcept {
  if (!mask || mask->usable.empty()) return SampleUse::usable;
  if (scale <= 1) {
    if (!masked_at(mask, x, y)) return SampleUse::usable;
    return mask->coverage.test(int(x), int(y)) || !mask->outside ? SampleUse::masked : SampleUse::outside;
  }
  const int r = int(std::ceil(scale)), ix = int(std::floor(x)), iy = int(std::floor(y));
  if (mask->any() && mask->coverage.any(ix - r, iy - r, ix + r + 1, iy + r + 1)) return SampleUse::masked;
  if (mask->outside && mask->outside->any(ix - r, iy - r, ix + r + 1, iy + r + 1)) return SampleUse::outside;
  return SampleUse::usable;
}
// AND the usable pixels of `mask` into `region` (a crop at `origin`).
void cut_masked(cv::Mat& region, cv::Point origin, const core::AnalysisMask* mask) {
  if (!mask || mask->usable.empty()) return;
  const cv::Rect frame(0, 0, int(mask->width), int(mask->height));
  const cv::Rect crop = cv::Rect(origin, region.size()) & frame;
  if (crop.area() <= 0) return;
  const cv::Mat usable(int(mask->height), int(mask->width), CV_8U, const_cast<std::uint8_t*>(mask->usable.data()));
  cv::Mat part = region(crop - origin);
  cv::bitwise_and(part, usable(crop), part);
}
Pyramid pyramid_of(const core::ImagePixels& image, cv::Rect crop, int levels) {
  Pyramid result; result.crop = crop;
  cv::Mat gray = channel(image, crop), base;
  gray.convertTo(base, CV_32F);
  result.levels.push_back(base);
  for (int l = 1; l < levels; ++l) { cv::Mat down; cv::pyrDown(result.levels.back(), down); result.levels.push_back(down); }
  return result;
}
// The photometric template of one frame over the tracking region (minus the exclusion): per
// level the normalised sample coordinates, intensities, steepest-descent images and Hessian of the
// inverse compositional fit for the track's model. Immutable once built (lanes share it).
struct Template final {
  struct Level final {
    std::vector<cv::Point2f> points; // normalised template coordinates
    std::vector<float> values, descent; // descent: n per point
    cv::Mat hessian; // n x n
  };
  Model model{Model::perspective};
  int n{8};
  cv::Point2d centre; double k{1}; // normalisation: x' = (x - centre) * k (source px)
  double gradient{1}; // RMS intensity gradient per source px over the finest level's samples
  std::vector<Level> levels; // fine first
  std::vector<cv::Point2d> region, exclusion; // in this frame's source px
  std::shared_ptr<void> accounting;
};
cv::Matx33d normaliser(const Template& t) noexcept { return {t.k, 0, -t.k * t.centre.x, 0, t.k, -t.k * t.centre.y, 0, 0, 1}; }
std::shared_ptr<const Template> build_template(const core::ImagePixels& image, std::vector<cv::Point2d> region,
    std::vector<cv::Point2d> exclusion, Model model, const core::AnalysisMask* usable = nullptr) {
  const cv::Size frame(int(image.width), int(image.height));
  const auto crop = bounds(region, 2, frame);
  if (crop.area() < int(kMinSamples)) return {};
  cv::Mat mask = cv::Mat::zeros(crop.size(), CV_8U);
  constexpr int shift = 4;
  const std::vector<std::vector<cv::Point>> fill{polygon_px(region, crop.tl(), shift)};
  cv::fillPoly(mask, fill, cv::Scalar(255), cv::LINE_8, shift);
  if (exclusion.size() >= 3) {
    const std::vector<std::vector<cv::Point>> cut{polygon_px(exclusion, crop.tl(), shift)};
    cv::fillPoly(mask, cut, cv::Scalar(0), cv::LINE_8, shift);
  }
  cut_masked(mask, crop.tl(), usable); // the analysis masks of this frame (spec 9)
  int levels = 1;
  while (levels < kMaxLevels && std::min(crop.width, crop.height) / (1 << levels) >= kMinLevelSize) ++levels;
  const auto source = pyramid_of(image, crop, levels);
  cv::Scalar mean, deviation; cv::meanStdDev(source.levels[0], mean, deviation, mask);
  if (deviation[0] < kMinDeviation) return {};
  auto result = std::make_shared<Template>();
  result->model = model; result->n = parameters(model);
  result->centre = {crop.x + crop.width * .5, crop.y + crop.height * .5};
  result->k = 2. / std::max(crop.width, crop.height);
  result->region = std::move(region); result->exclusion = std::move(exclusion);
  std::size_t bytes{};
  cv::Mat level_mask = mask;
  const int n = result->n;
  for (int l = 0; l < levels; ++l) {
    if (l) {
      cv::Mat down; cv::resize(level_mask, down, source.levels[std::size_t(l)].size(), 0, 0, cv::INTER_AREA);
      cv::threshold(down, level_mask, 254, 255, cv::THRESH_BINARY);
    }
    const auto& image_level = source.levels[std::size_t(l)];
    cv::Mat gx, gy;
    cv::Sobel(image_level, gx, CV_32F, 1, 0, 3, 1. / 8); cv::Sobel(image_level, gy, CV_32F, 0, 1, 3, 1. / 8);
    std::size_t count{};
    for (int y = 1; y < level_mask.rows - 1; ++y) {
      const auto* row = level_mask.ptr<std::uint8_t>(y);
      for (int x = 1; x < level_mask.cols - 1; ++x) count += row[x] != 0;
    }
    if (l == 0 && count < kMinSamples) return {};
    if (count < 16) break;
    const int stride = std::max(1, int(std::ceil(std::sqrt(double(count) / double(kSampleBudget)))));
    auto& level = result->levels.emplace_back();
    const double scale = double(1 << l);
    double h[64]{};
    double jx[8], jy[8];
    double gradient{};
    for (int y = 1; y < level_mask.rows - 1; y += stride) {
      const auto* row = level_mask.ptr<std::uint8_t>(y);
      for (int x = 1 + (y / stride) % stride; x < level_mask.cols - 1; x += stride) {
        if (!row[x]) continue;
        const cv::Point2d full(crop.x + (x + .5) * scale, crop.y + (y + .5) * scale);
        const cv::Point2f p(float((full.x - result->centre.x) * result->k), float((full.y - result->centre.y) * result->k));
        // Gradients in normalised units: d/dx' = (d/dx_full) / k, with d/dx_full = (level gradient) / 2^l.
        const double tx = gx.at<float>(y, x) / (scale * result->k), ty = gy.at<float>(y, x) / (scale * result->k);
        jacobian(model, p.x, p.y, jx, jy);
        if (l == 0) gradient += double(gx.at<float>(y, x)) * gx.at<float>(y, x) + double(gy.at<float>(y, x)) * gy.at<float>(y, x);
        level.points.push_back(p); level.values.push_back(image_level.at<float>(y, x));
        double sd[8];
        for (int i = 0; i < n; ++i) { sd[i] = tx * jx[i] + ty * jy[i]; level.descent.push_back(float(sd[i])); }
        for (int i = 0; i < n; ++i) for (int j = i; j < n; ++j) h[i * 8 + j] += sd[i] * sd[j];
      }
    }
    level.hessian = cv::Mat(n, n, CV_64F);
    for (int i = 0; i < n; ++i) for (int j = 0; j < n; ++j) level.hessian.at<double>(i, j) = h[std::min(i, j) * 8 + std::max(i, j)];
    if (l == 0 && !level.points.empty()) result->gradient = std::max(1e-6, std::sqrt(gradient / double(level.points.size())));
    bytes += level.points.size() * (sizeof(cv::Point2f) + sizeof(float) * std::size_t(1 + n));
  }
  if (result->levels.empty()) return {};
  result->accounting = core::PlaybackCache::instance().reserve(bytes);
  if (!result->accounting) throw std::runtime_error("Surface tracking memory budget exhausted");
  return result;
}
struct Fit final {
  cv::Matx33d warp; // template px -> image px
  double quality{}, coverage{};
  bool ok{};
  double residual{}; // the final pass's gain/bias residual (template intensity units)
  double masked{};   // the final pass's share of samples under analysis masks
};
// One evaluation pass at `level`: warped intensities, gain/bias and the normalised correlation.
// With `descent`, also the inverse compositional increment (false when it cannot be solved).
// residual: RMS of the gain/bias-matched residual a I + b - T (template intensity units).
// masked: the share of samples an analysis mask covers (they leave the fit like off-frame ones).
struct Pass final { double zncc{}, coverage{}, residual{}, masked{}; bool solved{}; double step[8]{}; };
Pass evaluate(const Template& t, std::size_t index, const cv::Mat& image, cv::Point origin, double scale, const cv::Matx33d& warp_n,
    bool descent, std::vector<float>& warped, std::vector<std::uint8_t>& valid, const core::AnalysisMask* mask) {
  const auto& level = t.levels[index];
  const auto count = level.points.size();
  warped.resize(count); valid.resize(count);
  double si{}, st{}, sii{}, stt{}, sit{};
  std::size_t used{}, covered{};
  const double inv_k = 1 / t.k;
  for (std::size_t i = 0; i < count; ++i) {
    const auto& p = level.points[i];
    const double w = warp_n(2, 0) * p.x + warp_n(2, 1) * p.y + warp_n(2, 2);
    const double qx = (warp_n(0, 0) * p.x + warp_n(0, 1) * p.y + warp_n(0, 2)) / w;
    const double qy = (warp_n(1, 0) * p.x + warp_n(1, 1) * p.y + warp_n(1, 2)) / w;
    const double fx = qx * inv_k + t.centre.x, fy = qy * inv_k + t.centre.y;
    float value{};
    valid[i] = w > 0 && bilinear(image, (fx - origin.x) / scale - .5, (fy - origin.y) / scale - .5, value);
    if (valid[i]) if (const auto use = sample_use(mask, fx, fy, scale); use != SampleUse::usable) { valid[i] = false; covered += use == SampleUse::masked; }
    if (!valid[i]) continue;
    warped[i] = value; ++used;
    const double tv = level.values[i];
    si += value; st += tv; sii += double(value) * value; stt += tv * tv; sit += double(value) * tv;
  }
  Pass result;
  result.coverage = count ? double(used) / double(count) : 0;
  result.masked = count ? double(covered) / double(count) : 0;
  if (used < 16) return result;
  const double n = double(used);
  const double vi = sii - si * si / n, vt = stt - st * st / n, c = sit - si * st / n;
  if (vi <= 1e-9 || vt <= 1e-9) return result;
  result.zncc = c / std::sqrt(vi * vt);
  // The least-squares gain/bias residual: sum (a I + b - T)^2 = vt (1 - zncc^2).
  result.residual = std::sqrt(std::max(0., vt * (1 - result.zncc * result.zncc)) / n);
  if (!descent) return result;
  // Gain/bias: I' = a I + b best matches the template; residual e = I' - T.
  const double a = c / vi, b = (st - a * si) / n;
  const int m = t.n;
  double g[8]{};
  cv::Mat hessian;
  // Samples outside the frame leave the Hessian: when few are invalid, their contributions are
  // subtracted from the precomputed one (cost ~ invalid samples), otherwise the valid ones are summed.
  const std::size_t invalid = count - used;
  const bool partial = invalid != 0, subtract = partial && invalid * 2 < count;
  double h[64]{};
  for (std::size_t i = 0; i < count; ++i) {
    const float* sd = &level.descent[i * std::size_t(m)];
    if (!valid[i]) {
      if (subtract) for (int j = 0; j < m; ++j) for (int k = j; k < m; ++k) h[j * 8 + k] += double(sd[j]) * sd[k];
      continue;
    }
    const double e = a * warped[i] + b - level.values[i];
    for (int j = 0; j < m; ++j) g[j] += sd[j] * e;
    if (partial && !subtract) for (int j = 0; j < m; ++j) for (int k = j; k < m; ++k) h[j * 8 + k] += double(sd[j]) * sd[k];
  }
  if (partial) {
    hessian = cv::Mat(m, m, CV_64F);
    for (int j = 0; j < m; ++j) for (int k = 0; k < m; ++k) {
      const double part = h[std::min(j, k) * 8 + std::max(j, k)];
      hessian.at<double>(j, k) = subtract ? level.hessian.at<double>(j, k) - part : part;
    }
  } else hessian = level.hessian;
  cv::Mat rhs(m, 1, CV_64F, g), solution;
  if (!cv::solve(hessian, rhs, solution, cv::DECOMP_CHOLESKY)) return result;
  for (int j = 0; j < m; ++j) result.step[j] = solution.at<double>(j);
  result.solved = true;
  return result;
}
// Coarse-to-fine inverse compositional refinement of `warp` (template px -> image px) on at most
// `max_levels` of the finest levels.
Fit refine(const Template& t, const Pyramid& image, cv::Matx33d warp, std::size_t max_levels = kMaxLevels) {
  const auto n = normaliser(t);
  auto warp_n = normalized(n * warp * n.inv());
  thread_local std::vector<float> warped; thread_local std::vector<std::uint8_t> valid;
  Fit result{warp, 0, 0, false};
  const auto top = std::min({t.levels.size(), image.levels.size(), max_levels});
  for (std::size_t index = top; index-- > 0;) {
    const double scale = double(1 << index);
    const int limit = index + 1 == top ? 40 : 20;
    for (int iteration = 0; iteration < limit; ++iteration) {
      const auto pass = evaluate(t, index, image.levels[index], image.crop.tl(), scale, warp_n, true, warped, valid, image.mask);
      if (!pass.solved) break;
      const auto delta = increment(t.model, pass.step);
      const auto inverse = delta.inv();
      if (!finite(inverse)) return result;
      warp_n = normalized(warp_n * inverse);
      if (!finite(warp_n)) return result;
      // Converged when no template corner moves by more than a fiftieth of a level pixel.
      double moved{};
      for (const auto& c : {cv::Point2d(-1, -1), cv::Point2d(1, -1), cv::Point2d(1, 1), cv::Point2d(-1, 1)}) {
        const auto q = map(delta, c);
        moved = std::max(moved, std::hypot(q.x - c.x, q.y - c.y) / t.k);
      }
      if (moved < .02 * scale) break;
    }
  }
  const auto final_pass = evaluate(t, 0, image.levels[0], image.crop.tl(), 1, warp_n, false, warped, valid, image.mask);
  result.warp = normalized(n.inv() * warp_n * n);
  result.quality = final_pass.zncc; result.coverage = final_pass.coverage; result.residual = final_pass.residual;
  result.masked = final_pass.masked;
  result.ok = finite(result.warp) && std::isfinite(result.quality);
  return result;
}
// The correlation of a template under a fixed warp (no refinement): the drift check.
double agreement(const Template& t, const Pyramid& image, const cv::Matx33d& warp) {
  const auto n = normaliser(t);
  thread_local std::vector<float> warped; thread_local std::vector<std::uint8_t> valid;
  return evaluate(t, 0, image.levels[0], image.crop.tl(), 1, normalized(n * warp * n.inv()), false, warped, valid, image.mask).zncc;
}
// The last valid frame's 8-bit crop around the region, kept over excluded frames: relocalisation
// on the next enabled frame starts from its feature motion to that frame.
struct Held final {
  cv::Mat gray;
  cv::Rect crop;
  std::shared_ptr<void> accounting;
};
struct State final : core::AnalysisSurfaceState {
  std::shared_ptr<const Template> key, reference;
  core::SurfaceQuad key_corners{};
  cv::Matx33d to_previous = cv::Matx33d::eye(); // key px -> the last tracked frame's px
  cv::Matx33d to_reference = cv::Matx33d::eye(); // key px -> the reference frame's px
  core::SurfaceTrackSettings settings;
  bool refine{true};
  int good{}; // key-verified good frames since the last reference refresh
  std::shared_ptr<const Held> held;
};
std::vector<cv::Point2d> polygon_of(const core::SurfaceQuad& quad, const std::vector<core::Point>& uv) {
  std::vector<cv::Point2d> result;
  for (const auto& p : core::surface_polygon_source(quad, uv)) result.push_back(point(p));
  return result;
}
// Frame-to-frame motion of features inside the region (minus the exclusion) on `previous`: the
// model's robust fit (RANSAC) and its inlier pairs. None: too few features or inliers.
struct Motion final {
  cv::Matx33d step = cv::Matx33d::eye();
  std::vector<cv::Point2f> from, to;
  bool ok{};
};
// `a`, `b`: the two frames' 8-bit crops at `crop`; `inner`: the region's in-frame bounds.
Motion feature_motion(const cv::Mat& a, const cv::Mat& b, cv::Rect crop, cv::Rect inner, const std::vector<cv::Point2d>& region,
    const std::vector<cv::Point2d>& exclusion, Model model, int pyramid_levels, const core::AnalysisMask* mask_a,
    const core::AnalysisMask* mask_b) {
  Motion result;
  cv::Mat mask = cv::Mat::zeros(crop.size(), CV_8U);
  constexpr int shift = 4;
  const std::vector<std::vector<cv::Point>> fill{polygon_px(region, crop.tl(), shift)};
  cv::fillPoly(mask, fill, cv::Scalar(255), cv::LINE_8, shift);
  if (exclusion.size() >= 3) {
    const std::vector<std::vector<cv::Point>> cut{polygon_px(exclusion, crop.tl(), shift)};
    cv::fillPoly(mask, cut, cv::Scalar(0), cv::LINE_8, shift);
  }
  cut_masked(mask, crop.tl(), mask_a); // features only on usable pixels
  std::vector<cv::Point2f> corners;
  const double spacing = std::max(5., std::sqrt(double(inner.area()) / kFeatures) * .7);
  cv::goodFeaturesToTrack(a, corners, kFeatures, .01, spacing, mask, 5);
  const std::size_t needed = model == Model::translation ? 3 : model == Model::perspective ? 8 : 6;
  if (corners.size() < needed) return result;
  std::vector<cv::Mat> pa, pb;
  const cv::Size window(21, 21);
  cv::buildOpticalFlowPyramid(a, pa, window, pyramid_levels); cv::buildOpticalFlowPyramid(b, pb, window, pyramid_levels);
  std::vector<cv::Point2f> moved, back; std::vector<unsigned char> ok, ok_back; std::vector<float> err;
  const auto criteria = cv::TermCriteria(cv::TermCriteria::COUNT | cv::TermCriteria::EPS, 30, .01);
  cv::calcOpticalFlowPyrLK(pa, pb, corners, moved, ok, err, window, pyramid_levels, criteria);
  cv::calcOpticalFlowPyrLK(pb, pa, moved, back, ok_back, err, window, pyramid_levels, criteria);
  std::vector<cv::Point2f> from, to;
  const cv::Point2f offset(float(crop.x) + .5f, float(crop.y) + .5f); // pixel index -> source coordinates
  for (std::size_t i = 0; i < corners.size(); ++i)
    if (ok[i] && ok_back[i] && cv::norm(back[i] - corners[i]) <= kBackwardLimit && !masked_at(mask_b, moved[i].x + offset.x, moved[i].y + offset.y)) {
      from.push_back(corners[i] + offset); to.push_back(moved[i] + offset);
    }
  if (from.size() < needed) return result;
  std::vector<unsigned char> inliers;
  cv::Matx33d step = cv::Matx33d::eye();
  if (model == Model::translation) {
    std::vector<float> dx, dy;
    for (std::size_t i = 0; i < from.size(); ++i) { dx.push_back(to[i].x - from[i].x); dy.push_back(to[i].y - from[i].y); }
    std::nth_element(dx.begin(), dx.begin() + std::ptrdiff_t(dx.size() / 2), dx.end());
    std::nth_element(dy.begin(), dy.begin() + std::ptrdiff_t(dy.size() / 2), dy.end());
    step(0, 2) = dx[dx.size() / 2]; step(1, 2) = dy[dy.size() / 2];
    inliers.resize(from.size());
    for (std::size_t i = 0; i < from.size(); ++i)
      inliers[i] = std::hypot(to[i].x - from[i].x - step(0, 2), to[i].y - from[i].y - step(1, 2)) <= kFeatureThreshold;
  } else if (model == Model::perspective) {
    const cv::Mat h = cv::findHomography(from, to, cv::RANSAC, kFeatureThreshold, inliers, 2000, .999);
    if (h.empty()) return result;
    step = normalized(cv::Matx33d(h));
  } else {
    const cv::Mat m = model == Model::affine ? cv::estimateAffine2D(from, to, inliers, cv::RANSAC, kFeatureThreshold) :
        cv::estimateAffinePartial2D(from, to, inliers, cv::RANSAC, kFeatureThreshold);
    if (m.empty()) return result;
    step = {m.at<double>(0, 0), m.at<double>(0, 1), m.at<double>(0, 2), m.at<double>(1, 0), m.at<double>(1, 1), m.at<double>(1, 2), 0, 0, 1};
  }
  if (!finite(step)) return result;
  for (std::size_t i = 0; i < from.size(); ++i) if (inliers[i]) { result.from.push_back(from[i]); result.to.push_back(to[i]); }
  if (result.from.size() < needed) return result;
  result.step = step; result.ok = true;
  return result;
}
// Between consecutive frames: crops around the region with room for one frame's motion.
Motion feature_motion(const core::ImagePixels& previous, const core::ImagePixels& next, const std::vector<cv::Point2d>& region,
    const std::vector<cv::Point2d>& exclusion, Model model, const core::AnalysisMask* mask_a, const core::AnalysisMask* mask_b) {
  const cv::Size frame(int(previous.width), int(previous.height));
  const auto inner = bounds(region, 0, frame);
  if (inner.area() < 64) return {};
  const auto crop = bounds(region, std::max(48., .25 * std::max(inner.width, inner.height)), frame);
  return feature_motion(channel(previous, crop), channel(next, crop), crop, inner, region, exclusion, model, 3, mask_a, mask_b);
}
// After excluded frames: from the held last valid frame (a wider crop and one more KLT level for
// the motion during the gap).
Motion feature_motion(const Held& held, const core::ImagePixels& next, const std::vector<cv::Point2d>& region,
    const std::vector<cv::Point2d>& exclusion, Model model, const core::AnalysisMask* mask_b) {
  const auto inner = bounds(region, 0, cv::Size(int(next.width), int(next.height))) & held.crop;
  if (inner.area() < 64 || held.crop.area() <= 0) return {};
  return feature_motion(held.gray, channel(next, held.crop), held.crop, inner, region, exclusion, model, 4, nullptr, mask_b);
}
// RMS residual (source px) of the inlier feature pairs under `step`; none without features.
std::optional<double> feature_error(const Motion& motion, const cv::Matx33d& step) {
  if (motion.from.empty()) return std::nullopt;
  double sum{};
  for (std::size_t i = 0; i < motion.from.size(); ++i) {
    const auto p = map(step, {motion.from[i].x, motion.from[i].y});
    sum += (p.x - motion.to[i].x) * (p.x - motion.to[i].x) + (p.y - motion.to[i].y) * (p.y - motion.to[i].y);
  }
  return std::sqrt(sum / double(motion.from.size()));
}
// A frame's crop for the refinement: where the region is predicted, with room for the residual motion.
cv::Rect refine_crop(const Template& t, const cv::Matx33d& warp, cv::Size frame) {
  const auto predicted = mapped(warp, t.region);
  const auto inner = bounds(predicted, 0, {1 << 20, 1 << 20});
  return bounds(predicted, std::max(32., .15 * std::max(inner.width, inner.height)), frame);
}
cv::Matx33d matrix(const core::ProjectiveTransform& p) noexcept {
  const auto& c = p.coefficients;
  return {c[0], c[1], c[2], c[3], c[4], c[5], c[6], c[7], c[8]};
}
double corner_distance(const core::SurfaceQuad& a, const core::SurfaceQuad& b) noexcept {
  double result{};
  for (std::size_t i = 0; i < 4; ++i) result = std::max(result, std::hypot(a[i].x - b[i].x, a[i].y - b[i].y));
  return result;
}
} // namespace
std::shared_ptr<const core::AnalysisSurfaceState> planar_key(const core::ImagePixels& key, const core::AnalysisSurfaceKey& request,
    const core::AnalysisMask* mask) {
  if (!core::valid_surface_settings(request.settings) || !core::surface_homography(request.corners)) return {};
  auto region = polygon_of(request.corners, request.settings.region);
  auto exclusion = polygon_of(request.corners, request.settings.exclusion);
  auto state = std::make_shared<State>();
  state->key = build_template(key, std::move(region), std::move(exclusion), request.settings.model, mask);
  if (!state->key) return {};
  state->key_corners = request.corners; state->settings = request.settings; state->refine = request.refine;
  return state;
}
std::shared_ptr<const core::AnalysisSurfaceState> planar_resume(const std::shared_ptr<const core::AnalysisSurfaceState>& key_state,
    const core::SurfaceQuad& corners, const core::ImagePixels& start, const core::AnalysisMask* mask) {
  const auto* key = dynamic_cast<const State*>(key_state.get());
  if (!key || !key->key) return {};
  const auto from = core::surface_homography(key->key_corners), to = core::surface_homography(corners);
  const auto inverse = from ? from->inverted() : std::nullopt;
  if (!inverse || !to) return {};
  // Key px -> the start sample's px: H(sample quad) H(key quad)^-1.
  const auto warp = normalized(matrix(*to) * matrix(*inverse));
  if (!finite(warp)) return {};
  auto state = std::make_shared<State>(*key);
  state->to_previous = warp; state->good = 0; state->held.reset(); state->reference.reset();
  // The start sample was itself fitted against (or verified by) this key: its frame is the first
  // internal reference, which every result still has to pass the key's drift check with.
  if (state->refine)
    if (auto reference = build_template(start, mapped(warp, key->key->region), mapped(warp, key->key->exclusion), key->key->model, mask)) {
      state->reference = std::move(reference); state->to_reference = warp;
    }
  return state;
}
std::shared_ptr<const core::AnalysisSurfaceState> planar_hold(const std::shared_ptr<const core::AnalysisSurfaceState>& surface,
    const core::ImagePixels& last) {
  const auto* state = dynamic_cast<const State*>(surface.get());
  if (!state || !state->key) return surface;
  const cv::Size frame(int(last.width), int(last.height));
  const auto region = mapped(state->to_previous, state->key->region);
  const auto inner = bounds(region, 0, frame);
  const auto crop = bounds(region, std::max(kHeldMargin, .5 * std::max(inner.width, inner.height)), frame);
  auto next = std::make_shared<State>(*state);
  next->held.reset();
  if (crop.area() > 0) {
    auto held = std::make_shared<Held>();
    held->crop = crop; held->gray = channel(last, crop).clone();
    held->accounting = core::PlaybackCache::instance().reserve(held->gray.total() * held->gray.elemSize());
    if (!held->accounting) throw std::runtime_error("Surface tracking memory budget exhausted");
    next->held = std::move(held);
  }
  return next;
}
core::AnalysisSurfaceMatch planar_step(const core::ImagePixels& previous, const core::ImagePixels& next, const core::AnalysisSurfaceStep& step,
    const core::AnalysisMask* mask_previous, const core::AnalysisMask* mask_next) {
  core::AnalysisSurfaceMatch result;
  const auto* state = dynamic_cast<const State*>(step.state.get());
  if (!state || !state->key) { result.loss = core::AnalysisLoss::unreliable; return result; }
  if (previous.width != next.width || previous.height != next.height) throw std::runtime_error("Tracking source dimensions changed");
  const auto& key = *state->key;
  result.corners = quad_of(state->to_previous, state->key_corners);
  const cv::Size frame(int(next.width), int(next.height));
  // 1. Feature initialisation from the previous frame, or after excluded frames from the held last
  // valid frame (none held: the direct refinement starts from the held homography).
  const auto region = mapped(state->to_previous, key.region), exclusion = mapped(state->to_previous, key.exclusion);
  Motion motion;
  if (!step.relocalise) motion = feature_motion(previous, next, region, exclusion, key.model, mask_previous, mask_next);
  else if (state->held) motion = feature_motion(*state->held, next, region, exclusion, key.model, mask_next);
  const cv::Matx33d initial = normalized(motion.step * state->to_previous);
  cv::Matx33d warp = initial;
  double quality{}, coverage{}, residual{}, masked{}, gradient = key.gradient;
  std::optional<double> drift;
  bool fitted{};
  if (!state->refine) {
    if (!motion.ok) { result.loss = core::AnalysisLoss::texture; return result; }
    const auto crop = refine_crop(key, warp, frame);
    if (crop.area() <= 0) { result.loss = core::AnalysisLoss::edge; return result; }
    auto image = pyramid_of(next, crop, 1);
    image.mask = mask_next;
    quality = agreement(key, image, warp);
    coverage = 1; fitted = true;
  } else {
    // 2. Direct refinement over the whole region against the key...
    const auto crop = refine_crop(key, initial, frame);
    if (crop.area() <= 0) { result.loss = core::AnalysisLoss::edge; return result; }
    auto image = pyramid_of(next, crop, int(key.levels.size()));
    image.mask = mask_next;
    auto fit = refine(key, image, initial);
    // ...or against the internal reference when the key no longer matches well. Drift check: the
    // key, refined from the reference's result on its finest levels, must still correlate and move
    // no corner further than kDriftLimit; otherwise the key's own fit stands (or the surface is lost).
    if ((!fit.ok || fit.quality < kKeyGood) && state->reference) {
      const auto& reference = *state->reference;
      const auto other = refine(reference, image, normalized(initial * state->to_reference.inv()));
      if (other.ok && other.quality >= kReferenceGood) {
        const auto through = normalized(other.warp * state->to_reference);
        const auto check = refine(key, image, through, kDriftLevels);
        const auto moved = check.ok && check.quality >= kDriftKey ?
            corner_distance(quad_of(through, state->key_corners), quad_of(check.warp, state->key_corners)) : 1e9;
        if (moved <= kDriftLimit) {
          fit = {through, other.quality, other.coverage, true, other.residual, other.masked};
          drift = moved; gradient = reference.gradient;
        }
      }
    }
    if (fit.ok) { warp = fit.warp; quality = fit.quality; coverage = fit.coverage; residual = fit.residual; masked = fit.masked; fitted = true; }
  }
  if (!fitted || !finite(warp)) { result.loss = core::AnalysisLoss::unreliable; return result; }
  const auto corners = quad_of(warp, state->key_corners);
  result.quality = static_cast<float>(std::clamp(quality, 0., 1.));
  // Error (source px): the feature motion's residual under the fit, else (no features survived)
  // the photometric residual in px-equivalent units; at least the drift check's corner difference.
  const auto features = feature_error(motion, normalized(warp * state->to_previous.inv()));
  double error = features ? *features : residual / gradient;
  if (drift) error = std::max(error, *drift);
  result.error = static_cast<float>(error);
  result.reference = drift.has_value();
  if (!core::surface_quad_usable(corners, double(next.width), double(next.height))) { result.loss = core::AnalysisLoss::unreliable; return result; }
  result.corners = corners;
  // Too little of the region left to fit: the masks' share decides whether they or the frame edge took it.
  if (coverage < kMinCoverage) { result.loss = masked > 1 - coverage - masked ? core::AnalysisLoss::masked : core::AnalysisLoss::edge; return result; }
  if (quality < kLossQuality) { result.loss = core::AnalysisLoss::changed; return result; }
  result.valid = true;
  auto next_state = std::make_shared<State>(*state);
  next_state->to_previous = warp; next_state->held.reset();
  // Internal reference refresh from good frames whose geometry the key confirmed (its own fit, or
  // a reference fit that passed the drift check): references never chain on unverified results.
  if (state->refine && quality >= kRefreshQuality && ++next_state->good >= kRefreshFrames) {
    if (auto reference = build_template(next, mapped(warp, key.region), mapped(warp, key.exclusion), key.model, mask_next)) {
      next_state->reference = std::move(reference); next_state->to_reference = warp;
    }
    next_state->good = 0;
  }
  result.state = std::move(next_state);
  return result;
}
std::string planar_provenance() {
  return "planar: GFTT<=300 + KLT 21px/3 levels FB<=1px + RANSAC 2px model fit; inverse-compositional gain/bias-normalised refinement "
         "over the region minus exclusion against the key (<=5 levels, <=24k samples/level), internal reference every 8 key-verified "
         "frames (ZNCC>=.8) when the key fit <.8, accepted when the key refined from it (2 finest levels) keeps ZNCC>=.5 and moves no "
         "corner >.5px; runs from samples track against the key behind; loss: ZNCC<.55, coverage<.25, non-convex quad";
}
} // namespace vecto::motion_analysis
