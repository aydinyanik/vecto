#include "opencv_masked.hpp"
#include <opencv2/imgproc.hpp>
#include <algorithm>
#include <cmath>
#include <limits>

namespace vecto::motion_analysis {
namespace {
// Penalty per px of distance from the box centre among near-equal correlation peaks.
constexpr double kContinuity = .0005;
cv::Mat usable_box(const core::AnalysisMask* mask, cv::Rect box) {
  cv::Mat weights(box.size(), CV_32F, cv::Scalar(1));
  if (!mask || mask->usable.empty()) return weights;
  for (int y = 0; y < box.height; ++y) {
    const int sy = box.y + y;
    if (sy < 0 || sy >= int(mask->height)) continue;
    auto* row = weights.ptr<float>(y);
    const auto* usable = mask->usable.data() + std::size_t(sy) * mask->width;
    for (int x = 0; x < box.width; ++x) {
      const int sx = box.x + x;
      if (sx >= 0 && sx < int(mask->width) && !usable[sx]) row[x] = 0;
    }
  }
  return weights;
}
cv::Mat correlate(const cv::Mat& image, const cv::Mat& templ) {
  cv::Mat out; cv::matchTemplate(image, templ, out, cv::TM_CCORR); return out;
}
// Weighted zero-mean normalised cross-correlation of two equally sized patches; `support`: sum of weights.
double weighted_zncc(const cv::Mat& a, const cv::Mat& b, const cv::Mat& w, double& support) {
  support = cv::sum(w)[0];
  if (support < 4) return 0;
  const double ma = a.dot(w) / support, mb = b.dot(w) / support;
  const cv::Mat da = a - ma, db = b - mb;
  const cv::Mat wa = da.mul(w), wb = db.mul(w);
  const double va = wa.dot(da), vb = wb.dot(db), c = wa.dot(db);
  return va > 1e-9 && vb > 1e-9 ? c / std::sqrt(va * vb) : 0;
}
bool pattern_fits(const cv::Mat& image, const core::PixelCoverage* outside, cv::Point2d center, cv::Size half) {
  return inside(image, center, half) && !reads_outside(outside, center, half);
}
struct Located final {
  core::AnalysisLoss loss{core::AnalysisLoss::none}; // none: found
  cv::Point2d position;
  double zncc{};
};
// The masked match of `reference` (its usable pixels: its weights) on `image` (its usable pixels:
// `mask`) within `search` of `centre`: exhaustive weighted ZNCC, the uniqueness test, then the
// weighted gain/bias inverse-compositional refinement; the ZNCC is that of the returned position.
Located locate(const cv::Mat& image, const core::AnalysisMask* mask, const core::PixelCoverage* outside, const Reference& reference,
    cv::Point2d centre, core::TrackingExtent search) {
  Located result;
  const auto half = reference.half;
  const cv::Size size(2 * half.width + 1, 2 * half.height + 1);
  const double area = double(size.area());
  cv::Mat ones;
  const cv::Mat& template_weights = reference.weights.empty() ? (ones = cv::Mat(size, CV_32F, cv::Scalar(1))) : reference.weights;
  if (cv::sum(template_weights)[0] < kMaskedSupport * area) { result.loss = core::AnalysisLoss::masked; return result; }
  // 1. Every whole-pixel candidate centre within the search box: pixel index k puts the centre at k + .5.
  const int sx = int(std::ceil(search.x)), sy = int(std::ceil(search.y));
  const int kx = int(std::floor(centre.x - .5)), ky = int(std::floor(centre.y - .5));
  const cv::Rect wanted(kx - sx - half.width, ky - sy - half.height, 2 * (sx + half.width) + 1, 2 * (sy + half.height) + 1);
  const cv::Rect box = wanted & cv::Rect(0, 0, image.cols, image.rows);
  if (box.width < size.width || box.height < size.height) { result.loss = core::AnalysisLoss::edge; return result; }
  cv::Mat pixels; image(box).convertTo(pixels, CV_32F);
  cv::Scalar mean, deviation; cv::meanStdDev(pixels, mean, deviation);
  pixels = (pixels - mean[0]) / std::max(deviation[0], 1e-3); // conditioned for float correlation sums
  const cv::Mat image_weights = usable_box(mask, box);
  const cv::Mat& t = reference.normalized;
  const cv::Mat wt = template_weights.mul(t), wtt = wt.mul(t);
  const cv::Mat wi = image_weights.mul(pixels), wii = wi.mul(pixels);
  // The six weighted sums per candidate. A side whose weights are all one needs no correlation for
  // its own sums: a template of ones is a box sum (integral image), an image of ones a constant. The
  // usual near-mask point (a clear pattern, the occluder in its search area) takes 2 correlations.
  const cv::Size out(box.width - size.width + 1, box.height - size.height + 1);
  const auto box_sum = [&](const cv::Mat& m) {
    cv::Mat integral; cv::integral(m, integral, CV_64F);
    cv::Mat result(out, CV_32F);
    for (int y = 0; y < out.height; ++y)
      for (int x = 0; x < out.width; ++x)
        result.at<float>(y, x) = float(integral.at<double>(y + size.height, x + size.width) - integral.at<double>(y, x + size.width) -
                                       integral.at<double>(y + size.height, x) + integral.at<double>(y, x));
    return result;
  };
  const auto constant = [&](double value) { return cv::Mat(out, CV_32F, cv::Scalar(value)); };
  const bool template_whole = reference.weights.empty(), image_whole = cv::countNonZero(image_weights) == int(image_weights.total());
  cv::Mat n, s_t, s_tt, s_i, s_ii, s_ti;
  if (template_whole) {
    n = image_whole ? constant(area) : box_sum(image_weights);
    s_t = image_whole ? constant(cv::sum(t)[0]) : correlate(image_weights, t);
    s_tt = image_whole ? constant(t.dot(t)) : correlate(image_weights, wtt);
    s_i = box_sum(wi); s_ii = box_sum(wii); s_ti = correlate(wi, t);
  } else if (image_whole) {
    n = constant(cv::sum(template_weights)[0]); s_t = constant(cv::sum(wt)[0]); s_tt = constant(cv::sum(wtt)[0]);
    s_i = correlate(pixels, template_weights); s_ii = correlate(pixels.mul(pixels), template_weights); s_ti = correlate(pixels, wt);
  } else {
    n = correlate(image_weights, template_weights); s_t = correlate(image_weights, wt); s_tt = correlate(image_weights, wtt);
    s_i = correlate(wi, template_weights); s_ii = correlate(wii, template_weights); s_ti = correlate(wi, wt);
  }
  cv::Mat score(n.size(), CV_32F, cv::Scalar(-2)); // ZNCC per candidate (-2: no candidate)
  int best_x = -1, best_y = -1;
  double best_score = -std::numeric_limits<double>::infinity();
  for (int y = 0; y < n.rows; ++y)
    for (int x = 0; x < n.cols; ++x) {
      const double count = n.at<float>(y, x);
      if (count < kMaskedSupport * area) continue;
      const double st = s_t.at<float>(y, x), si = s_i.at<float>(y, x);
      const double vt = s_tt.at<float>(y, x) - st * st / count, vi = s_ii.at<float>(y, x) - si * si / count;
      if (vt <= 1e-6 * count || vi <= 1e-6 * count) continue;
      const cv::Point2d candidate(box.x + x + half.width + .5, box.y + y + half.height + .5);
      if (reads_outside(outside, candidate, half)) continue; // a pattern on smeared lens border pixels
      const double zncc = (s_ti.at<float>(y, x) - st * si / count) / std::sqrt(vt * vi);
      score.at<float>(y, x) = float(zncc);
      const double ranked = zncc - kContinuity * std::hypot(candidate.x - centre.x, candidate.y - centre.y);
      if (ranked > best_score) { best_score = ranked; best_x = x; best_y = y; }
    }
  if (best_x < 0) { result.loss = core::AnalysisLoss::masked; return result; }
  // 2. Uniqueness: no other local peak outside the main lobe comes close to the best one, unless the
  // prediction picks the best one out (it lies in the best one's lobe and every rival is at least a
  // lobe further from it: shutter slats or a neighbouring window lie a period away from where the
  // motion puts the point; a prediction between two equal peaks decides nothing).
  const double best_zncc = score.at<float>(best_y, best_x);
  const double lobe = std::max(3., .5 * std::min(half.width, half.height));
  const auto offset = [&](int x, int y) {
    return std::hypot(box.x + x + half.width + .5 - centre.x, box.y + y + half.height + .5 - centre.y);
  };
  const double best_offset = offset(best_x, best_y);
  const bool predicted = best_offset <= lobe;
  for (int y = 0; y < score.rows; ++y)
    for (int x = 0; x < score.cols; ++x) {
      const float value = score.at<float>(y, x);
      if (value < best_zncc - kMaskedUniqueness || std::hypot(x - best_x, y - best_y) <= lobe) continue;
      if (predicted && offset(x, y) >= best_offset + lobe) continue;
      bool peak = true;
      for (int dy = -1; dy <= 1 && peak; ++dy)
        for (int dx = -1; dx <= 1 && peak; ++dx)
          if ((dx || dy) && y + dy >= 0 && y + dy < score.rows && x + dx >= 0 && x + dx < score.cols && score.at<float>(y + dy, x + dx) > value)
            peak = false;
      if (peak) { result.loss = core::AnalysisLoss::unreliable; return result; } // ambiguous: a repeat of the pattern
    }
  const cv::Point2d best(box.x + best_x + half.width + .5, box.y + best_y + half.height + .5);
  // 3. Weighted gain/bias inverse compositional refinement on the usable support.
  auto center = best;
  const auto weights_at = [&](cv::Point2d at) { return template_weights.mul(mask_weights(mask, at, half)); };
  for (int iteration = 0; iteration < 20; ++iteration) {
    if (!pattern_fits(image, outside, center, half)) { center = best; break; }
    const cv::Mat patch = sample(image, half, center);
    const cv::Mat w = weights_at(center);
    const double support = cv::sum(w)[0];
    if (support < kMaskedSupport * area) { center = best; break; }
    const double mp = patch.dot(w) / support, mt = t.dot(w) / support;
    const cv::Mat dp = patch - mp, dt = t - mt;
    const double sp = std::sqrt(std::max(dp.mul(w).dot(dp) / support, 1e-12)), stt = std::sqrt(std::max(dt.mul(w).dot(dt) / support, 1e-12));
    const cv::Mat e = dp / sp - dt / stt;
    const cv::Mat gx = reference.gx / stt, gy = reference.gy / stt;
    const cv::Mat wgx = w.mul(gx), wgy = w.mul(gy);
    const double hxx = wgx.dot(gx), hxy = wgx.dot(gy), hyy = wgy.dot(gy);
    const double det = hxx * hyy - hxy * hxy;
    if (!(det > 1e-12)) break;
    const double bx = wgx.dot(e), by = wgy.dot(e);
    const cv::Point2d step((hyy * bx - hxy * by) / det, (hxx * by - hxy * bx) / det);
    center -= step;
    if (std::hypot(center.x - best.x, center.y - best.y) > 2) { center = best; break; } // stays at its whole-pixel peak
    if (std::hypot(step.x, step.y) < .005) break;
  }
  if (!pattern_fits(image, outside, center, half)) { result.loss = core::AnalysisLoss::edge; return result; }
  // The quality of the returned position (never of an abandoned iterate).
  double support{};
  result.zncc = weighted_zncc(t, sample(image, half, center), weights_at(center), support);
  if (support < kMaskedSupport * area) { result.loss = core::AnalysisLoss::masked; return result; }
  result.position = center;
  return result;
}
} // namespace
bool mask_near(const core::AnalysisMask* mask, cv::Point2d center, cv::Size reach) noexcept {
  if (!mask || !mask->any()) return false;
  // Pixels a pattern within the reach can read (bilinear: one more on the high side).
  const int x = int(std::floor(center.x - .5)), y = int(std::floor(center.y - .5));
  return mask->coverage.any(x - reach.width - 1, y - reach.height - 1, x + reach.width + 3, y + reach.height + 3);
}
bool reads_outside(const core::PixelCoverage* outside, cv::Point2d center, cv::Size half) noexcept {
  if (!outside) return false;
  const int x = int(std::floor(center.x - .5)), y = int(std::floor(center.y - .5));
  return outside->any(x - half.width, y - half.height, x + half.width + 2, y + half.height + 2);
}
double usable_share(const core::AnalysisMask* mask, cv::Point2d center, cv::Size half) {
  if (!mask || mask->usable.empty()) return 1;
  return cv::mean(mask_weights(mask, center, half))[0];
}
core::AnalysisMatch masked_point_match(const cv::Mat& a, const cv::Mat& b, const core::AnalysisMask* mask_a, const core::AnalysisMask* mask_b,
    const core::PixelCoverage* outside, const std::shared_ptr<const Reference>& reference, cv::Point2d start,
    std::optional<cv::Point2d> predicted, core::TrackingExtent search, MaskedLimits limits) {
  core::AnalysisMatch result;
  result.position = {start.x, start.y};
  result.reference = reference;
  const auto lose = [&](core::AnalysisLoss loss) { result.valid = false; result.quality = 0; result.loss = loss; return result; };
  const auto half = reference->half;
  // The normal reach around the prediction (the start when the prediction is missing or beyond it).
  const bool trusted = predicted && std::abs(predicted->x - start.x) <= search.x && std::abs(predicted->y - start.y) <= search.y;
  const auto centre = trusted ? *predicted : start;
  const auto forward = locate(b, mask_b, outside, *reference, centre, search);
  if (forward.loss != core::AnalysisLoss::none) return lose(forward.loss);
  const auto center = forward.position;
  result.position = {center.x, center.y};
  if (std::abs(center.x - start.x) > search.x || std::abs(center.y - start.y) > search.y) return lose(core::AnalysisLoss::motion);
  // Forward-backward: the result's own (usable) pattern found back on the previous frame.
  auto refreshed = std::make_shared<const Reference>(b, center, half, mask_b);
  const auto backward = locate(a, mask_a, outside, *refreshed, start, search);
  const double consistency = backward.loss == core::AnalysisLoss::none ? std::hypot(backward.position.x - start.x, backward.position.y - start.y)
                                                                        : std::numeric_limits<double>::infinity();
  result.error = static_cast<float>(std::min(consistency, 1e3));
  if (!(consistency <= limits.consistency)) return lose(backward.loss == core::AnalysisLoss::masked ? core::AnalysisLoss::masked : core::AnalysisLoss::unreliable);
  // The frame-to-frame check on the pixels usable on both frames.
  double both{};
  const double area = double((2 * half.width + 1) * (2 * half.height + 1));
  const cv::Mat common = mask_weights(mask_a, start, half).mul(mask_weights(mask_b, center, half));
  const double frame = pattern_fits(a, outside, start, half) ? weighted_zncc(sample(a, half, start), sample(b, half, center), common, both) : 0;
  if (both < kMaskedSupport * area) return lose(core::AnalysisLoss::masked);
  if (!(frame >= limits.frame) || !(forward.zncc >= limits.loss)) return lose(core::AnalysisLoss::changed);
  result.valid = true; result.loss = core::AnalysisLoss::none;
  result.quality = static_cast<float>(std::clamp(forward.zncc, 0., 1.));
  // A drifted appearance (a walking camera's scale change) refreshes the reference from this
  // frame's usable pixels when most of the pattern is clear; otherwise the reference stands.
  if (forward.zncc < limits.rekey && usable_share(mask_b, center, half) >= kMaskedRefresh) result.reference = std::move(refreshed);
  return result;
}
} // namespace vecto::motion_analysis
