#pragma once
// Per-query ray visibility against the exposed vector union. Preparation contains
// geometry only: no boundary response samples, interpolated emitters or CPU AO image.
#include "curvature_visibility.hpp"
#include "vecto/core/curvature_settings.hpp"
#include "vecto/core/geometry_evaluation_context.hpp"
#include <algorithm>

namespace vecto::core {

struct CurvatureAnalysisInput final {
  std::vector<std::shared_ptr<const CanonicalPath>> sources, occluders;
  CurvatureSettings settings;
  EvaluationQuality quality{EvaluationQuality::preview};
};
struct CurvatureLobes final { double concave{}, convex{}; };

class CurvatureAnalysis final {
 public:
  [[nodiscard]] static std::shared_ptr<const CurvatureAnalysis> analyze(const CurvatureAnalysisInput& input);
  [[nodiscard]] CurvatureLobes lobes(Point point, const CurvatureSettings& settings, double band = 0.25) const noexcept;
  [[nodiscard]] const curvature::Visibility& visibility() const noexcept { return *visibility_; }
  [[nodiscard]] const std::shared_ptr<const curvature::Visibility>& visibility_pointer() const noexcept { return visibility_; }
  [[nodiscard]] const ContentFingerprint& key() const noexcept { return visibility_->key; }
  [[nodiscard]] int rays() const noexcept { return rays_; }
 private:
  std::shared_ptr<const curvature::Visibility> visibility_;
  int rays_{curvature::kPreviewRays};
};

[[nodiscard]] double curvature_side(double signed_distance, const CurvatureSettings& settings, double band) noexcept;
[[nodiscard]] inline double curvature_influence(CurvatureLobes lobes) noexcept {
  return std::max(lobes.concave, lobes.convex);
}
[[nodiscard]] inline double curvature_signed_coordinate(CurvatureLobes lobes) noexcept {
  return 0.5 + 0.5 * (lobes.convex - lobes.concave);
}

}  // namespace vecto::core
