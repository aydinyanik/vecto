#include "curl_network.hpp"
#include "vecto/core/point_population.hpp"
#include "curl_fitting.hpp"
#include "deformer_field_parameters.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace vecto::core::curl_detail {
namespace {

// Arc distance and all fitting tolerances are in modifier-local units. Rotating
// the source tangent by one continuous phase preserves branch angles at a fork.
// Integrating from the already mapped parent gives every shared anchor one position.
struct Phase final {
  double length{}, start{}, end{}, coil{};
  bool curl_start{}, curl_end{}, flip_start{}, flip_end{};
  double angle(double distance) const noexcept {
    if (curl_start && start > kEpsilon && distance < start)
      return curl_heading(4.0 * std::numbers::pi * start / length * (flip_start ? -1 : 1),
                          coil, std::clamp((start - distance) / start, 0.0, 1.0));
    if (curl_end && length - end > kEpsilon && distance > end)
      return curl_heading(4.0 * std::numbers::pi * (length - end) / length * (flip_end ? -1 : 1),
                          coil, std::clamp((distance - end) / (length - end), 0.0, 1.0));
    return 0.0;
  }
};

struct BranchPhase final {
  double amount{1.0}, offset{};
  double angle(const Phase& phase, double distance) const noexcept {
    return offset + amount * phase.angle(distance);
  }
};

struct EdgeMap final {
  Point start;
  CubicSegment source;
  double distance{};
  const Phase& phase;
  BranchPhase branch;
  CurlBudget& budget;

  Point derivative(double t) const noexcept {
    if (!budget.sample()) return {};
    const double u = 1.0 - t;
    const auto tangent = add(add(mul(sub(source.control1, start), 3 * u * u),
                                 mul(sub(source.control2, source.control1), 6 * u * t)),
                            mul(sub(source.end, source.control2), 3 * t * t));
    const double angle = branch.angle(phase, distance + cubic_arc_length(start, source, t));
    const double c = std::cos(angle), s = std::sin(angle);
    return {tangent.x * c - tangent.y * s, tangent.x * s + tangent.y * c};
  }
  Point integral(double from, double to) const noexcept {
    const double half = (to - from) * 0.5, center = (from + to) * 0.5;
    Point value{};
    for (std::size_t i = 0; i < kGaussWeights.size(); ++i)
      value = add(value, mul(derivative(center + half * kGaussAbscissae[i]), kGaussWeights[i]));
    return mul(value, half);
  }
};

// Sample once per maximal branch, independent of how its curves are fragmented.
// Use the original arc midpoint: moving the result must not move its Field sample.
double branch_amount(const CurlNetwork& graph, std::size_t child_index, const BendIntent& intent,
                     const BendEvaluationContext& context, const CanonicalPath* input) {
  if (!context.parameter_value) return intent.curl_amount;
  auto tip = child_index;
  const auto next_child = [&](std::size_t node) {
    for (const auto edge_index : graph.nodes[node].edges) {
      if (edge_index == graph.nodes[node].parent_edge) continue;
      const auto& edge = graph.edges[edge_index];
      return edge.start == node ? edge.end : edge.start;
    }
    return kNoConnection;
  };
  while (graph.nodes[tip].edges.size() == 2) tip = next_child(tip);
  const auto& first = graph.edges[graph.nodes[child_index].parent_edge];
  const auto parent = first.start == child_index ? first.end : first.start;
  const double midpoint = (graph.nodes[parent].distance + graph.nodes[tip].distance) * 0.5;
  while (graph.nodes[child_index].distance < midpoint) child_index = next_child(child_index);
  const auto& child = graph.nodes[child_index];
  const auto& edge = graph.edges[child.parent_edge];
  const bool reverse = edge.start == child_index;
  const auto& start = graph.nodes[reverse ? edge.end : edge.start];
  const auto source = reverse ? CubicSegment{edge.segment.control2, edge.segment.control1, child.point}
                              : edge.segment;
  const double t = parameter_at_length(start.point, source, midpoint - start.distance, edge.length);
  return std::clamp(deformer_parameter_field_value(context, kCurlAmount, intent.curl_amount, 0.0,
      cubic_point(start.point, source, t), input, start.source_element, child.source_element, t), -1.0, 1.0);
}

bool map_component(const CurlNetwork& graph, const NetworkComponent& component, const Phase& phase,
                   const BendIntent& intent, const BendEvaluationContext& context, const CanonicalPath* input,
                   std::vector<Point>& mapped_nodes, std::vector<Piece>& mapped_edges,
                   std::vector<BranchPhase>& branches, CurlBudget& budget, bool& changed) {
  for (std::size_t i = 1; i < component.order.size(); ++i) {
    const auto child_index = component.order[i];
    const auto& child = graph.nodes[child_index];
    const auto& edge = graph.edges[child.parent_edge];
    const bool reverse = edge.start == child_index;
    const auto parent_index = reverse ? edge.end : edge.start;
    const auto& parent = graph.nodes[parent_index];
    const bool root = parent.parent_edge == kNoConnection;
    auto branch = branches[parent_index];
    if (root || parent.edges.size() != 2) {
      branch.amount = branch_amount(graph, child_index, intent, context, input);
      // Siblings inherit one parent rotation; their own signed turning starts here.
      branch.offset = branches[parent_index].offset +
          (branches[parent_index].amount - branch.amount) * phase.angle(parent.distance);
    }
    branches[child_index] = branch;
    const auto source = reverse ? CubicSegment{edge.segment.control2, edge.segment.control1, child.point}
                                : edge.segment;
    const Point start = mapped_nodes[parent_index];
    Piece output{start, {}};
    const bool identity = branch.angle(phase, parent.distance) == 0.0 &&
        branch.angle(phase, child.distance) == 0.0 &&
        branch.angle(phase, std::clamp(phase.start, parent.distance, child.distance)) == 0.0 &&
        branch.angle(phase, std::clamp(phase.end, parent.distance, child.distance)) == 0.0;
    changed = changed || !identity;
    if (identity) {
      if (++budget.segments > kMaximumSegments) return false;
      const auto offset = sub(start, parent.point);
      output.segments.push_back({add(source.control1, offset), add(source.control2, offset), add(source.end, offset)});
    } else {
      const EdgeMap mapping{parent.point, source, parent.distance, phase, branch, budget};
      if (!append_curl_interval(mapping, 0.0, 1.0, start, output)) return false;
    }
    mapped_nodes[child_index] = output.segments.back().end;
    mapped_edges[child.parent_edge] = reverse ? reverse_piece(output) : std::move(output);
  }
  return true;
}

}  // namespace

