#pragma once

#include "vecto/core/document.hpp"
#include "vecto/core/canonical_path.hpp"
#include "vecto/core/effector_field_intent.hpp"
#include "vecto/core/evaluated_growth.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/eval_context.hpp"
#include "optical_flow_field_sampler.hpp"
#include <stop_token>
#include <utility>

namespace vecto::core {
struct FieldStackSampler;
struct PaintRaster;
class PreparedObjectField;
class PreparedCurvatureField;
struct EvaluatedCurvatureParameter;

// A prepared Object Field, compared by what it was prepared from rather than by identity,
// so an unchanged selection does not resample the overlay.
struct FieldHeatMapObjects final {
  std::shared_ptr<const PreparedObjectField> prepared;
  std::uint64_t revision{};
  double frame{};
  std::vector<AffineTransform> worlds;
  friend bool operator==(const FieldHeatMapObjects& a, const FieldHeatMapObjects& b) {
    return a.revision == b.revision && a.frame == b.frame && a.worlds == b.worlds && bool(a.prepared) == bool(b.prepared);
  }
};

// A Field's own layers, compared by what they read rather than by identity: each request
// prepares a new sampler, and an unchanged stack must not resample the overlay.
struct FieldHeatMapParameters final {
  std::shared_ptr<const FieldStackSampler> sampler;
  std::uint64_t revision{};
  double frame{};
  std::vector<std::pair<FieldIntent, AffineTransform>> sources;  // sampled intent, world placement
  friend bool operator==(const FieldHeatMapParameters& a, const FieldHeatMapParameters& b) {
    return a.revision == b.revision && a.frame == b.frame && bool(a.sampler) == bool(b.sampler) && a.sources == b.sources;
  }
};

// A prepared Curvature Field, compared by its shared analysis and output settings.
struct FieldHeatMapCurvature final {
  std::shared_ptr<const PreparedCurvatureField> prepared;
  friend bool operator==(const FieldHeatMapCurvature& a, const FieldHeatMapCurvature& b);
};

// A Growth Field's Reveal in world space, compared by value. Its arrival map lives only on the
// GPU, so the renderer solves and reads it when the overlay draws.
struct FieldHeatMapGrowth final {
  std::shared_ptr<const EvaluatedGrowthParameter> parameter;
  friend bool operator==(const FieldHeatMapGrowth& a, const FieldHeatMapGrowth& b) {
    if (!a.parameter || !b.parameter) return !a.parameter && !b.parameter;
    return *a.parameter == *b.parameter;
  }
};

// What a Growth Field's solve reads from the session, so the overlay shares its consumers' map.
// Without `authored`, the captured document stands in for it.
struct FieldHeatMapGrowthInputs final {
  const Document* authored{};
  EvaluationQuality quality{EvaluationQuality::preview};
  EvalContext::RenderedSources rendered_sources{};
};

// Disposable, owning snapshots. Sampling workers never retain document pointers.
struct FieldHeatMapSource final {
  FieldIntent field;
  AffineTransform world;
  FieldHeatMapParameters parameters{};  // the Field's own layers, in world space
  std::optional<CanonicalPath> path{};
  AffineTransform path_to_field{};
  std::shared_ptr<const ImagePixels> image{};
  std::shared_ptr<const PaintRaster> paint{};
  AffineTransform world_to_image{};
  Rect image_bounds{};
  bool image_depth{};
  std::shared_ptr<const class PointFieldIndex> points{};
  AffineTransform point_to_artboard{};
  PreparedOpticalFlowField optical_flow{};
  FieldHeatMapObjects objects{};
  FieldHeatMapCurvature curvature{};
  FieldHeatMapGrowth growth{};
  friend bool operator==(const FieldHeatMapSource&, const FieldHeatMapSource&) = default;
};

struct FieldHeatMapRequest final {
  std::vector<FieldHeatMapSource> sources;
  Rect world_bounds;
  std::uint32_t width{}, height{};
  friend bool operator==(const FieldHeatMapRequest&, const FieldHeatMapRequest&) = default;
};

inline constexpr std::uint32_t kFieldHeatMapOverlayEdge = 256;
inline constexpr std::uint32_t kFieldHeatMapMaximumEdge = 4096;

struct FieldHeatMap final {
  Rect world_bounds;
  std::uint32_t width{}, height{};
  // Linear influence, 0 = transparent, 255 = full influence. Renderer owns tint.
  std::vector<std::uint8_t> alpha;
  std::shared_ptr<const EvaluatedCurvatureParameter> curvature;
  // Selected Growth Fields, chained by maximum; `alpha` holds only the other Fields.
  std::shared_ptr<const EvaluatedGrowthParameter> growth;
};

// Capture sampled intent, world transforms and only the referenced CPU resources.
// Multiple selected spatial Fields combine by maximum, not consumer-stack order.
[[nodiscard]] FieldHeatMapRequest capture_field_heat_map(
    const Document&, std::span<const Uuid> selection, Rect visible_world,
    const ImagePixelResolver& images = {}, std::uint32_t longest_edge = 256,
    const EvalContext::Drawings& drawings = {}, double frame = 0,
    const FieldHeatMapGrowthInputs& growth = {}, std::uint32_t maximum_edge = kFieldHeatMapOverlayEdge);
// `maximum_edge` above the overlay's 256 serves Selection from Field, which also
// needs Curvature in `alpha` rather than drawn by the renderer (`raster_only`).
[[nodiscard]] std::shared_ptr<const FieldHeatMap> sample_field_heat_map(
    const FieldHeatMapRequest&, std::stop_token cancellation = {},
    std::uint32_t maximum_edge = kFieldHeatMapOverlayEdge, bool raster_only = false);

}  // namespace vecto::core
