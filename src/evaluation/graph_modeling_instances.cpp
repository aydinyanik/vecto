#include "graph_modeling_instances.hpp"
#include "vecto/core/point_population.hpp"
#include "vecto/core/evaluator.hpp"
#include <cmath>
#include <numbers>
#include <unordered_map>
#include "vecto/core/property_graph_node_kind.hpp"

namespace vecto::core {
namespace {
using K = PropertyGraphNodeKind;
using D = GraphAttributeDomain;
template<class T> std::optional<T> sample(const GraphValue& value, const GraphElementContext& context, std::string& error) {
  const auto result = sample_graph_element(value, context, error);
  if (result) if (const auto* typed = std::get_if<T>(&*result)) return *typed;
  if (error.empty()) error = "Instance expression returned an incompatible type.";
  return {};
}
std::optional<AffineTransform> transform(const GraphValue& rotation, const GraphValue& scale, const GraphElementContext& context, std::string& error) {
  const auto angle = sample<double>(rotation, context, error); const auto size = sample<Point>(scale, context, error);
  if (!angle || !size) return {};
  if (!std::isfinite(*angle) || !graph_valid_position(*size, error)) { error = "Instance rotation and scale must be finite and bounded."; return {}; }
  const auto radians = std::remainder(*angle, 360.) * std::numbers::pi / 180.;
  const auto c = std::cos(radians), s = std::sin(radians);
  return AffineTransform{c * size->x, s * size->x, -s * size->y, c * size->y, 0, 0};
}
bool valid_matrix(const AffineTransform& m, std::string& error) {
  return graph_valid_position({m.a, m.b}, error) && graph_valid_position({m.c, m.d}, error) && graph_valid_position({m.tx, m.ty}, error);
}
GraphElementView origins(const GraphGeometryPtr& source, std::vector<std::size_t>& groups,
    std::vector<std::size_t>& firsts, std::string& error) {
  auto geometry = std::make_shared<GraphGeometry>(); geometry->members.reserve(source->members.size());
  std::unordered_map<std::string, std::size_t> indices;
  for (const auto& member : source->members) {
    const auto id = member.instance ? member.instance->id : member.point_namespace + "/member/" + std::to_string(groups.size());
    const auto [at, inserted] = indices.emplace(id, geometry->members.size()); groups.push_back(at->second);
    if (!inserted) continue;
    firsts.push_back(groups.size() - 1);
    const auto matrix = member.instance ? member.instance->matrix : member.local_matrix;
    auto path = std::make_shared<CanonicalPath>(); path->elements.push_back({PathVerb::move, {Point{matrix.tx, matrix.ty}}});
    GraphGeometry::Member origin; origin.path = path; origin.attributes = member.attributes;
    origin.point_ids = std::make_shared<const std::vector<std::string>>(std::initializer_list<std::string>{id});
    geometry->members.push_back(std::move(origin));
  }
  return graph_element_view(geometry, error);
}
}
GraphGeometryPtr evaluate_graph_instances(const PropertyGraphNode& node, const std::vector<GraphValue>& args, std::string& error) {
  const auto source = std::get<GraphGeometryPtr>(args[0]);
  if (!source) { error = "Connect geometry to the instance operation."; return {}; }
  auto result = std::make_shared<GraphGeometry>();
  if (node.kind == K::instance_on_points) {
    const auto prototype = std::get<GraphGeometryPtr>(args[1]);
    if (!prototype) { error = "Connect prototype geometry."; return {}; }
    const auto view = graph_element_view(source, error);
    if (!error.empty() || !graph_element_budget(args, view.points.size(), error)) return {};
    for (std::size_t i = 0; i < view.points.size(); ++i) {
      const GraphElementContext context{view, D::point, i}; const auto selected = sample<bool>(args[2], context, error);
      if (!selected) return {};
      if (!*selected) continue;
      if (prototype->members.size() > kGraphLoopIterations - result->members.size()) { error = "Instancing exceeds the 100000-member budget."; return {}; }
      const auto extra = transform(args[3], args[4], context, error); if (!extra) return {};
      const auto placement = compose(point_matrix(view.points[i].attributes), *extra);
      const auto identity = node.id.text() + "/instance/" + view.points[i].id;
      const auto placement_record = std::make_shared<const GraphInstancePlacement>(GraphInstancePlacement{identity, placement});
      for (std::size_t p = 0; p < prototype->members.size(); ++p) {
        const auto& member = prototype->members[p];
        auto instance = member; instance.local_matrix = compose(placement, member.local_matrix);
        instance.instance = placement_record;
        if (!valid_matrix(instance.local_matrix, error)) return {};
        instance.point_namespace = identity + "/prototype/" + std::to_string(p) + "/" + member.point_namespace;
        instance.index = static_cast<std::uint32_t>(i); instance.count = static_cast<std::uint32_t>(view.points.size());
        result->members.push_back(std::move(instance));
      }
    }
  } else if (node.kind == K::transform_instances) {
    if (source->members.size() > kGraphLoopIterations) { error = "Instance transforms exceed the member budget."; return {}; }
    std::vector<std::size_t> groups, firsts;
    const auto view = origins(source, groups, firsts, error);
    if (!error.empty() || !graph_element_budget(args, view.points.size(), error)) return {};
    std::vector<AffineTransform> deltas(view.points.size());
    std::vector<std::shared_ptr<const GraphInstancePlacement>> placements(view.points.size());
    for (std::size_t i = 0; i < view.points.size(); ++i) {
      const auto& source_member = source->members[firsts[i]]; placements[i] = source_member.instance;
      const GraphElementContext context{view, D::point, i}; const auto selected = sample<bool>(args[1], context, error);
      if (!selected) return {};
      if (!*selected) continue;
      const auto translation = sample<Point>(args[2], context, error); const auto delta = transform(args[3], args[4], context, error);
      if (!translation || !delta) return {};
      const auto origin = view.points[i].attributes.position; auto matrix = *delta;
      matrix.tx = origin.x + translation->x - matrix.a * origin.x - matrix.c * origin.y;
      matrix.ty = origin.y + translation->y - matrix.b * origin.x - matrix.d * origin.y;
      if (!valid_matrix(matrix, error)) return {};
      deltas[i] = matrix;
      const auto previous = source_member.instance ? source_member.instance->matrix : source_member.local_matrix;
      placements[i] = std::make_shared<const GraphInstancePlacement>(GraphInstancePlacement{view.points[i].id, compose(matrix, previous)});
    }
    result->members = source->members;
    for (std::size_t m = 0; m < result->members.size(); ++m) {
      auto& member = result->members[m]; member.local_matrix = compose(deltas[groups[m]], member.local_matrix);
      if (!valid_matrix(member.local_matrix, error)) return {};
      member.instance = placements[groups[m]];
    }
  } else {
    std::size_t elements{};
    for (const auto& member : source->members) {
      if (!member.path || member.path->elements.size() > kGraphLoopElements - elements) { error = "Realize Instances exceeds the element budget."; return {}; }
      elements += member.path->elements.size();
    }
    (void)graph_loop_points(*source, error); if (!error.empty()) return {};
    result->members = source->members;
    for (auto& member : result->members) {
      member.path = transform_canonical_path(member.path, member.local_matrix);
      if (member.point_attributes) {
        auto attributes = std::make_shared<std::vector<PointCloudPoint>>(*member.point_attributes);
        for (auto& point : *attributes) set_point_matrix(point, compose(member.local_matrix, point_matrix(point)));
        member.point_attributes = attributes;
      }
      member.local_matrix = {}; member.instance.reset();
    }
  }
  return result;
}
} // namespace vecto::core
