#include "vecto/core/node_graph_modeling.hpp"
#include "graph_modeling_geometry.hpp"
#include "vecto/core/point_population.hpp"
#include "graph_modeling_topology.hpp"
#include "graph_modeling_sampling.hpp"
#include "graph_modeling_velocity.hpp"
#include "graph_modeling_neighbors.hpp"
#include "graph_modeling_instances.hpp"
#include "node_graph_set_appearance.hpp"
#include <algorithm>
#include <numeric>
#include <unordered_map>
#include <unordered_set>
#include "vecto/core/property_graph_node_kind.hpp"

namespace vecto::core {
namespace {
using K = PropertyGraphNodeKind;
using D = GraphAttributeDomain;
GraphGeometryPtr geometry(const std::vector<GraphValue>& args, std::size_t port) {
  const auto* value = port < args.size() ? std::get_if<GraphGeometryPtr>(&args[port]) : nullptr;
  return value ? *value : nullptr;
}
template<class T> std::optional<T> sample(const GraphValue& value, const GraphElementContext& context, std::string& error) {
  const auto result = sample_graph_element(value, context, error);
  if (result) if (const auto* typed = std::get_if<T>(&*result)) return *typed;
  if (error.empty()) error = "Element expression returned an incompatible type.";
  return {};
}
GraphGeometryPtr create_points(const PropertyGraphNode& node, const std::vector<GraphValue>& args, std::string& error) {
  const auto count = std::get<std::int64_t>(args[0]);
  if (count < 0 || count > std::int64_t(kGraphLoopIterations)) { error = "Point count must be between 0 and 100000."; return {}; }
  if (!graph_element_budget(args, static_cast<std::size_t>(count), error)) return {};
  const auto spacing = std::get<Point>(args[2]);
  auto result = std::make_shared<GraphGeometry>();
  if (!count) return result;
  auto path = std::make_shared<CanonicalPath>();
  path->elements.resize(static_cast<std::size_t>(count), {PathVerb::move, {}});
  auto ids = std::make_shared<std::vector<std::string>>(); ids->reserve(static_cast<std::size_t>(count));
  for (std::int64_t i = 0; i < count; ++i) ids->push_back(node.id.text() + "/point/" + std::to_string(i));
  GraphGeometry::Member member; member.path = path; member.point_ids = ids; member.filled_region = false;
  result->members.push_back(member);
  const auto view = graph_element_view(result, error);
  for (std::size_t i = 0; i < view.points.size(); ++i) {
    const auto position = sample<Point>(args[1], {view, D::point, i}, error); if (!position) return {};
    const Point p{position->x + double(i) * spacing.x, position->y + double(i) * spacing.y};
    if (!graph_valid_position(p, error)) return {};
    path->elements[i].points[0] = p;
  }
  graph_path_bounds(*path); return result;
}
GraphGeometryPtr set_positions(const std::vector<GraphValue>& args, std::string& error) {
  const auto view = graph_element_view(geometry(args, 0), error);
  if (!error.empty() || !graph_element_budget(args, view.points.size(), error)) return {};
  auto result = std::make_shared<GraphGeometry>(*view.geometry);
  std::vector<std::shared_ptr<CanonicalPath>> paths(result->members.size());
  std::vector<std::shared_ptr<std::vector<PointCloudPoint>>> attributes(result->members.size());
  const bool offset = std::get<std::string>(args[3]) == "Offset";
  for (std::size_t i = 0; i < view.points.size(); ++i) {
    const GraphElementContext context{view, D::point, i};
    const auto selected = sample<bool>(args[1], context, error); if (!selected) return {};
    if (!*selected) continue;
    auto position = sample<Point>(args[2], context, error); if (!position) return {};
    const auto& source = view.points[i]; auto& member = result->members[source.member];
    if (offset) { position->x += source.attributes.position.x; position->y += source.attributes.position.y; }
    if (!graph_valid_position(*position, error)) return {};
    const auto inv = inverse(member.local_matrix);
    if (!inv) { error = "Set Positions requires an invertible member transform."; return {}; }
    if (!paths[source.member]) {
      paths[source.member] = std::make_shared<CanonicalPath>(*member.path); member.path = paths[source.member];
      if (member.point_attributes) { attributes[source.member] = std::make_shared<std::vector<PointCloudPoint>>(*member.point_attributes); member.point_attributes = attributes[source.member]; }
    }
    auto& path = *paths[source.member]; auto& e = path.elements[source.element];
    const auto local = transform_point(*inv, *position), old = e.points[graph_endpoint(e)];
    const Point delta{local.x - old.x, local.y - old.y};
    const auto move = [&](Point& p) { p.x += delta.x; p.y += delta.y; };
    move(e.points[graph_endpoint(e)]);
    if (e.verb == PathVerb::cubic || e.verb == PathVerb::quadratic) move(e.points[graph_endpoint(e) - 1]);
    if (source.element + 1 < path.elements.size() && (path.elements[source.element + 1].verb == PathVerb::cubic || path.elements[source.element + 1].verb == PathVerb::quadratic))
      move(path.elements[source.element + 1].points[0]);
    const auto& curve = view.curves[view.point_curves[i]];
    if (source.element == curve.first && curve.closed && curve.end >= curve.first + 3 &&
        view.points[curve.point_first + curve.point_count - 1].element != curve.end - 2) {
      auto& last = path.elements[curve.end - 2];
      if (last.points[graph_endpoint(last)] == old) {
        move(last.points[graph_endpoint(last)]);
        if (attributes[source.member] && curve.end - 2 < attributes[source.member]->size())
          (*attributes[source.member])[curve.end - 2].position = local;
        if (last.verb == PathVerb::cubic || last.verb == PathVerb::quadratic) move(last.points[graph_endpoint(last) - 1]);
      }
    }
    if (attributes[source.member] && source.element < attributes[source.member]->size()) (*attributes[source.member])[source.element].position = local;
  }
  for (auto& path : paths) if (path) graph_path_bounds(*path);
  return result;
}
GraphGeometryPtr points_to_curve(const std::vector<GraphValue>& args, std::string& error) {
  const auto view = graph_element_view(geometry(args, 0), error);
  if (!error.empty() || !graph_element_budget(args, view.points.size(), error)) return {};
  std::unordered_map<std::int64_t, std::size_t> groups;
  std::vector<std::vector<std::pair<double, std::size_t>>> ordered;
  for (std::size_t i = 0; i < view.points.size(); ++i) {
    const GraphElementContext context{view, D::point, i};
    const auto group = sample<std::int64_t>(args[1], context, error); if (!group) return {};
    const auto order = sample<double>(args[2], context, error); if (!order || !graph_attribute_value(GraphValue{*order}, error)) return {};
    const auto [at, inserted] = groups.try_emplace(*group, ordered.size()); if (inserted) ordered.emplace_back();
    ordered[at->second].emplace_back(*order, i);
  }
  CanonicalPath path; std::vector<std::size_t> sources;
  for (auto& group : ordered) {
    std::stable_sort(group.begin(), group.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    const auto closed = sample<bool>(args[3], {view, D::point, group.front().second}, error); if (!closed) return {};
    bool first = true;
    for (const auto& [order, i] : group) {
      (void)order;
      path.elements.push_back({first ? PathVerb::move : PathVerb::line, {view.points[i].attributes.position, {}, {}}});
      sources.push_back(i); first = false;
    }
    if (*closed && group.size() > 1) {
      path.elements.push_back({PathVerb::close, {view.points[group.front().second].attributes.position, {}, {}}}); sources.push_back(group.front().second);
    }
  }
  const auto remapped = graph_remap_points(view, std::move(path), sources, error);
  // The curves are one new shape made from every input shape: it takes the first look found
  // among them (Set Appearance).
  const auto* look = first_graph_member_look({&view.geometry, 1});
  if (!remapped || !look) return remapped;
  auto result = std::make_shared<GraphGeometry>(*remapped);
  for (auto& member : result->members) carry_graph_member_look(*look, member);
  return result;
}
GraphGeometryPtr attributes(const PropertyGraphNode& node, const std::vector<GraphValue>& args, std::string& error) {
  const auto view = graph_element_view(geometry(args, 0), error); if (!error.empty()) return {};
  const auto& name = std::get<std::string>(args[1]); const auto domain = std::get<std::string>(args[2]) == "Curve" ? D::curve : D::point;
  if (name.empty() || name.size() > 128) { error = "Attribute name must contain 1 to 128 UTF-8 bytes."; return {}; }
  const auto count = graph_domain_size(view, domain);
  if (!graph_element_budget(args, count, error)) return {};
  auto result = std::make_shared<GraphGeometry>(*view.geometry);
  std::vector<std::shared_ptr<GraphAttributeTable>> tables(result->members.size());
  GraphAttributeValue zero{0.};
  if (node.kind == K::store_named_attribute) {
    switch (graph_element_type(args[4])) {
      case GraphSocketType::integer: zero = std::int64_t{}; break;
      case GraphSocketType::boolean: zero = false; break;
      case GraphSocketType::vector2: zero = Point{}; break;
      case GraphSocketType::color: zero = Color{0., 0., 0., 0., ColorSpace::linear_srgb}; break;
      default: break;
    }
    std::size_t cells{};
    for (const auto& member : result->members) {
      bool exists{};
      if (member.attributes) for (const auto& column : member.attributes->columns) {
        exists |= column.name == name && column.domain == domain; cells += column.values.size();
      }
      if (!exists && member.path) cells += member.path->elements.size();
      if (cells > kGraphAttributeCells) { error = "Geometry exceeds the 1000000-attribute-cell budget."; return {}; }
    }
  }
  for (std::size_t m = 0; m < result->members.size(); ++m) {
    auto& member = result->members[m];
    tables[m] = member.attributes ? std::make_shared<GraphAttributeTable>(*member.attributes) : std::make_shared<GraphAttributeTable>();
    if (node.kind == K::remove_named_attribute)
      std::erase_if(tables[m]->columns, [&](const auto& column) { return column.name == name && column.domain == domain; });
    member.attributes = tables[m];
  }
  if (node.kind == K::store_named_attribute) for (std::size_t i = 0; i < count; ++i) {
    const GraphElementContext context{view, domain, i};
    const auto selected = sample<bool>(args[3], context, error); if (!selected) return {};
    const auto point = domain == D::point ? i : view.curves[i].point_first;
    const auto& source = view.points[point]; auto& table = *tables[source.member];
    auto column = std::ranges::find_if(table.columns, [&](const auto& c) { return c.name == name && c.domain == domain; });
    if (column == table.columns.end()) {
      if (table.columns.size() >= kGraphAttributeColumns) { error = "Geometry exceeds the 64-attribute budget."; return {}; }
      table.columns.push_back({name, domain, std::vector<GraphAttributeValue>(result->members[source.member].path->elements.size(), zero)});
      if (!graph_attribute_budget(*result, error)) return {};
      column = table.columns.end() - 1;
    }
    if (column->values.front().index() != zero.index()) { error = "Attribute '" + name + "' already has another type. Remove it before changing its type."; return {}; }
    if (*selected) {
      const auto sampled = sample_graph_element(args[4], context, error); if (!sampled) return {};
      const auto value = graph_attribute_value(*sampled, error); if (!value) return {};
      if (value->index() != zero.index()) { error = "Attribute expression returned an incompatible type."; return {}; }
      column->values[domain == D::point ? source.element : view.curves[i].first] = *value;
    }
  }
  return result;
}
}
std::optional<GraphValue> evaluate_graph_modeling(const PropertyGraphNode& node, const std::vector<GraphValue>& args,
    std::string_view socket, std::string& error) {
  const auto outputs = graph_modeling_sockets(node, true);
  if (std::ranges::none_of(outputs, [&](const auto& spec) { return spec.id.text() == socket; })) { error = "Modeling output is unavailable."; return {}; }
  // Velocity's arguments end with its owner's motion, appended by the graph pass.
  if (node.kind == K::velocity) return evaluate_graph_velocity(args, socket, error);
  if (args.size() != graph_modeling_sockets(node, false).size()) { error = "Modeling inputs are unavailable."; return {}; }
  if (node.kind >= K::sample_at_index && node.kind <= K::random_value) return evaluate_graph_sampling(node, args, socket, error);
  if (node.kind == K::point_context) return GraphValue{graph_context_field(socket)};
  if (node.kind == K::read_named_attribute) {
    const auto& name = std::get<std::string>(args[0]);
    if (name.empty() || name.size() > 128) { error = "Attribute name must contain 1 to 128 UTF-8 bytes."; return {}; }
    return GraphValue{graph_attribute_field(name, std::get<std::string>(args[1]) == "Curve" ? D::curve : D::point, socket)};
  }
  GraphGeometryPtr result;
  switch (node.kind) {
    case K::bezier_segment: case K::set_handle_position: case K::set_handle_type: case K::set_curve_closed:
    case K::delete_elements: case K::separate_geometry: case K::duplicate_elements: case K::sort_elements:
      result = evaluate_graph_topology(node, args, socket, error); break;
    case K::instance_on_points: case K::transform_instances: case K::realize_instances:
      result = evaluate_graph_instances(node, args, error); break;
    case K::create_points: result = create_points(node, args, error); break;
    case K::set_positions: result = set_positions(args, error); break;
    case K::points_to_curve: result = points_to_curve(args, error); break;
    case K::connect_neighbors: result = graph_connect_neighbors(args, error); break;
    case K::store_named_attribute: case K::remove_named_attribute: result = attributes(node, args, error); break;
    case K::append_points: {
      auto combined = std::make_shared<GraphGeometry>();
      for (std::size_t p = 0; p < 2; ++p) {
        const auto input = geometry(args, p); if (!input) { error = "Append Points requires two geometries."; return {}; }
        const auto view = graph_element_view(input, error); if (!error.empty()) return {};
        std::vector<std::size_t> indices(view.points.size()); std::iota(indices.begin(), indices.end(), 0);
        const auto points = graph_points_only(view, indices, error); if (!points) return {};
        combined->members.insert(combined->members.end(), points->members.begin(), points->members.end());
      }
      if (!graph_attribute_budget(*combined, error)) return {};
      const auto view = graph_element_view(combined, error); if (!error.empty()) return {};
      std::vector<std::size_t> indices(view.points.size()); std::iota(indices.begin(), indices.end(), 0);
      result = graph_points_only(view, indices, error);
      if (result && !result->members.empty()) {
        auto unique = std::make_shared<GraphGeometry>(*result);
        auto ids = std::make_shared<std::vector<std::string>>(*unique->members.front().point_ids);
        std::unordered_set<std::string> used(ids->begin(), ids->end());
        std::unordered_map<std::string, std::size_t> occurrences;
        for (auto& id : *ids) {
          auto& next = occurrences[id];
          if (next == 0) {
            next = 1;
            continue;
          }
          const auto prefix = id + "/append/" + node.id.text() + "/";
          std::string candidate;
          do {
            candidate = prefix + std::to_string(next++);
          } while (!used.insert(candidate).second);
          id = std::move(candidate);
        }
        unique->members.front().point_ids = ids; result = unique;
      }
      break;
    }
    default: error = "Unknown modeling operation."; return {};
  }
  return result ? std::optional<GraphValue>{result} : std::nullopt;
}
} // namespace vecto::core
