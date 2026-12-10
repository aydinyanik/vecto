#pragma once
// Curvature Field sampling (docs/slices/CURV-001-curvature-proximity-field.md). Preparation
// resolves the explicit Sources and Occluders lists into world-space regions and binds the
// shared CurvatureAnalysis; sampling reads only this immutable preparation, so FX maps,
// generators and graph constructors may sample it concurrently.
#include "curvature_analysis.hpp"
#include "vecto/core/effector_field_intent.hpp"

#include <memory>

namespace vecto::core {
class Document;
struct EvalContext;

class PreparedCurvatureField final {
 public:
  // Null when no listed source bounds a region; problems are reported through `eval`.
  [[nodiscard]] static std::shared_ptr<const PreparedCurvatureField> prepare(
      const EvalContext& eval, const Document& document, const FieldIntent& field,
      AffineTransform owner_to_world, AffineTransform artboard_to_world);
  // The Field signal (the larger selected lobe) at an owner-local point.
  [[nodiscard]] double sample(Point owner_point) const noexcept;
  // A 3D consumer's artboard-local XY position.
  [[nodiscard]] double sample_artboard(Point artboard_point) const noexcept;
  [[nodiscard]] CurvatureLobes lobes_world(Point world) const noexcept;
  [[nodiscard]] const std::shared_ptr<const CurvatureAnalysis>& analysis() const noexcept { return analysis_; }
  [[nodiscard]] const CurvatureSettings& settings() const noexcept { return settings_; }
  [[nodiscard]] AffineTransform owner_to_world() const noexcept { return owner_to_world_; }

 private:
  std::shared_ptr<const CurvatureAnalysis> analysis_;
  CurvatureSettings settings_;
  AffineTransform owner_to_world_, artboard_to_world_;
};

// Explicit list roots for analysis: existing objects other than `self`, without entries
// already reached as descendants of another listed root.
[[nodiscard]] std::vector<Uuid> curvature_roots(const Document& document, const std::vector<Uuid>& list,
                                                const Uuid& self);

}  // namespace vecto::core
