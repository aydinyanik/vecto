#include "node_graph_item_modifiers.hpp"
#include "graph_attribute_transfer.hpp"
#include "halftone_evaluator.hpp"
#include "vecto/core/eval_context.hpp"
#include "vecto/core/graph_attributes.hpp"
#include "vecto/core/rect_geometry.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace vecto::core {
namespace {
using namespace graph_items;

// Control-hull bounds: a conservative early-out box for point_in_path.
Rect hull(const CanonicalPath& path) {
  Point low{std::numeric_limits<double>::infinity(), std::numeric_limits<double>::infinity()};
  Point high{-low.x, -low.y};
  for (const auto& element : path.elements) {
    if (element.verb == PathVerb::close) continue;
    const auto used = element.verb == PathVerb::cubic ? 3u : element.verb == PathVerb::quadratic ? 2u : 1u;
    for (std::size_t i = 0; i < used; ++i) {
      low = {std::min(low.x, element.points[i].x), std::min(low.y, element.points[i].y)};
      high = {std::max(high.x, element.points[i].x), std::max(high.y, element.points[i].y)};
    }
  }
  return low.x <= high.x ? Rect{low.x, low.y, high.x - low.x, high.y - low.y} : Rect{};
}

// Halftone reads tone from the incoming geometry instead of rendered colour: the
// topmost filled member covering a grid anchor supplies it through the Tone Attribute.
struct ToneSampler final {
  struct Cover final {
    const GraphGeometry::Member* member{};
    AffineTransform inverse;
    Rect bounds;
    const GraphAttribute* column{};
    std::vector<CanonicalPath> contours; // Built only for multi-contour Curve columns.
  };
  std::vector<Cover> covers;
  std::string error;

  ToneSampler(const GraphGeometry& input, const std::string& name) {
    for (const auto& member : input.members) {
      if (!member.filled_region) continue;
      const auto inverse = core::inverse(member.local_matrix);
      if (!inverse) continue;
      Cover cover{&member, *inverse, transformed_bounds(member.path->bounds, member.local_matrix), nullptr, {}};
      if (!name.empty() && member.attributes) for (const auto& column : member.attributes->columns)
        if (column.name == name) cover.column = &column;
      if (cover.column && cover.column->domain == GraphAttributeDomain::curve &&
          std::ranges::count(member.path->elements, PathVerb::move, &PathElement::verb) > 1) {
        for (const auto& element : member.path->elements) {
          if (element.verb == PathVerb::move) { cover.contours.emplace_back(); cover.contours.back().fill_rule = member.path->fill_rule; }
          if (!cover.contours.empty()) cover.contours.back().elements.push_back(element);
        }
        for (auto& contour : cover.contours) contour.bounds = hull(contour);
      }
      covers.push_back(std::move(cover));
    }
  }

  // Index into the column of the value governing `local`.
  std::optional<std::size_t> element_of(const Cover& cover, Point local) const {
    const auto& elements = cover.member->path->elements;
    if (cover.column->domain == GraphAttributeDomain::curve) {
      std::size_t move = 0, contour = 0;
      std::optional<std::size_t> found;
      for (std::size_t i = 0; i < elements.size(); ++i) {
        if (elements[i].verb != PathVerb::move) continue;
        if (cover.contours.empty()) return i;
        if (contour < cover.contours.size() && point_in_path(cover.contours[contour], local)) found = i;
        move = i; ++contour;
      }
      return found ? found : std::optional<std::size_t>{move};
    }
    std::optional<std::size_t> nearest;
    double best = std::numeric_limits<double>::infinity();
    for (std::size_t i = 0; i < elements.size(); ++i) {
      const auto& e = elements[i];
      if (e.verb == PathVerb::close) continue;
      const auto p = e.points[e.verb == PathVerb::cubic ? 2 : e.verb == PathVerb::quadratic ? 1 : 0];
      const auto d = std::hypot(p.x - local.x, p.y - local.y);
      if (d < best) { best = d; nearest = i; }
    }
    return nearest;
  }

