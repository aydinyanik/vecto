#include "graph_attribute_raster.hpp"

#include "vecto/core/appearance_entry_evaluation.hpp"
#include "vecto/core/color.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/graph_elements.hpp"
#include "vecto/core/rect_geometry.hpp"

#include <algorithm>
#include <cmath>
#include <memory>
#include <type_traits>
#include <utility>
#include <variant>

namespace vecto::core {
namespace {

// The largest finite half float: working images hold half floats, so larger values would draw
// as infinity.
constexpr double kLargestHalf = 65504.0;

// A number, or nullopt for values that are not one (Vec2D, Color).
std::optional<double> number_of(const GraphAttributeValue& value) {
  return std::visit(
      [](const auto& held) -> std::optional<double> {
        using T = std::decay_t<decltype(held)>;
        if constexpr (std::is_same_v<T, double>) return held;
        else if constexpr (std::is_same_v<T, std::int64_t>) return static_cast<double>(held);
        else if constexpr (std::is_same_v<T, bool>) return held ? 1.0 : 0.0;
        else return std::nullopt;
      },
      value);
}

// The encoded luminance of a color's premultiplied linear values, as a Color image reaching a
// Data output converts (section 14.2).
double encoded_luminance(const Color& color) {
  const auto linear = color_in_space(color, ColorSpace::linear_srgb);
  const auto luminance = (0.2126 * linear.red + 0.7152 * linear.green + 0.0722 * linear.blue) * linear.alpha;
  return working_to_srgb(std::max(luminance, 0.0));
}

// The curve's value: its own (Curve), or the mean of its points' values (Point).
std::optional<GraphAttributeValue> curve_value(const GraphElementView& view, std::size_t curve, std::string_view name,
                                               GraphAttributeDomain domain) {
  std::string error;
  if (domain == GraphAttributeDomain::curve) {
    const auto* value = graph_attribute_at({view, GraphAttributeDomain::curve, curve}, name, domain, error);
    return value ? std::optional<GraphAttributeValue>(*value) : std::nullopt;
  }
  const auto& range = view.curves[curve];
  double sum{};
  double red{}, green{}, blue{}, alpha{};
  std::size_t count{}, colors{};
  for (std::size_t point = range.point_first; point < range.point_first + range.point_count; ++point) {
    const auto* value = graph_attribute_at({view, GraphAttributeDomain::point, point}, name, domain, error);
    if (!value) continue;
    if (const auto* color = std::get_if<Color>(value)) {
      const auto linear = color_in_space(*color, ColorSpace::linear_srgb);
      red += linear.red;
      green += linear.green;
      blue += linear.blue;
      alpha += linear.alpha;
      ++colors;
    } else if (const auto number = number_of(*value)) {
      sum += *number;
      ++count;
    } else {
      return *value;  // Vec2D: no fill, reported by the caller
    }
  }
  if (colors) {
    const auto n = static_cast<double>(colors);
    return GraphAttributeValue{Color{red / n, green / n, blue / n, alpha / n, ColorSpace::linear_srgb}};
  }
  if (count) return GraphAttributeValue{sum / static_cast<double>(count)};
  return std::nullopt;
}

bool holds(const GraphGeometry& geometry, std::string_view name, GraphAttributeDomain domain) {
  for (const auto& member : geometry.members)
    if (member.attributes)
      for (const auto& column : member.attributes->columns)
        if (column.name == name && column.domain == domain) return true;
  return false;
}

// Elements [first, end) of `source`: one curve.
std::shared_ptr<const CanonicalPath> curve_path(const CanonicalPath& source, std::size_t first, std::size_t end) {
  auto path = std::make_shared<CanonicalPath>();
  path->fill_rule = source.fill_rule;
  path->elements.assign(source.elements.begin() + static_cast<std::ptrdiff_t>(first),
                        source.elements.begin() + static_cast<std::ptrdiff_t>(end));
  graph_path_bounds(*path);
  return path;
}

}  // namespace

std::optional<Color> rasterize_attribute_color(const GraphAttributeValue& value, bool data) {
  if (const auto* color = std::get_if<Color>(&value)) {
    if (!data) return *color;
    const auto shown = encoded_luminance(*color);
    return Color{shown, shown, shown, 1.0, ColorSpace::linear_srgb};
  }
  const auto number = number_of(value);
  if (!number) return std::nullopt;
  const auto finite = std::isfinite(*number) ? *number : 0.0;
  if (data) {
    const auto stored = std::clamp(finite, -kLargestHalf, kLargestHalf);
    return Color{stored, stored, stored, 1.0, ColorSpace::linear_srgb};
  }
  const auto grey = std::clamp(finite, 0.0, 1.0);
  return Color{grey, grey, grey, 1.0, ColorSpace::srgb};
}

RasterizedAttribute rasterize_attribute_items(const GraphGeometryPtr& geometry, std::string_view name, bool data,
                                              const Uuid& owner, const Uuid& artboard, AffineTransform node_matrix) {
  RasterizedAttribute result;
  if (!geometry) return result;
  if (name.empty()) {
    result.warning = "Rasterize Attribute: name the attribute to draw.";
    return result;
  }
  const auto domain = holds(*geometry, name, GraphAttributeDomain::curve) ? std::optional{GraphAttributeDomain::curve}
                      : holds(*geometry, name, GraphAttributeDomain::point) ? std::optional{GraphAttributeDomain::point}
                                                                              : std::nullopt;
  if (!domain) {
    result.warning = "Rasterize Attribute: the geometry has no attribute named \"" + std::string(name) + "\".";
    return result;
  }
  std::string error;
  const auto view = graph_element_view(geometry, error);
  if (!error.empty()) {
    result.warning = "Rasterize Attribute: " + error;
    return result;
  }
  // One fill, evaluated once; each item takes its own color.
  AppearanceEntry fill;
  fill.kind = AppearanceEntryKind::fill;
  const auto evaluated = evaluate_appearance_entry(fill, std::nullopt, owner);
  std::vector<std::size_t> curves_of(geometry->members.size());
  for (const auto& curve : view.curves) ++curves_of[curve.member];
  bool unfilled{};
  result.items.reserve(view.curves.size());
  for (std::size_t index = 0; index < view.curves.size(); ++index) {
    const auto& curve = view.curves[index];
    const auto& source = geometry->members[curve.member];
    // A lone Move (a point) encloses nothing.
    if (!source.path || curve.end - curve.first < 2) continue;
    const auto value = curve_value(view, index, name, *domain);
    if (!value) continue;
    const auto color = rasterize_attribute_color(*value, data);
    if (!color) {
      unfilled = true;
      continue;
    }
    DrawItem item;
    item.owner = owner;
    item.artboard_owner = artboard;
    item.path = curves_of[curve.member] == 1 ? source.path : curve_path(*source.path, curve.first, curve.end);
    if (curves_of[curve.member] > 1) item.local_clip_path = source.path;
    item.canonical_filled_region = source.filled_region;
    item.world_matrix = compose(node_matrix, source.local_matrix);
    item.transform = decompose(item.world_matrix).value_or(TransformIntent{});
    item.local_bounds = item.path->bounds;
    item.transformed_bounds = transformed_bounds(item.local_bounds, item.world_matrix);
    item.member_index = source.index;
    item.member_count = source.count;
    auto entry = evaluated;
    entry.color = *color;
    entry.mapping_bounds = item.local_bounds;
    entry.mapping_world = item.world_matrix;
    item.appearance_program = std::vector<EvaluatedAppearanceEntry>{std::move(entry)};
    item.appearance_resolved = true;
    update_appearance_visual_bounds(item);
    result.items.push_back(std::move(item));
  }
  if (unfilled)
    result.warning = "Rasterize Attribute: \"" + std::string(name) +
                     "\" holds Vec2D values; store its X or Y as a number attribute to draw it.";
  return result;
}

}  // namespace vecto::core
