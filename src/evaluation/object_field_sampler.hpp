#pragma once
// Object Field sampling (docs/features/object-field.md sections 3-7). Preparation
// resolves the sampled objects once: their evaluated poses, world-space outlines and
// per-object values. Sampling is exact against those outlines and reads no state but
// this immutable preparation, so FX maps and generators may sample it concurrently.
#include "field_reference.hpp"
#include "vecto/core/effector_field_intent.hpp"
#include "vecto/core/evaluated_object_field.hpp"
#include "vecto/core/object_motion.hpp"

#include <memory>
#include <optional>
#include <span>
#include <vector>

namespace vecto::core {
class Document;
struct EvalContext;

// One sampled object, resolved at preparation.
struct ObjectFieldObject final {
  Uuid id;
  field_reference::Reference outline;  // world space; regions bound its coverage
  std::shared_ptr<const CanonicalPath> path;  // the same outline, for the GPU program
  Rect bounds;                         // world bounds of the outline
  Rect local_bounds;                   // outline bounds in the object's own frame
  AffineTransform world, inverse, parent_inverse;
  Point origin{};                      // transform origin, object-local
  double rotation{}, parent_rotation{}; // world, unwrapped degrees
  double opacity{1.0}, area{};
  double index{}, random{}, depth{}, stacking{};
  std::optional<ObjectMotion> motion;        // motion attributes only
  std::optional<AffineTransform> reference;  // world pose at the Reference Frame
};

// A native attribute value: `scalar` is the selected Component (or the vector's length),
// `vector` the whole value; `weight` is 1 on the objects and fades softly to 0 by Radius.
struct ObjectFieldValue final {
  double scalar{};
  Point vector{};
  double weight{};
};

class PreparedObjectField final {
 public:
  // Null when no listed object can be sampled; problems are reported through `eval`.
  [[nodiscard]] static std::shared_ptr<const PreparedObjectField> prepare(
      const EvalContext& eval, const Document& document, const FieldIntent& field,
      AffineTransform owner_to_world, AffineTransform artboard_to_world, double frame, bool snapshot);
  // Nullopt where no object reaches (outside None, or beyond Spread Radius).
  [[nodiscard]] std::optional<ObjectFieldValue> sample(Point owner_point) const noexcept;
  // A 3D consumer's artboard-local XY position.
  [[nodiscard]] std::optional<ObjectFieldValue> sample_artboard(Point artboard_point) const noexcept;
  [[nodiscard]] const ObjectFieldSettings& settings() const noexcept { return settings_; }
  [[nodiscard]] std::size_t objects() const noexcept { return objects_.size(); }
  // The per-pixel GPU form of this Field for FX parameters, or null when its settings
  // need the CPU path (Distance to Edge, non-Topmost Overlap, a remap curve).
  [[nodiscard]] std::shared_ptr<const EvaluatedObjectFieldProgram> gpu_program() const;

 private:
  struct Candidate final { std::size_t object{}; double weight{}, distance{}; };
  [[nodiscard]] std::optional<ObjectFieldValue> sample_world(Point world) const noexcept;
  [[nodiscard]] ObjectFieldValue value(const ObjectFieldObject& object, Point world, const Candidate& at) const noexcept;
  [[nodiscard]] std::optional<ObjectFieldValue> combine(std::span<Candidate> candidates, Point world) const noexcept;
  template <typename Visit> void candidates(Point world, Visit&& visit) const noexcept;
  void build_index();

  [[nodiscard]] AffineTransform world_value(const ObjectFieldObject& object, double& constant) const noexcept;
  ObjectFieldSettings settings_;
  bool invert_{}, remap_identity_{true};
  ObjectFieldSoftness softness_;
  AffineTransform owner_to_world_, artboard_to_world_;
  std::vector<ObjectFieldObject> objects_;
  // Uniform grid over the (spread-padded) object bounds; each cell lists its objects.
  Rect index_bounds_;
  int index_columns_{}, index_rows_{};
  std::vector<std::uint32_t> index_start_, index_objects_;
};

// The 0-1 Field signal of a native value through Input Min/Max, clamped (a step at Min
// when the range is empty).
[[nodiscard]] double object_field_signal(const ObjectFieldSettings& settings, double native) noexcept;

}  // namespace vecto::core