  // Number t is ink coverage (gray of luminance 1 - t); a Color is sampled as is.
  // A missing attribute is full tone; an uncovered anchor draws no mark.
  Color sample(Point point, std::optional<std::size_t>& covering) {
    for (auto cover = covers.rbegin(); cover != covers.rend(); ++cover) {
      if (point.x < cover->bounds.x || point.y < cover->bounds.y || point.x > cover->bounds.x + cover->bounds.width ||
          point.y > cover->bounds.y + cover->bounds.height) continue;
      const auto local = transform_point(cover->inverse, point);
      if (!point_in_path(*cover->member->path, local)) continue;
      covering = static_cast<std::size_t>(std::distance(covers.begin(), cover.base()) - 1);
      if (!cover->column) return Color{0., 0., 0., 1., ColorSpace::srgb};
      const auto element = element_of(*cover, local);
      if (!element || *element >= cover->column->values.size()) return Color{0., 0., 0., 1., ColorSpace::srgb};
      return std::visit([&](const auto& value) -> Color {
        using T = std::decay_t<decltype(value)>;
        if constexpr (std::is_same_v<T, Color>) return value;
        else if constexpr (std::is_same_v<T, Point>) {
          error = "Tone Attribute must be a Number or Color attribute.";
          return Color{0., 0., 0., 0., ColorSpace::srgb};
        } else {
          const auto t = std::clamp(static_cast<double>(value), 0.0, 1.0);
          return Color{1. - t, 1. - t, 1. - t, 1., ColorSpace::linear_srgb};
        }
      }, cover->column->values[*element]);
    }
    return Color{0., 0., 0., 0., ColorSpace::srgb};
  }
};
} // namespace

std::optional<GraphValue> evaluate_graph_halftone(const Document& document, const GenerateModifierIntent& configured,
    const Uuid& node, const GraphGeometry& input, const GraphItemModifierInputs& sockets, double time_seconds,
    std::string& error) {
  auto intent = configured;
  // UUIDv7-shaped stand-ins for the native source and custom-shape references.
  const Uuid source{"00000000-0000-7000-8000-00000000a170"}, shape{"00000000-0000-7000-8000-00000000a171"};
  intent.halftone.source = source;
  std::vector<DrawItem> shape_items;
  if (sockets.shape && !sockets.shape->members.empty()) {
    shape_items = items_of(*sockets.shape);
    for (auto& item : shape_items) item.stroke.reset();
    intent.halftone.custom_shape = shape;
  } else {
    intent.halftone.custom_shape.reset();
  }
  ToneSampler tone{input, sockets.tone_attribute};
  std::vector<std::optional<std::size_t>> covering;
  const AppearanceProbeResolver probe = [&](const Uuid& id, std::span<const Point> positions) {
    AppearanceProbeResult result;
    if (id != source) { result.warning = "Halftone source is unavailable"; return result; }
    covering.assign(positions.size(), std::nullopt);
    result.colors.reserve(positions.size());
    for (std::size_t i = 0; i < positions.size(); ++i) result.colors.push_back(tone.sample(positions[i], covering[i]));
    return result;
  };
  const GeometryReferenceResolver geometry = [&](const Uuid& id) { return id == shape ? shape_items : std::vector<DrawItem>{}; };
  std::optional<EvaluationWarning> warning;
  const auto key = "halftone/" + node.text();
  auto cache = std::static_pointer_cast<HalftoneEvaluationCache>(take_cache(key));
  const auto marks = evaluate_halftone(EvalContext{}, document, intent, intent.id, {}, geometry, probe, {}, time_seconds, {},
      warning, cache);
  return_cache(key, cache);
  if (!tone.error.empty()) { error = tone.error; return {}; }
  if (marks.empty() && warning) { error = warning->detail; return {}; }
  auto output = std::make_shared<GraphGeometry>();
  output->members.reserve(marks.size());
  for (const auto& mark : marks) {
    if (!mark.path) continue;
    auto member = member_of(mark, mark.member_index, mark.member_count);
    // Custom marks are rigid copies of their Shape member; built-in marks take the
    // Curve values of the member that supplied their tone.
    if (const auto* prototype = sockets.shape ? provenance(*sockets.shape, mark) : nullptr) {
      member.filled_region = prototype->filled_region && member.filled_region;
      transfer_graph_attributes(*prototype, member, mark.path == prototype->path);
    } else if (mark.instance_index < covering.size() && covering[mark.instance_index]) {
      transfer_graph_attributes(*tone.covers[*covering[mark.instance_index]].member, member, false);
    }
    output->members.push_back(std::move(member));
  }
  return GraphValue{GraphGeometryPtr{std::move(output)}};
}
} // namespace vecto::core
