#pragma once
// Planar (surface) tracking of the OpenCV adapter (private to src/motion_analysis). Each frame a
// robust feature homography inside the tracking region (minus the exclusion) initialises the fit;
// direct photometric refinement over the whole region against the key then fixes it (inverse
// compositional, gain/bias normalised, coarse to fine), falling back to a drift-checked internal
// reference refreshed from recent key-verified frames whose every result the key re-checks (drift
// check). A run from a tracked sample tracks against its key too, so keys never accumulate pairwise drift.
#include "vecto/core/motion_analysis.hpp"
#include <string>

namespace vecto::motion_analysis {
// Masks (analysis masks, spec 9): each frame's usable pixels (null: all); masked pixels leave the
// template, the features and every refinement pass.
[[nodiscard]] std::shared_ptr<const core::AnalysisSurfaceState> planar_key(const core::ImagePixels& key, const core::AnalysisSurfaceKey&,
    const core::AnalysisMask* mask = nullptr);
[[nodiscard]] std::shared_ptr<const core::AnalysisSurfaceState> planar_resume(const std::shared_ptr<const core::AnalysisSurfaceState>& key,
    const core::SurfaceQuad& corners, const core::ImagePixels& start, const core::AnalysisMask* mask = nullptr);
[[nodiscard]] std::shared_ptr<const core::AnalysisSurfaceState> planar_hold(const std::shared_ptr<const core::AnalysisSurfaceState>&,
    const core::ImagePixels& last);
[[nodiscard]] core::AnalysisSurfaceMatch planar_step(const core::ImagePixels& previous, const core::ImagePixels& next,
    const core::AnalysisSurfaceStep&, const core::AnalysisMask* mask_previous = nullptr, const core::AnalysisMask* mask_next = nullptr);
[[nodiscard]] std::string planar_provenance();
} // namespace vecto::motion_analysis
