#pragma once
// Automatic corner features for Camera Track (TRACK-003): minimum-eigenvalue corners spread over
// spatial buckets, away from existing tracks, masked pixels and the frame edge.
#include "vecto/core/motion_analysis.hpp"
#include <opencv2/core.hpp>
#include <vector>

namespace vecto::motion_analysis {
// The frame's strongest minimum-eigenvalue corner response (the reference of the texture floor).
[[nodiscard]] double corner_strength(const cv::Mat& gray);
// Only the buckets that need features are analysed; a corner weaker than 1 % of `strongest` (the
// run's reference response) is texture noise.
[[nodiscard]] std::vector<core::Point> detect_corner_features(const cv::Mat& gray, const core::AnalysisMask* mask,
                                                              const core::AnalysisFeatureRequest& request, double strongest);
} // namespace vecto::motion_analysis
