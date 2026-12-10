#pragma once
#include "vecto/core/dimension.hpp"
#include "vecto/core/canonical_path.hpp"
#include <memory>
namespace vecto::core {
struct ArtboardIntent;
struct BendIntent;
using DimensionDeformer = std::function<std::vector<DrawItem>(const BendIntent&, AffineTransform, std::vector<DrawItem>)>;
[[nodiscard]] std::vector<DrawItem> capture_dimension_geometry(const Document&, const ArtboardIntent&, const Uuid&,
    const std::function<std::vector<DrawItem>(const Uuid&)>&, const DimensionDeformer&);
// Annotation is already measured in final world space; surrounding deformers
// must act on the source artwork, not deform its measurement a second time.
[[nodiscard]] std::vector<DrawItem> dimension_geometry_only(const Document&, std::vector<DrawItem>,
    const std::function<std::vector<DrawItem>(std::vector<DrawItem>)>&);
// Filled annotation contours in world space; the ordinary appearance program
// colors them, and the ordinary text shaper supplies the label outline.
[[nodiscard]] std::shared_ptr<CanonicalPath> dimension_lines(const DimensionIntent&, const DimensionMeasurement&);
}
