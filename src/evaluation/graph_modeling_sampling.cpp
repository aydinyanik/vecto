#include "graph_modeling_sampling.hpp"
#include "graph_modeling_curve_info.hpp"
#include "graph_modeling_neighbors.hpp"
#include "graph_modeling_proximity.hpp"
#include "graph_modeling_random.hpp"
#include "graph_modeling_raycast.hpp"
#include "vecto/core/evaluator.hpp"
#include "vecto/core/geometry_evaluation_context.hpp"
#include "vecto/core/point_population.hpp"
#include "vecto/geometry/path_gradient.hpp"
#include <algorithm>
#include <cmath>
#include <numeric>
#include <optional>
#include <limits>
#include "vecto/core/property_graph_node_kind.hpp"

namespace vecto::core {
struct GraphCurveMetrics {
  std::vector<geometry::ArcLengthTable> tables;
  std::vector<std::size_t> contours;
  std::vector<double> factors;
  // Shape Info per element-view curve, measured on first use.
  mutable std::vector<std::optional<GraphShapeInfo>> shapes;
};
namespace {
using K = PropertyGraphNodeKind;
using D = GraphAttributeDomain;
using T = GraphSocketType;
std::shared_ptr<const GraphCurveMetrics> metrics(const GraphElementView& view, std::string& error) {
  if (view.curve_metrics) return view.curve_metrics;
  auto result = std::make_shared<GraphCurveMetrics>(); result->factors.resize(view.points.size());
  std::size_t elements{}, leaves{};
  for (const auto& member : view.geometry->members) {
    if (!member.path) { error = "Curve sampling requires canonical paths."; return {}; }
    elements += member.path ? member.path->elements.size() : 0;
    if (elements > kGraphLoopElements) { error = "Curve sampling exceeds the element budget."; return {}; }
    const auto path = transform_canonical_path(member.path, member.local_matrix);
    result->tables.push_back(geometry::build_arc_length_table(*path, EvaluationQuality::final));
    leaves += result->tables.back().accepted_leaves;
    if (leaves > kGraphLoopWork) { error = "Curve sampling exceeds the adaptive length budget."; return {}; }
  }
  std::vector<std::size_t> next(view.geometry->members.size());
  for (const auto& range : view.curves) {
    const auto contour = next[range.member]++; result->contours.push_back(contour);
    const auto& curve = result->tables[range.member].contours[contour];
    for (std::size_t i = 1; i < range.point_count; ++i)
      if (i - 1 < curve.segments.size() && curve.length > 0)
        result->factors[range.point_first + i] = (curve.segments[i - 1].cumulative + curve.segments[i - 1].length) / curve.length;
  }
  view.curve_metrics = result; return result;
}
template<class Value> std::optional<Value> sample(const GraphValue& value, const GraphElementContext& context, std::string& error) {
  const auto result = sample_graph_element(value, context, error);
  if (result) if (const auto* typed = std::get_if<Value>(&*result)) return *typed;
  if (error.empty()) error = "Sampling expression returned an incompatible type.";
  return {};
}
T output_type(std::string_view socket) {
  if (socket == "integer" || socket == "index" || socket == "curve_index" || socket == "count" ||
      socket == "hit_count" || socket == "bounce_count") return T::integer;
  if (socket == "boolean" || socket == "exists" || socket == "valid" || socket == "inside" || socket == "hit") return T::boolean;
  if (socket == "color") return T::color;
  if (socket == "vector" || socket == "position" || socket == "tangent" || socket == "normal" || socket == "reflection") return T::vector2;
  return T::number;
}
T curve_info_type(std::string_view socket) {
  if (socket == "clockwise" || socket == "closed") return T::boolean;
  if (socket == "point_count") return T::integer;
  if (socket == "curvature" || socket == "turn_angle" || socket == "area") return T::number;
  return T::vector2;
}
GraphValue zero(T type) {
  if (type == T::integer) return std::int64_t{};
  if (type == T::boolean) return false;
  if (type == T::vector2) return Point{};
  if (type == T::color) return Color{0., 0., 0., 0., ColorSpace::linear_srgb};
  return 0.;
}
GraphValue interpolate(const GraphAttributeValue& a, const GraphAttributeValue& b, double t) {
  return std::visit([&](const auto& first) -> GraphValue {
    using Value = std::decay_t<decltype(first)>;
    const auto& last = std::get<Value>(b);
    if constexpr (std::is_same_v<Value, double>) return first + (last - first) * t;
    else if constexpr (std::is_same_v<Value, Point>) return Point{first.x + (last.x - first.x) * t, first.y + (last.y - first.y) * t};
    else if constexpr (std::is_same_v<Value, Color>) {
      const auto x = geometry::to_premultiplied_linear(first), y = geometry::to_premultiplied_linear(last);
      return geometry::to_document_color({x.red + (y.red - x.red) * t, x.green + (y.green - x.green) * t,
          x.blue + (y.blue - x.blue) * t, x.alpha + (y.alpha - x.alpha) * t});
    } else return t < .5 ? first : last;
  }, a);
}
// The segment bounds tree of a source. It points into `table`, so samplers keep both alive together.
std::shared_ptr<const GraphProximityIndex> proximity_index(const GraphElementView& source, const GraphCurveMetrics& table) {
  std::vector<GraphProximityCurve> curves;
  curves.reserve(source.curves.size());
  for (std::size_t c = 0; c < source.curves.size(); ++c) curves.push_back({source.curves[c].member, table.contours[c]});
  std::vector<GraphProximityMember> members;
  for (const auto& member : source.geometry->members)
    members.push_back({member.path ? member.path->fill_rule : FillRule::non_zero, member.filled_region});
  return std::make_shared<const GraphProximityIndex>(table.tables, curves, std::move(members));
}
GraphValue ray_output(const GraphRayResult& ray, std::string_view output) {
  if (output == "hit") return ray.hit;
  if (output == "position") return ray.position;
  if (output == "normal") return ray.normal;
  if (output == "tangent") return ray.tangent;
  if (output == "reflection") return ray.reflection;
  if (output == "curve_index") return ray.curve;
  if (output == "factor") return ray.factor;
  if (output == "hit_count") return ray.hit_count;
  if (output == "bounce_count") return ray.bounce_count;
  return ray.distance;
}
std::optional<GraphValue> complete(std::shared_ptr<GraphElementField> field, const std::vector<GraphValue>& args,
    const GraphElementView& source, std::string& error) {
  bool deferred{};
  for (const auto& arg : args) if (const auto* input = std::get_if<GraphElementFieldPtr>(&arg); input && *input) {
    deferred = true;
    if ((*input)->depth >= 64 || (*input)->work > kGraphLoopWork - field->work) { error = "Sampling expression exceeds its budget."; return {}; }
    field->depth = std::max(field->depth, (*input)->depth + 1); field->work += (*input)->work;
  }
  if (!deferred) return field->sample({source, D::point, 0}, error);
  return GraphElementFieldPtr{field};
}
}
std::optional<GraphValue> evaluate_graph_sampling(const PropertyGraphNode& node, const std::vector<GraphValue>& args,
    std::string_view socket, std::string& error) {
  if (node.kind == K::random_value) return evaluate_graph_random_value(args, socket, error);
  auto field = std::make_shared<GraphElementField>(); field->type = output_type(socket);
  const auto output = std::string(socket);
  if (node.kind == K::curve_parameter) {
    field->sample = [output](const GraphElementContext& context, std::string& error) -> std::optional<GraphValue> {
      if (context.index >= graph_domain_size(context.view, context.domain)) { error = "Curve context is unavailable."; return {}; }
      const auto table = metrics(context.view, error); if (!table) return {};
      const auto curve = context.domain == D::curve ? context.index : context.view.point_curves[context.index];
      if (output == "length") return table->tables[context.view.curves[curve].member].contours[table->contours[curve]].length;
      return context.domain == D::curve ? 0. : table->factors[context.index];
    };
    return GraphElementFieldPtr{field};
  }
  if (node.kind == K::anchor_info || node.kind == K::shape_info) {
    field->type = curve_info_type(output);
    field->sample = [output, shape = node.kind == K::shape_info](const GraphElementContext& context,
        std::string& error) -> std::optional<GraphValue> {
      if (context.index >= graph_domain_size(context.view, context.domain)) { error = "Curve context is unavailable."; return {}; }
      const auto table = metrics(context.view, error);
      if (!table) return {};
      const auto curve = context.domain == D::curve ? context.index : context.view.point_curves[context.index];
      const auto& range = context.view.curves[curve];
      const auto& contour = table->tables[range.member].contours[table->contours[curve]];
      const auto point = context.domain == D::curve ? range.point_first : context.index;
      const auto position = point < context.view.points.size() ? context.view.points[point].attributes.position : Point{};
      if (shape) {
        if (output == "closed") return range.closed;
        if (output == "point_count") return std::int64_t(range.point_count);
        if (table->shapes.size() != table->contours.size()) table->shapes.resize(table->contours.size());
        auto& cached = table->shapes[curve];
        if (!cached) cached = graph_shape_info(contour, position);
        if (output == "area") return cached->area;
        if (output == "centroid") return cached->centroid;
        if (output == "clockwise") return cached->clockwise;
        if (output == "bounds_min") return cached->bounds_min;
        return cached->bounds_max;
      }
      const auto info = graph_anchor_info(contour, point - range.point_first, position);
      if (output == "tangent") return info.tangent;
      if (output == "normal") return info.normal;
      if (output == "curvature") return info.curvature;
      if (output == "turn_angle") return info.turn_angle;
      if (output == "in_handle") return info.in_handle;
      return info.out_handle;
    };
    return GraphElementFieldPtr{field};
  }
  auto source = std::make_shared<GraphElementView>(graph_element_view(std::get<GraphGeometryPtr>(args[0]), error));
  if (!error.empty()) return {};
  if (node.kind == K::sample_at_index) {
    const auto& name = std::get<std::string>(args[1]);
    if (name.empty() || name.size() > 128) { error = "Attribute name must contain 1 to 128 UTF-8 bytes."; return {}; }
    const auto domain = std::get<std::string>(args[2]) == "Curve" ? D::curve : D::point;
    const auto reader = graph_attribute_field(name, domain, output);
    field->sample = [source, reader, domain, index = args[3]](const GraphElementContext& context, std::string& error) -> std::optional<GraphValue> {
      const auto i = sample<std::int64_t>(index, context, error); if (!i) return {};
      if (*i < 0 || std::uint64_t(*i) >= graph_domain_size(*source, domain)) return zero(reader->type);
      return reader->sample({*source, domain, std::size_t(*i)}, error);
    };
  } else if (node.kind == K::sample_nearest) {
    const auto tree = std::make_shared<GraphPointIndex>(*source);
    field->sample = [tree, input = args[1], output, type = field->type](const GraphElementContext& context, std::string& error) -> std::optional<GraphValue> {
      const auto position = sample<Point>(input, context, error); if (!position || !graph_valid_position(*position, error)) return {};
      const auto [index, distance] = tree->find(*position, context.view, error); if (!error.empty()) return {};
      if (output == "valid") return index != GraphPointIndex::none;
      if (index == GraphPointIndex::none) return output == "index" ? GraphValue{std::int64_t{-1}} : zero(type);
      if (output == "index") return std::int64_t(index);
      if (output == "distance") return distance;
      return tree->points()[index];
    };
  } else if (node.kind == K::points_in_radius) {
    const auto tree = std::make_shared<GraphPointIndex>(*source);
    field->sample = [tree, input = args[1], reach = args[2], skipped = args[3], output, type = field->type](
        const GraphElementContext& context, std::string& error) -> std::optional<GraphValue> {
      const auto position = sample<Point>(input, context, error);
      if (!position || !graph_valid_position(*position, error)) return {};
      const auto radius = sample<double>(reach, context, error);
      if (!radius) return {};
      const auto ignore = sample<std::int64_t>(skipped, context, error);
      if (!ignore) return {};
      // A negative Ignore Index skips nothing.
      const auto ignored = *ignore < 0 ? GraphPointIndex::none : static_cast<std::size_t>(*ignore);
      const auto found = tree->neighbors(*position, *radius, ignored, context.view, error);
      if (!error.empty()) return {};
      if (output == "count") return static_cast<std::int64_t>(found.count);
      if (output == "valid") return found.nearest != GraphPointIndex::none;
      if (found.nearest == GraphPointIndex::none) return output == "index" ? GraphValue{std::int64_t{-1}} : zero(type);
      if (output == "index") return static_cast<std::int64_t>(found.nearest);
      if (output == "distance") return found.distance;
      return tree->points()[found.nearest];
    };
  } else if (node.kind == K::geometry_raycast) {
    const auto table = metrics(*source, error);
    if (!table) return {};
    const auto index = proximity_index(*source, *table);
    field->sample = [table, index, args, output](const GraphElementContext& context,
        std::string& error) -> std::optional<GraphValue> {
      const auto origin = sample<Point>(args[1], context, error);
      if (!origin || !graph_valid_position(*origin, error)) return {};
      const auto direction = sample<Point>(args[2], context, error);
      if (!direction || !graph_valid_position(*direction, error)) return {};
      const auto reach = sample<double>(args[3], context, error);
      if (!reach) return {};
      const auto hit_index = sample<std::int64_t>(args[4], context, error);
      if (!hit_index) return {};
      const auto bounces = sample<std::int64_t>(args[5], context, error);
      if (!bounces) return {};
      if (!std::isfinite(*reach)) {
        error = "Geometry Raycast Max Distance must be a finite Number.";
        return {};
      }
      GraphRayQuery query;
      query.origin = *origin;
      query.direction = *direction;
      query.reach = *reach;
      query.hit_index = *hit_index;
      query.bounces = *bounces;
      query.count_hits = output == "hit_count";
      const auto ray = graph_trace_ray(*index, query, context.view.query_work, kGraphLoopWork, error);
      if (!error.empty()) return {};
      return ray_output(ray, output);
    };
  } else if (node.kind == K::geometry_proximity) {
    const auto table = metrics(*source, error);
    if (!table) return {};
    const auto index = proximity_index(*source, *table);
    field->sample = [table, index, input = args[1], output, type = field->type](const GraphElementContext& context,
        std::string& error) -> std::optional<GraphValue> {
      const auto position = sample<Point>(input, context, error);
      if (!position || !graph_valid_position(*position, error)) return {};
      const bool needs_inside = output == "inside" || output == "signed_distance";
      const bool inside = needs_inside && index->inside(*position, context.view.query_work, kGraphLoopWork, error);
      if (!error.empty()) return {};
      if (output == "inside") return inside;
      const auto hit = index->nearest(*position, context.view.query_work, kGraphLoopWork, error);
      if (!error.empty()) return {};
      const bool valid = hit.curve != GraphProximityHit::none;
      if (output == "valid") return valid;
      if (output == "curve_index") return valid ? std::int64_t(hit.curve) : std::int64_t{-1};
      if (!valid) return zero(type);
      if (output == "position") return hit.position;
      if (output == "tangent") return hit.tangent;
      if (output == "factor") return hit.factor;
      if (output == "signed_distance") return inside ? -hit.distance : hit.distance;
      return hit.distance;
    };
  } else {
    const auto table = metrics(*source, error); if (!table) return {};
    field->sample = [source, table, args, output, kind = node.kind, type = field->type]
        (const GraphElementContext& context, std::string& error) -> std::optional<GraphValue> {
      const auto index = sample<std::int64_t>(args[1], context, error); if (!index) return {};
      const bool valid = *index >= 0 && std::uint64_t(*index) < source->curves.size();
      if (output == "valid") return valid;
      if (!valid) return zero(type);
      const auto c = std::size_t(*index); const auto& range = source->curves[c];
      const auto& member = table->tables[range.member]; const auto contour = table->contours[c]; const auto& curve = member.contours[contour];
      if (kind == K::curve_length || output == "length") return curve.length;
      const auto factor = sample<double>(args[2], context, error); if (!factor) return {};
      if (!std::isfinite(*factor)) { error = "Curve factor must be finite."; return {}; }
      const auto coordinate = geometry::path_coordinate_at(member, contour, *factor);
      if (output == "position") return curve.segments.empty() ? source->points[range.point_first].attributes.position : coordinate.point;
      if (output == "tangent" || output == "normal") {
        const auto tangent = geometry::path_tangent_at(member, coordinate);
        return output == "normal" ? Point{-tangent.y, tangent.x} : tangent;
      }
      const auto domain = std::get<std::string>(args[4]) == "Curve" ? D::curve : D::point;
      const auto& name = std::get<std::string>(args[3]);
      if (name.empty() || name.size() > 128) { error = "Attribute name must contain 1 to 128 UTF-8 bytes."; return {}; }
      const auto a = range.point_first + std::min(coordinate.segment, range.point_count - 1);
      const auto b = range.point_first + (coordinate.segment + 1 < range.point_count ? coordinate.segment + 1 : (range.closed ? 0 : range.point_count - 1));
      const auto* first = graph_attribute_at({*source, D::point, a}, name, domain, error);
      const auto* last = graph_attribute_at({*source, D::point, b}, name, domain, error);
      if (output == "exists") return first && last;
      if (!first || !last) return zero(type);
      if (first->index() != last->index() || graph_element_type(graph_attribute_graph_value(*first)) != type) {
        error = "Sampled attribute has an incompatible type."; return {};
      }
      double t{};
      if (!curve.segments.empty()) {
        const auto& segment = curve.segments[coordinate.segment];
        if (segment.length > 0) t = std::clamp((std::clamp(*factor, 0., 1.) * curve.length - segment.cumulative) / segment.length, 0., 1.);
      }
      return interpolate(*first, *last, t);
    };
  }
  return complete(field, args, *source, error);
}
} // namespace vecto::core
