#pragma once
// Path Field curve data (path_field_settings.hpp). Preparation resolves the referenced branch's
// evaluated geometry once, in world units; sampling is one bounded nearest-point query per
// point against this immutable preparation, so FX maps and generators may sample concurrently.
//
// Conventions, in Vecto's y-down coordinates:
// - Distances, Radius and arc length are world units.
// - Tangent follows path direction. Normal is the tangent turned +90 degrees: (-y, x), which on
//   screen is the traveller's right. Signed Left/Right is positive on that side.
// - Signed Inside/Outside is negative inside and positive outside, by the source's fill rule.
// - Progress is arc length across all contours in path order, 0 to 1 across the trimmed
//   interval; it does not reset per contour. Arc Length counts from the trim's start.
// - Toward Curve is nearest point minus sample point, and reads zero exactly on the curve.
// - Equal distances keep the earlier piece in path order. A corner's outer side reads the
//   earlier piece's end tangent.
#include "field_reference.hpp"
#include "vecto/core/effector_field_intent.hpp"
#include "vecto/core/evaluated_path_field.hpp"

#include <memory>
#include <optional>

namespace vecto::core {
class Document;
struct EvalContext;

// `scalar` is the selected Component (a whole vector's length), `vector` the channels a
// Vector2 Value reads; `weight` is the contribution from distance alone.
struct PathFieldValue final {
  double scalar{};
  Point vector{};
  double weight{};
};

// Radius and Inner Radius of one read, when the Field's own layers drive them.
struct PathFieldReach final {
  double radius{}, inner{};
};

class PreparedPathField final {
 public:
  // Null when the reference has no usable geometry; Signed Inside/Outside on a source
  // without closed regions warns through `eval` and is null too.
  [[nodiscard]] static std::shared_ptr<const PreparedPathField> prepare(const EvalContext& eval,
      const Document& document, const FieldIntent& field, AffineTransform owner_to_world,
      AffineTransform world_to_owner);
  // The same from a world-space curve already resolved; null where `prepare` would be.
  [[nodiscard]] static std::shared_ptr<const PreparedPathField> from_path(const CanonicalPath& path,
      const FieldIntent& field, AffineTransform owner_to_world, AffineTransform world_to_owner);
  // An untrimmed Influence for the GPU (fx_pass_fields.hpp): a Closed Field's fill reads 100%.
  // Null when the reference has no usable geometry, or when only part of it could be closed:
  // those need a second search and keep the CPU map.
  [[nodiscard]] static std::shared_ptr<const PreparedPathField> prepare_influence(const EvalContext& eval,
      const Document& document, const FieldIntent& field, AffineTransform owner_to_world,
      AffineTransform world_to_owner);
  // Nullopt beyond Radius, where the Field contributes nothing.
  [[nodiscard]] std::optional<PathFieldValue> sample(Point owner_point) const noexcept;
  // `height` is the distance off the curve's plane: it fades the contribution only.
  [[nodiscard]] std::optional<PathFieldValue> sample_world(Point world, double height = 0.0,
      std::optional<PathFieldReach> reach = {}) const noexcept;
  [[nodiscard]] Point world_of(Point owner_point) const noexcept;
  // The native value mapped through Input Min/Max to the 0-1 signal a layer reads.
  [[nodiscard]] double signal(double native) const noexcept;
  // The per-pixel GPU form, or null when the curve is too large for it.
  [[nodiscard]] std::shared_ptr<const EvaluatedPathFieldProgram> gpu_program() const;
  [[nodiscard]] const PathFieldData& data() const noexcept { return data_; }

 private:
  field_reference::Reference reference_;
  PathFieldData data_;
  AffineTransform owner_to_world_{}, world_to_owner_{};
  double radius_{}, low_{}, high_{};
  bool regions_only_{}, influence_regions_{};
};

}  // namespace vecto::core
