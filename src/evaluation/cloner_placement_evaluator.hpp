#pragma once

#include "vecto/core/evaluator.hpp"

#include <span>
#include <vector>

namespace vecto::core {
struct DistributionLayout;

struct ClonerPlacementResult final {
  std::vector<AffineTransform> transforms;
  // Per-placement depth (Position Z, Rotation X/Y, Scale Z), used inside a 3D Layer.
  // Empty when no clone has depth; otherwise parallel to transforms.
  std::vector<SpatialTransformIntent> depths;
  std::vector<PointCloudPoint> attributes;
  // Stable random identity per placement. Point-cloud entries use point UUIDs;
  // all other distributions use their occurrence ordinal.
  std::vector<std::uint32_t> random_indices;
  std::optional<std::string> warning;
  std::shared_ptr<const DistributionLayout> layout;
};

[[nodiscard]] ClonerPlacementResult evaluate_point_placements(
    const Document& document, const PointGenerationIntent& cloner,
    AffineTransform cloner_inverse, std::span<const Rect> source_bounds = {}, const PointSourceResolver& points = {}, const GeometryReferenceResolver& geometry = {}, EvaluationQuality quality = EvaluationQuality::preview, double time_seconds = 0.0);
inline ClonerPlacementResult evaluate_cloner_placements(const Document& d,const PointGenerationIntent& p,
    AffineTransform inv,std::span<const Rect> bounds={},const PointSourceResolver& points={},
    const GeometryReferenceResolver& geometry={},EvaluationQuality quality=EvaluationQuality::preview,double time_seconds=0.0) {
  return evaluate_point_placements(d,p,inv,bounds,points,geometry,quality,time_seconds);
}
[[nodiscard]] std::uint32_t cloner_source_index(
    const PointGenerationIntent& cloner, std::uint32_t occurrence,
    std::uint32_t source_count) noexcept;

}  // namespace vecto::core
