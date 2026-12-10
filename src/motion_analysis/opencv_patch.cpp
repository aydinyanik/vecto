#include "opencv_patch.hpp"
#include "vecto/core/image_intent.hpp"
#include <opencv2/imgproc.hpp>
#include <stdexcept>
#include <algorithm>
#include <cmath>

namespace vecto::motion_analysis {
// Managed linear luminance, unpremultiplied, sqrt-encoded to 8 bits. Decoded video
// frames carry it (core::AnalysisLuma, computed from their planes); otherwise OpenCV
// SIMD kernels convert the half floats. No scalar per-pixel conversion or readback.
cv::Mat channel(const core::ImagePixels& image, cv::Rect roi) {
  if (const auto luma = core::analysis_luma(image)) {
    const cv::Mat full(static_cast<int>(luma->height), static_cast<int>(luma->width), CV_8U, const_cast<std::uint8_t*>(luma->bytes.data()));
    return (roi.area() ? full(roi) : full).clone();
  }
  if (!image.width || !image.height || image.half_rgba.size() != std::size_t(image.width) * image.height)
    throw std::runtime_error("Motion analysis requires exact CPU pixels");
  cv::Mat full(static_cast<int>(image.height), static_cast<int>(image.width), CV_16SC4,
      const_cast<core::HalfPixel*>(image.half_rgba.data()));
  const cv::Mat half = roi.area() ? full(roi) : full;
  cv::Mat rgba, luma, alpha, result;
  cv::convertFp16(half, rgba);
  cv::transform(rgba, luma, cv::Matx14f(.2126f, .7152f, .0722f, 0.f));
  cv::extractChannel(rgba, alpha, 3); cv::max(alpha, .00001, alpha);
  cv::divide(luma, alpha, luma); cv::max(luma, 0, luma);
  cv::sqrt(luma, luma); cv::min(luma, 1, luma); luma.convertTo(result, CV_8U, 255);
  return result;
}
cv::Size pattern_half(core::TrackingExtent extent) noexcept {
  return {static_cast<int>(std::clamp(std::lround(extent.x), 2L, 128L)), static_cast<int>(std::clamp(std::lround(extent.y), 2L, 128L))};
}
cv::Mat sample(const cv::Mat& image, cv::Size half, cv::Point2d center) {
  cv::Mat patch;
  cv::getRectSubPix(image, {2 * half.width + 1, 2 * half.height + 1}, cv::Point2f(float(center.x - .5), float(center.y - .5)), patch, CV_32F);
  return patch;
}
double normalize(const cv::Mat& patch, cv::Mat& out) {
  cv::Scalar mean, deviation; cv::meanStdDev(patch, mean, deviation);
  const double s = std::max(deviation[0], 1e-3);
  patch.convertTo(out, CV_32F, 1 / s, -mean[0] / s);
  return deviation[0];
}
double correlation(const cv::Mat& a, const cv::Mat& b) {
  cv::Mat na, nb; normalize(a, na); normalize(b, nb);
  return na.dot(nb) / double(na.total());
}
bool inside(const cv::Mat& image, cv::Point2d p, cv::Size half) noexcept {
  return p.x - .5 >= half.width && p.y - .5 >= half.height && p.x - .5 + half.width < image.cols && p.y - .5 + half.height < image.rows;
}
// Square boxes keep their radius exactly (sqrt of a perfect square is exact).
double box_scale(cv::Size half) noexcept { return std::sqrt(double(half.width) * double(half.height)); }
double correction_limit(cv::Size half) noexcept { return std::max(2., .25 * box_scale(half)); }

Reference::Reference(const cv::Mat& luma, cv::Point2d center, cv::Size h, const core::AnalysisMask* mask) : half(h) {
  // Normalize exactly over the pattern (an offset would bias the solve); the
  // one-pixel border only supplies central-difference gradients.
  const cv::Rect inner(1, 1, 2 * half.width + 1, 2 * half.height + 1);
  const auto raw = sample(luma, {half.width + 1, half.height + 1}, center);
  cv::Scalar mean, deviation; cv::meanStdDev(raw(inner), mean, deviation);
  const double s = std::max(deviation[0], 1e-3);
  cv::Mat wide; raw.convertTo(wide, CV_32F, 1 / s, -mean[0] / s);
  normalized = wide(inner).clone();
  gx = (wide(inner + cv::Point(1, 0)) - wide(inner - cv::Point(1, 0))) * .5;
  gy = (wide(inner + cv::Point(0, 1)) - wide(inner - cv::Point(0, 1))) * .5;
  const cv::Matx22d hessian(gx.dot(gx), gx.dot(gy), gx.dot(gy), gy.dot(gy));
  solvable = cv::determinant(hessian) > 1e-9;
  if (solvable) inverse_hessian = hessian.inv();
  if (mask && mask->any()) {
    weights = mask_weights(mask, center, half);
    if (cv::countNonZero(weights) == int(weights.total())) weights.release();
  }
}
cv::Mat mask_weights(const core::AnalysisMask* mask, cv::Point2d center, cv::Size half) {
  cv::Mat weights(2 * half.height + 1, 2 * half.width + 1, CV_32F, cv::Scalar(1));
  if (!mask || mask->usable.empty()) return weights;
  // Patch pixel (i, j) samples source coordinate center + (j - half.width, i - half.height).
  for (int i = 0; i < weights.rows; ++i) {
    const int y = int(std::floor(center.y + (i - half.height)));
    auto* row = weights.ptr<float>(i);
    for (int j = 0; j < weights.cols; ++j) {
      const int x = int(std::floor(center.x + (j - half.width)));
      row[j] = x < 0 || y < 0 || x >= int(mask->width) || y >= int(mask->height) || mask->usable[std::size_t(y) * mask->width + std::size_t(x)] ? 1.f : 0.f;
    }
  }
  return weights;
}
double Reference::refine(const cv::Mat& image, cv::Point2d& center) const {
  cv::Mat current;
  for (int iteration = 0; solvable && iteration < 12; ++iteration) {
    normalize(sample(image, half, center), current);
    const cv::Mat error = current - normalized;
    const cv::Vec2d step = inverse_hessian * cv::Vec2d(gx.dot(error), gy.dot(error));
    center -= cv::Point2d(step[0], step[1]);
    if (std::hypot(step[0], step[1]) < .005) break;
  }
  normalize(sample(image, half, center), current);
  return current.dot(normalized) / double(current.total());
}
} // namespace vecto::motion_analysis