BendEvaluationResult evaluate_curl_network(const std::shared_ptr<const CanonicalPath>& input,
    const BendIntent& intent, const BendEvaluationContext& context) {
  BendEvaluationResult result;
  result.path = input;
  if (!input) { result.passthrough = true; return result; }
  if (!intent.curl_start && !intent.curl_end) return result;
  const auto graph = prepare_curl_network(*input);
  if (!graph->warning.empty()) {
    result.warning = graph->warning; result.passthrough = true; return result;
  }
  std::vector<Point> mapped_nodes;
  mapped_nodes.reserve(graph->nodes.size());
  for (const auto& node : graph->nodes) mapped_nodes.push_back(node.point);
  std::vector<Piece> mapped_edges(graph->edges.size());
  std::vector<BranchPhase> branches(graph->nodes.size());
  std::vector<bool> changed(graph->components.size());
  CurlBudget budget;
  for (std::size_t index = 0; index < graph->components.size(); ++index) {
    const auto& component = graph->components[index];
    if (component.length <= kEpsilon) continue;
    const auto& root = graph->nodes[component.order.front()];
    auto sampled = intent;
    apply_deformer_parameter_fields(sampled, intent, context, root.point, input.get(),
                                    root.source_element, root.source_element);
    double from = sampled.start, to = sampled.end;
    if (intent.curl_distribution == RangeDistribution::sequential) {
      from = std::clamp(from * graph->components.size() - index, 0.0, 1.0);
      to = std::clamp(to * graph->components.size() - index, 0.0, 1.0);
    }
    from = std::clamp(from + sampled.curl_offset, 0.0, 1.0);
    to = std::clamp(to + sampled.curl_offset, 0.0, 1.0);
    if (to < from || ((!intent.curl_start || from <= kEpsilon) &&
                                 (!intent.curl_end || to >= 1.0 - kEpsilon))) continue;
    if (component.cyclic) {
      result.warning = "Connected Network Curl requires open branching networks; cyclic components are passed through";
      continue;
    }
    const Phase phase{component.length, from * component.length, to * component.length, sampled.curl_coil,
        intent.curl_start, intent.curl_end, intent.curl_start_flip, intent.curl_end_flip};
    branches[component.order.front()].amount = sampled.curl_amount;
    bool component_changed = false;
    if (!map_component(*graph, component, phase, intent, context, input.get(),
                       mapped_nodes, mapped_edges, branches, budget, component_changed)) {
      result.warning = "Connected Network Curl could not meet its 0.01-unit tolerance within the work/segment budget; input is passed through";
      result.passthrough = true; return result;
    }
    changed[index] = component_changed;
  }
  if (std::ranges::none_of(changed, [](bool value) { return value; })) return result;
  auto output = std::make_shared<CanonicalPath>();
  output->fill_rule = input->fill_rule;
  Rect bounds;
  bool first = true;
  std::size_t emitted = 0;
  for (std::size_t c = 0; c < graph->contours.size(); ++c) {
    const auto& contour = graph->contours[c];
    const auto& edges = graph->contour_edges[c];
    if (edges.empty() || !changed[graph->nodes[graph->edges[edges.front()].start].component]) {
      emitted += contour.segments.size();
      append_original(*output, contour, bounds, first);
    } else {
      const auto start = mapped_edges[edges.front()].start;
      output->elements.push_back({PathVerb::move, {{start, {}, {}}}});
      include_point(bounds, first, start);
      for (const auto edge : edges) for (const auto& segment : mapped_edges[edge].segments) {
        ++emitted;
        output->elements.push_back({PathVerb::cubic, {{segment.control1, segment.control2, segment.end}}});
        include_point(bounds, first, segment.control1); include_point(bounds, first, segment.control2);
        include_point(bounds, first, segment.end);
      }
    }
    if (emitted > kMaximumSegments) {
      result.warning = "Connected Network Curl exceeded 100000 output segments; input is passed through";
      result.passthrough = true; return result;
    }
  }
  output->bounds = first ? Rect{} : bounds;
  result.path = std::move(output);
  result.subdivided_segments = emitted;
  return result;
}

}  // namespace vecto::core::curl_detail
