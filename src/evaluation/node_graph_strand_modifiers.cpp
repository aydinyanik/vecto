#include "node_graph_item_modifiers.hpp"
#include "point_loom_object_connections.hpp"
#include "point_loom_strand.hpp"
#include "speed_lines_evaluator.hpp"
#include "vecto/core/eval_context.hpp"
#include "vecto/core/node_graph_loops.hpp"
#include "vecto/core/point_loom.hpp"
#include "vecto/core/rect_geometry.hpp"

#include <unordered_map>

namespace vecto::core {
namespace {
std::shared_ptr<GraphGeometry> centerlines(std::vector<CanonicalPath> paths) {
  auto output = std::make_shared<GraphGeometry>();
  const auto count = static_cast<std::uint32_t>(paths.size());
  for (std::uint32_t i = 0; i < count; ++i)
    output->members.push_back({std::make_shared<const CanonicalPath>(std::move(paths[i])), {}, i, count, false});
  return output;
}

// The member-scoped part of a point's stable Element ID, so corresponding points of
// different members share a strand like shared point ids in the hierarchy.
std::string strand_key(const GraphGeometry& input, const GraphLoopPoint& point) {
  const auto& member = input.members[point.member];
  if (member.point_ids && point.element < member.point_ids->size()) return (*member.point_ids)[point.element];
  if (!point.attributes.id.text().empty()) return point.attributes.id.text();
  if (point.attributes.point_id) return std::to_string(*point.attributes.point_id);
  if (!point.anchor.text().empty()) return point.anchor.text();
  return "element/" + std::to_string(point.element);
}
} // namespace

std::optional<GraphValue> evaluate_graph_speed_lines(const Document& document, const GenerateModifierIntent& intent,
    const GraphGeometry& input, double time_seconds, const GeometryEvaluationContext& context, std::string& error) {
  // Input members are the Along Path guide; Boil reseeds per whole timeline frame.
  const auto guide = graph_items::items_of(input);
  const double frame = context.fps > 0 ? time_seconds * context.fps : 0.0;
  std::optional<EvaluationWarning> warning;
  const auto lines = evaluate_speed_lines(EvalContext{}, document, intent, intent.id, {}, guide, frame, time_seconds,
      context.quality, {}, {}, warning);
  if (lines.empty() && warning) { error = warning->detail; return {}; }
  auto output = std::make_shared<GraphGeometry>();
  const auto count = static_cast<std::uint32_t>(lines.size());
  for (std::uint32_t i = 0; i < count; ++i)
    if (lines[i].path) output->members.push_back(graph_items::member_of(lines[i], i, count));
  return GraphValue{GraphGeometryPtr{std::move(output)}};
}

std::optional<GraphValue> evaluate_graph_point_loom(const GenerateModifierIntent& loom, const GraphGeometry& input,
    const GeometryEvaluationContext& context, std::string& error) {
  constexpr std::size_t kKnots = 100000, kSources = 50000;
  std::vector<std::vector<Point>> strands;
  if (loom.loom_connection == LoomConnection::point_ids) {
    const auto points = graph_loop_points(input, error);
    if (!error.empty()) return {};
    if (points.size() > kKnots) { error = "Point Loom exceeded the 100000 control-point budget"; return {}; }
    std::unordered_map<std::string, std::size_t> strand_of;
    for (const auto& point : points) {
      const auto [found, added] = strand_of.try_emplace(strand_key(input, point), strands.size());
      if (added) strands.emplace_back();
      strands[found->second].push_back(point.attributes.position);
    }
  } else if (input.members.size() > kSources) {
    error = "Point Loom exceeded its closest-connection evaluation budget";
    return {};
  } else if (input.members.size() >= 2) {
    // A member's pivot is the center of its owner-local bounds (graph members have no origin).
    std::vector<Point> pivots;
    for (const auto& member : input.members) {
      const auto box = transformed_bounds(member.path->bounds, member.local_matrix);
      pivots.push_back({box.x + box.width / 2, box.y + box.height / 2});
    }
    if (loom.loom_connection == LoomConnection::pivots) {
      strands.push_back(std::move(pivots));
    } else {
      std::vector<loom_detail::CurveTree> curves(input.members.size());
      for (std::size_t i = 0; i < curves.size(); ++i) {
        const auto& member = input.members[i];
        loom_detail::add_source_path(curves[i], *transform_canonical_path(member.path, member.local_matrix), context.quality);
        if (curves[i].nodes.empty()) curves[i].add({pivots[i], pivots[i], pivots[i], pivots[i]}, true);
        curves[i].finish();
      }
      auto connections = loom_detail::closest_connections(curves, context.quality);
      if (!connections) { error = "Point Loom exceeded its closest-connection evaluation budget"; return {}; }
      strands = std::move(*connections);
    }
  }
  std::vector<CanonicalPath> paths;
  std::vector<double> distances;
  for (const auto& knots : strands)
    if (knots.size() >= 2) {
      const bool closed = loom.loom_closed && loom.loom_connection == LoomConnection::pivots;
      paths.push_back(loom_strand_path(knots, loom.loom_spline, closed, context.quality, distances));
    }
  // Like the hierarchy, Loom adds connections to its sources, which pass through unchanged.
  auto output = centerlines(std::move(paths));
  output->members.insert(output->members.end(), input.members.begin(), input.members.end());
  return GraphValue{GraphGeometryPtr{std::move(output)}};
}
} // namespace vecto::core
