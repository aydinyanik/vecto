#pragma once


#include <cstddef>
#include "vecto/core/appearance.hpp"
#include "vecto/core/canonical_path.hpp"
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace vecto::core {

class Document;
struct EvaluatedScene;

inline constexpr std::size_t kMinShapeBuilderOperands = 1;
inline constexpr std::size_t kMaxShapeBuilderOperands = 8;
inline constexpr std::size_t kMaxShapeBuilderGestureRegions = 64;
inline constexpr std::size_t kMaxShapeBuilderBoundarySegments = 2048;
inline constexpr std::size_t kMaxShapeBuilderIntersections = 16384;
inline constexpr std::size_t kMaxShapeBuilderFaces = 512;

enum class ShapeBuilderMode : std::uint8_t { intersect, create, erase };
enum class ShapeBuilderSourceKind : std::uint8_t { fill, boundary };

struct ShapeBuilderSource final {
  Uuid id;
  ShapeBuilderSourceKind kind{ShapeBuilderSourceKind::fill};
  std::shared_ptr<const CanonicalPath> world_path;
  AffineTransform world_matrix;
  FillRule fill_rule{FillRule::non_zero};
  Rect bounds{};
  Uuid artboard;
  std::optional<Uuid> parent;
  Color result_color{};
  double stroke_width{3.0};
  std::vector<AppearanceEntry> result_appearance;
  bool destructive_editable{};
};

struct ShapeBuilderRegion final {
  std::size_t key{};
  std::shared_ptr<const CanonicalPath> geometry;
  friend bool operator==(const ShapeBuilderRegion&, const ShapeBuilderRegion&) = default;
};

struct ShapeBuilderPlan final {
  std::uint64_t document_revision{};
  std::vector<Uuid> selection;
  std::vector<Uuid> source_ids;
  Uuid primary;
  Uuid artboard;
  std::optional<Uuid> parent;
  std::vector<ShapeBuilderSource> sources;
  std::vector<ShapeBuilderRegion> regions;
};

struct ShapeBuilderPlanResult final {
  std::optional<ShapeBuilderPlan> plan;
  std::string message;
  [[nodiscard]] explicit operator bool() const noexcept { return plan.has_value(); }
};

// C++ translation of the predecessor Shape Builder source-selection and planar
// arrangement behavior. All geometry in a plan is disposable world-space UI cache.
[[nodiscard]] ShapeBuilderPlanResult prepare_shape_builder(
    const Document& document, const EvaluatedScene& scene,
    const std::vector<Uuid>& selection);
[[nodiscard]] ShapeBuilderPlanResult discover_shape_builder(
    const Document& document, const EvaluatedScene& scene, Point world);
[[nodiscard]] std::optional<Uuid> shape_builder_source_at_point(
    const Document& document, const EvaluatedScene& scene,
    const std::vector<Uuid>& existing, Point world);
[[nodiscard]] const ShapeBuilderRegion* shape_builder_region_at_point(
    const ShapeBuilderPlan& plan, Point world) noexcept;
[[nodiscard]] std::shared_ptr<const CanonicalPath> combine_shape_builder_regions(
    const std::vector<ShapeBuilderRegion>& regions);
// Shared bounded planar arrangement, also used by zero-width Knife seams.
[[nodiscard]] ShapeBuilderPlanResult arrange_path_boundaries(
    const std::vector<std::shared_ptr<const CanonicalPath>>& paths, double tolerance);

}  // namespace vecto::core
