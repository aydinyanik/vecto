#pragma once
// Rasterize Attribute (docs/features/procedural-materials.md, section 4.1): the geometry wired
// into the node drawn with one of its named attributes as raw data. Each curve becomes one
// item filled with its value, so the GPU draws the values; nothing is read back.

#include "vecto/core/evaluator.hpp"
#include "vecto/core/graph_attributes.hpp"
#include "vecto/core/graph_geometry.hpp"

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace vecto::core {

// The fill an attribute value draws with. Data (section 14.2): the value itself, linear, so the
// Data source stores it unchanged (numbers outside 0..1 too, within half-float range; a Color
// attribute gives its encoded luminance). Color: the value shown as encoded grey, clamped to
// 0..1, or a Color attribute as it is. Vec2D values have no fill (nullopt).
[[nodiscard]] std::optional<Color> rasterize_attribute_color(const GraphAttributeValue& value, bool data);

struct RasterizedAttribute final {
  std::vector<DrawItem> items;
  std::string warning;  // empty when every curve found its value
};

// One item per curve of `geometry` that has attribute `name`, filled with its value: a Curve
// attribute is the curve's own value, a Point attribute the mean of the curve's points. When
// both domains hold `name`, the Curve one is drawn. A curve of a member with several curves is
// clipped to the member's own fill, so a hole stays empty whatever value its curve holds.
[[nodiscard]] RasterizedAttribute rasterize_attribute_items(const GraphGeometryPtr& geometry, std::string_view name,
                                                            bool data, const Uuid& owner, const Uuid& artboard,
                                                            AffineTransform node_matrix);

}  // namespace vecto::core
