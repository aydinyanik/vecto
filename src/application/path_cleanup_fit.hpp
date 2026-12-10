#pragma once
// Destructive path cleanup: refits authored curves with fewer anchors, measured in
// screen pixels. Shared by the Pencil fitting commands and the Clean Up panel.
#include "vecto/core/document_value_types.hpp"
#include "vecto/core/document_intents.hpp"

#include <optional>
#include <span>
#include <string>
#include <vector>

namespace vecto::core {

struct CleanupCandidate final {
  std::optional<PathIntent> path;
  std::string error;
  // New anchors that replaced selected runs; empty for whole-contour cleanup.
  std::vector<Uuid> refit_anchors;
};

// With no `selected_anchors`, every contour is refit as a whole. Otherwise only runs of
// selected anchors are refit: unselected anchors and open contour ends stay in place with
// their opposite handles, and contours without selected anchors are untouched.
[[nodiscard]] CleanupCandidate make_cleanup_candidate(const PathIntent& source, double cleanup,
    AffineTransform local_to_screen, std::optional<double> corner_angle,
    std::span<const Uuid> selected_anchors);

// A fitted corner anchor with a fresh identity and no handles.
[[nodiscard]] PathAnchorIntent fitted_anchor(Point position);
// The fitter treats a closed contour's seam as two endpoints; this smooths that join.
void smooth_fitted_closure(PathContourIntent& contour) noexcept;

}  // namespace vecto::core
