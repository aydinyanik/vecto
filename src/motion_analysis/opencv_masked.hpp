#pragma once
// Point tracking under analysis masks (TRACK-002; spec 9; private to src/motion_analysis). A point
// whose search reach meets an analysis-masked pixel on either frame of a step (the exact local
// coverage, never a bounding box) is matched without the masked pixels:
//  1. a doubly masked normalised cross-correlation of its reference over its normal search reach
//     centred on the prediction (the reference's own usable pixels against the next frame's),
//  2. a uniqueness test: the best peak must beat every other peak outside its main lobe by a
//     margin (a half-masked window on a repetitive facade never jumps to its neighbour),
//  3. a weighted gain/bias Lucas-Kanade refinement on the remaining support,
//  4. the same masked match backward (next -> previous) from the result: forward-backward
//     consistency within the unmasked path's limit,
//  5. the frame-to-frame and reference correlation gates.
// Less than half of the pattern usable is a loss (AnalysisLoss::masked); the lane relocalises once
// the pattern is clear again. While masked, a valid match whose similarity drifted below the
// refresh gate refreshes its reference from the current frame's usable pixels (scale changes of a
// walking camera), when at least 60 % of the pattern is clear.
#include "opencv_patch.hpp"
#include <optional>

namespace vecto::motion_analysis {
// Minimum usable share of a pattern for a masked match.
inline constexpr double kMaskedSupport = .5;
// Minimum usable share at the new position for a masked reference refresh: a margin above the
// match's own minimum (a partner walking alongside often hides a quarter of the pattern for
// seconds, so requiring 80 % would leave the reference stale while the scale changes).
inline constexpr double kMaskedRefresh = .6;
// The best correlation peak must exceed any other peak outside its main lobe by this much.
inline constexpr double kMaskedUniqueness = .05;
// Whether an analysis-masked pixel of `mask` lies within `reach` (half extents) of `center`.
[[nodiscard]] bool mask_near(const core::AnalysisMask*, cv::Point2d center, cv::Size reach) noexcept;
// Whether a pattern of `half` around `center` reads a pixel `outside` flags (a lens canvas's pixels
// whose source lies outside the raw frame); false without a map.
[[nodiscard]] bool reads_outside(const core::PixelCoverage* outside, cv::Point2d center, cv::Size half) noexcept;
struct MaskedLimits final {
  double frame{}, loss{}, rekey{}, consistency{}; // the unmasked path's gates and refresh limit
};
// `predicted`: the pyramidal LK estimate; the search box is centred on it (on `start` when it is
// missing or beyond the search reach).
[[nodiscard]] core::AnalysisMatch masked_point_match(const cv::Mat& a, const cv::Mat& b, const core::AnalysisMask* mask_a,
    const core::AnalysisMask* mask_b, const core::PixelCoverage* outside, const std::shared_ptr<const Reference>& reference,
    cv::Point2d start, std::optional<cv::Point2d> predicted, core::TrackingExtent search, MaskedLimits limits);
// The usable share of the pattern box around `center` (1 without a mask).
[[nodiscard]] double usable_share(const core::AnalysisMask*, cv::Point2d center, cv::Size half);
} // namespace vecto::motion_analysis
