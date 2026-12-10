#pragma once
// Shared OpenCV patch helpers of the point-tracking adapter (private to src/motion_analysis).
#include "vecto/core/motion_analysis.hpp"
#include <opencv2/core.hpp>

namespace vecto::motion_analysis {
// Managed linear luminance, unpremultiplied, sqrt-encoded to 8 bits (carried luma when the
// frame has it), optionally of a region only.
[[nodiscard]] cv::Mat channel(const core::ImagePixels& image, cv::Rect roi = {});
// Integer half extents of a pattern box (at least 2, at most 128 source px per axis).
[[nodiscard]] cv::Size pattern_half(core::TrackingExtent) noexcept;
// Sub-pixel patch of (2 half.width + 1) x (2 half.height + 1) source pixels centred on `center`.
[[nodiscard]] cv::Mat sample(const cv::Mat& image, cv::Size half, cv::Point2d center);
// Zero-mean, unit-deviation copy; returns the deviation.
double normalize(const cv::Mat& patch, cv::Mat& out);
[[nodiscard]] double correlation(const cv::Mat& a, const cv::Mat& b);
// Whether a pattern of `half` around `p` lies inside the image.
[[nodiscard]] bool inside(const cv::Mat& image, cv::Point2d p, cv::Size half) noexcept;
// Analysis masks: 1 where a (2 half + 1)^2 patch around `center` is usable, 0 where masked (CV_32F).
// Pixels outside the mask's frame count as usable (the edge rules handle them).
[[nodiscard]] cv::Mat mask_weights(const core::AnalysisMask*, cv::Point2d center, cv::Size half);
// The radius-like scale of a box for loss limits: the geometric mean of its half extents.
[[nodiscard]] double box_scale(cv::Size half) noexcept;
[[nodiscard]] double correction_limit(cv::Size half) noexcept;

// Drift-corrected appearance reference: the pattern at the run's start (or its
// last refresh), normalized, with precomputed inverse-compositional gradients.
struct Reference final : core::AnalysisReference {
  cv::Size half;
  cv::Mat normalized, gx, gy;
  // Analysis masks (spec 9): 1 where the pattern was usable on its frame, 0 where masked (CV_32F);
  // empty when nothing was masked. Only the masked match reads it.
  cv::Mat weights;
  cv::Matx22d inverse_hessian;
  bool solvable{};
  Reference(const cv::Mat& luma, cv::Point2d center, cv::Size half, const core::AnalysisMask* mask = nullptr);
  // Inverse-compositional translational Lucas-Kanade of the normalized reference
  // (gain/bias invariant) starting at `center`. Returns the ZNCC at the result.
  double refine(const cv::Mat& image, cv::Point2d& center) const;
};
} // namespace vecto::motion_analysis
