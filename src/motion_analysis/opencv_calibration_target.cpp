#include "opencv_calibration_target.hpp"
#include "opencv_patch.hpp"
#include "vecto/core/image_intent.hpp"
#include <opencv2/calib3d.hpp>
#include <opencv2/features2d.hpp>
#include <opencv2/imgproc.hpp>
#include <algorithm>
#include <cmath>
#include <optional>

namespace vecto::motion_analysis {
namespace {
// Detection runs on a copy whose long side is at most this (the full-resolution refinement keeps the accuracy).
constexpr double kDetectEdge = 1280;
double smallest_spacing(const std::vector<cv::Point2f>& points, const core::CalibrationTarget& target) {
  // The smallest distance between row neighbours (columns c, c + 1 of one row; asymmetric grids too).
  double best = 1e30;
  for (std::uint32_t r = 0; r < target.rows; ++r)
    for (std::uint32_t c = 0; c + 1 < target.columns; ++c) {
      const auto& a = points[std::size_t(r) * target.columns + c];
      const auto& b = points[std::size_t(r) * target.columns + c + 1];
      best = std::min(best, std::hypot(double(a.x - b.x), double(a.y - b.y)));
    }
  return best;
}
// Bilinear sample of an 8-bit image (OpenCV pixel centres at integers).
double at(const cv::Mat& gray, double x, double y) {
  const int x0 = std::clamp(int(std::floor(x)), 0, gray.cols - 2), y0 = std::clamp(int(std::floor(y)), 0, gray.rows - 2);
  const double fx = std::clamp(x - x0, 0., 1.), fy = std::clamp(y - y0, 0., 1.);
  const auto v = [&](int xx, int yy) { return double(gray.at<std::uint8_t>(yy, xx)); };
  return (v(x0, y0) * (1 - fx) + v(x0 + 1, y0) * fx) * (1 - fy) + (v(x0, y0 + 1) * (1 - fx) + v(x0 + 1, y0 + 1) * fx) * fy;
}
// The distance from each point to the nearest other one (the rows next to its own hold every grid
// neighbour, an asymmetric grid's diagonal ones included).
std::vector<double> neighbour_distances(const std::vector<cv::Point2f>& points, const core::CalibrationTarget& target) {
  std::vector<double> result(points.size(), 1e30);
  for (std::uint32_t r = 0; r < target.rows; ++r)
    for (std::uint32_t c = 0; c < target.columns; ++c) {
      const auto i = std::size_t(r) * target.columns + c;
      for (std::uint32_t rr = r ? r - 1 : 0; rr <= std::min(target.rows - 1, r + 1); ++rr)
        for (std::uint32_t cc = 0; cc < target.columns; ++cc)
          if (const auto j = std::size_t(rr) * target.columns + cc; j != i)
            result[i] = std::min(result[i], std::hypot(double(points[i].x - points[j].x), double(points[i].y - points[j].y)));
    }
  return result;
}
enum class Refined { ok, no_contrast, clipped };
// A dark circle's centre: the darkness-weighted centroid (below the level halfway between the window's
// darkest and brightest pixel) in a disc around the estimate, iterated. The disc's radius is 0.45 of the
// distance to the nearest other circle: it holds the whole dot (a dot's radius is under half that
// distance) and part of the bright gap, never a neighbour, whatever the dot size. The frame clips only
// the bright part of the window, which carries no weight; a dot that itself reaches the frame's edge (its
// darkness extent, twice the weights' standard deviation along the longer axis, plus 2 px of blur) is
// refused, since its centroid moves inward.
Refined refine_circle(const cv::Mat& gray, cv::Point2f& centre, double radius) {
  for (int pass = 0; pass < 4; ++pass) {
    const int r = int(std::ceil(radius));
    const int x0 = std::max(0, int(std::floor(centre.x)) - r), x1 = std::min(gray.cols - 1, int(std::ceil(centre.x)) + r);
    const int y0 = std::max(0, int(std::floor(centre.y)) - r), y1 = std::min(gray.rows - 1, int(std::ceil(centre.y)) + r);
    const auto inside = [&](int x, int y) { return std::hypot(x - centre.x, y - centre.y) <= radius; };
    double lo = 255, hi = 0;
    for (int y = y0; y <= y1; ++y) for (int x = x0; x <= x1; ++x) {
      if (!inside(x, y)) continue;
      const double v = gray.at<std::uint8_t>(y, x); lo = std::min(lo, v); hi = std::max(hi, v);
    }
    if (hi - lo < 8) return Refined::no_contrast;
    const double threshold = (lo + hi) / 2;
    double sw{}, sx{}, sy{}, sxx{}, syy{};
    for (int y = y0; y <= y1; ++y) for (int x = x0; x <= x1; ++x) {
      if (!inside(x, y)) continue;
      const double w = std::max(0., threshold - double(gray.at<std::uint8_t>(y, x)));
      sw += w; sx += w * x; sy += w * y; sxx += w * x * x; syy += w * y * y;
    }
    if (!(sw > 0)) return Refined::no_contrast;
    const cv::Point2f next{float(sx / sw), float(sy / sw)};
    const double extent = 2 * std::sqrt(std::max({0., sxx / sw - double(next.x) * next.x, syy / sw - double(next.y) * next.y})) + 2;
    if (next.x - extent < 0 || next.y - extent < 0 || next.x + extent > gray.cols - 1 || next.y + extent > gray.rows - 1)
      return Refined::clipped;
    const double moved = std::hypot(double(next.x - centre.x), double(next.y - centre.y));
    centre = next;
    if (moved < .01) break;
  }
  return Refined::ok;
}
// The 10-90 % transition width (px) from each circle's centre to the gap between it and its row
// neighbour, averaged (the checkerboard detector's sharpness measure, on circles).
// None when no profile can be measured (too little contrast, or circles too close to profile).
std::optional<double> circle_sharpness(const cv::Mat& gray, const std::vector<cv::Point2f>& points, const core::CalibrationTarget& target) {
  double sum{}; int count{};
  for (std::uint32_t r = 0; r < target.rows; ++r)
    for (std::uint32_t c = 0; c + 1 < target.columns; ++c) {
      const auto& a = points[std::size_t(r) * target.columns + c];
      const auto& b = points[std::size_t(r) * target.columns + c + 1];
      const double length = std::hypot(double(b.x - a.x), double(b.y - a.y)) / 2;
      if (!(length > 4)) continue;
      const int samples = int(length * 4);
      std::vector<double> profile(std::size_t(samples) + 1);
      for (int i = 0; i <= samples; ++i) {
        const double t = double(i) / samples / 2;
        profile[std::size_t(i)] = at(gray, a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t);
      }
      const double lo = *std::ranges::min_element(profile), hi = *std::ranges::max_element(profile);
      if (hi - lo < 8) continue;
      const double t10 = lo + .1 * (hi - lo), t90 = lo + .9 * (hi - lo);
      // The last crossing of each level before the bright gap (the circle's edge).
      const auto peak = std::size_t(std::ranges::max_element(profile) - profile.begin());
      std::optional<double> x10, x90;
      for (std::size_t i = 1; i <= peak; ++i) {
        const auto crossing = [&](double level) -> std::optional<double> {
          if ((profile[i - 1] - level) * (profile[i] - level) > 0 || profile[i] == profile[i - 1]) return std::nullopt;
          return (double(i - 1) + (level - profile[i - 1]) / (profile[i] - profile[i - 1])) / 4;
        };
        if (const auto x = crossing(t10)) x10 = x;
        if (const auto x = crossing(t90)) x90 = x;
      }
      if (x10 && x90 && *x90 > *x10) { sum += *x90 - *x10; ++count; }
    }
  if (!count) return std::nullopt;
  return sum / count;
}
} // namespace

std::size_t calibration_detection_bytes(std::uint32_t width, std::uint32_t height, bool luma) noexcept {
  const double pixels = double(width) * height;
  const double scale = std::min(1., kDetectEdge / double(std::max<std::uint32_t>({1, width, height})));
  // convertFp16's planes (float RGBA, luminance, alpha, the 8-bit result) are freed before the detection,
  // which holds the 8-bit frame, its downscaled copy and the detectors' buffers (measured ~42 bytes per
  // pixel of the copy at 1440 x 2560, 48 counted).
  const double conversion = luma ? 0 : pixels * (16 + 4 + 4 + 1);
  return std::size_t(std::max(conversion, pixels + pixels * scale * scale * (1 + 48)));
}
core::CalibrationFrameDetection detect_calibration_target(const core::ImagePixels& image, const core::CalibrationTarget& target) {
  core::CalibrationFrameDetection result;
  if (!core::valid_calibration_target(target)) return result;
  const cv::Mat gray = channel(image);
  const double scale = std::min(1., kDetectEdge / double(std::max(gray.cols, gray.rows)));
  cv::Mat small;
  if (scale < 1) cv::resize(gray, small, {}, scale, scale, cv::INTER_AREA); else small = gray;
  const cv::Size pattern(int(target.columns), int(target.rows));
  std::vector<cv::Point2f> points;
  if (target.kind == core::CalibrationTargetKind::checkerboard) {
    // The sector-based detector first (robust and fast either way, ~0.1 s at 1280 px), then the quad
    // detector's fast check. The quad detector with adaptive thresholds, or the exhaustive sector search,
    // takes seconds on every frame where the board is partly visible (T4b fix, review M3: 4 s per such
    // frame made long clips minute-long scans), and found no more boards.
    bool found = cv::findChessboardCornersSB(small, pattern, points, 0);
    if (!found) found = cv::findChessboardCorners(small, pattern, points, cv::CALIB_CB_FAST_CHECK);
    if (!found || points.size() != std::size_t(target.columns) * target.rows) return result;
    for (auto& p : points) p = {float((p.x + .5) / scale - .5), float((p.y + .5) / scale - .5)};
    // Corner refinement at full resolution, within a quarter of the smallest square.
    const int window = std::clamp(int(smallest_spacing(points, target) / 4), 3, 25);
    // A refinement window the frame clips would pull the corner inward: such a view is not measurable.
    for (const auto& p : points)
      if (p.x - window < 0 || p.y - window < 0 || p.x + window > gray.cols - 1 || p.y + window > gray.rows - 1) return result;
    cv::cornerSubPix(gray, points, {window, window}, {-1, -1}, cv::TermCriteria(cv::TermCriteria::EPS | cv::TermCriteria::COUNT, 60, .001));
    const auto sharp = cv::estimateChessboardSharpness(gray, pattern, points);
    result.sharpness = sharp[0];
  } else {
    cv::SimpleBlobDetector::Params params;
    const double area = double(small.cols) * small.rows;
    params.minArea = float(std::max(9., area * 2e-6));
    params.maxArea = float(area * .05);
    params.minDistBetweenBlobs = 3;
    const auto detector = cv::SimpleBlobDetector::create(params);
    const int flags = target.kind == core::CalibrationTargetKind::circle_grid ? cv::CALIB_CB_SYMMETRIC_GRID : cv::CALIB_CB_ASYMMETRIC_GRID;
    // The clustering grid finder copes with stronger perspective; the plain one first (faster).
    bool found = cv::findCirclesGrid(small, pattern, points, flags, detector);
    if (!found) found = cv::findCirclesGrid(small, pattern, points, flags | cv::CALIB_CB_CLUSTERING, detector);
    if (!found || points.size() != std::size_t(target.columns) * target.rows) return result;
    for (auto& p : points) p = {float((p.x + .5) / scale - .5), float((p.y + .5) / scale - .5)};
    const auto nearest = neighbour_distances(points, target);
    for (std::size_t i = 0; i < points.size(); ++i) {
      const auto refined = refine_circle(gray, points[i], std::max(2., .45 * nearest[i]));
      if (refined == Refined::clipped) return result; // a dot at the frame's edge: the whole target is not measurable
      if (refined == Refined::no_contrast) { result.rejection = core::CalibrationRejection::blurred; return result; }
    }
    result.sharpness = circle_sharpness(gray, points, target).value_or(0);
  }
  std::vector<core::Point> out;
  out.reserve(points.size());
  for (const auto& p : points) out.push_back({double(p.x) + .5, double(p.y) + .5});
  if (!core::calibration_front_order(target, out) || !core::calibration_points_consistent(target, out)) {
    result.rejection = core::CalibrationRejection::inconsistent;
    return result;
  }
  // An edge width that could not be measured counts as not sharp (never as sharp).
  if (!(result.sharpness > 0) || result.sharpness > core::kCalibrationSharpnessLimit) {
    result.rejection = core::CalibrationRejection::blurred;
    return result;
  }
  result.points = std::move(out);
  result.rejection = core::CalibrationRejection::none;
  return result;
}
} // namespace vecto::motion_analysis
