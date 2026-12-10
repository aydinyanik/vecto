#include "vecto/core/node_graph_modifiers.hpp"
#include "vecto/core/graph_geometry.hpp"
#include "vecto/geometry/generate.hpp"
#include "generate_path_dispatch.hpp"
#include "graph_attribute_transfer.hpp"
#include "node_graph_bend.hpp"
#include "node_graph_deformer_inputs.hpp"
#include "node_graph_generate_fields.hpp"
#include "node_graph_item_modifiers.hpp"
#include "node_graph_set_appearance.hpp"
#include "overlap_trim_evaluator.hpp"
#include "transform_modifier_evaluator.hpp"
#include "vecto/core/rect_geometry.hpp"
#include <algorithm>
#include <cmath>

namespace vecto::core {
namespace {
// Generated contours keep the source appearance role: closed output fills.
bool closed(const CanonicalPath& path) {
  const auto moves = std::ranges::count(path.elements, PathVerb::move, &PathElement::verb);
  return moves && moves == std::ranges::count(path.elements, PathVerb::close, &PathElement::verb);
}
bool finite_matrix(AffineTransform m) {
  return std::isfinite(m.a) && std::isfinite(m.b) && std::isfinite(m.c) &&
      std::isfinite(m.d) && std::isfinite(m.tx) && std::isfinite(m.ty);
}
}  // namespace

std::optional<GraphValue> evaluate_graph_modifier(const PropertyGraphNode& node,
    const std::vector<GraphValue>& inputs, std::string& error, double time_seconds,
    const GeometryEvaluationContext& context, GraphDeformerFields* fields) {
  const auto fail = [&](std::string message) -> std::optional<GraphValue> { error = std::move(message); return {}; };
  const auto geometry_count = graph_geometry_input_count(node);
  if (!graph_modifier_type(node.native_type) || inputs.size() != graph_input_count(node) || inputs.size() < geometry_count)
    return fail("Modifier settings are invalid.");
  // Referencing kinds read a document object; only a graph pass can resolve it.
  if (graph_modifier_reference(node)) return fail("This modifier reads a document object; evaluate it in its graph.");
  // Trail draws the history of earlier frames, which only a graph pass replays.
  if (node.native_type == "modifier.generate.trail") return fail("Trail draws its input's frame history; evaluate it in its graph.");
  // Extra sockets are optional; unconnected ones read as a missing reference.
  GraphDeformerInputs sockets;
  GraphItemModifierInputs items;
  bool reads_maze = false;
  for (const auto& socket : graph_modifier_inputs(node.native_type)) {
    if (socket.port >= geometry_count) return fail("Modifier settings are invalid.");
    const auto* value = std::get_if<GraphGeometryPtr>(&inputs[socket.port]);
    if (!value) return fail(std::string{"Connect Geometry to the "} + std::string{socket.label} + " input.");
    if (*value) for (const auto& member : (*value)->members)
      if (!member.path || !finite_matrix(member.local_matrix)) return fail("Input geometry has an invalid path or transform.");
    switch (socket.role) {
      case GraphModifierInputRole::guide_curve: sockets.guide = *value; break;
      case GraphModifierInputRole::rail_curve: sockets.rail = *value; break;
      case GraphModifierInputRole::fit_curve: sockets.fit = *value; break;
      case GraphModifierInputRole::cutters: sockets.cutters = *value; break;
      case GraphModifierInputRole::maze: reads_maze = true; break;
      case GraphModifierInputRole::custom_shape: items.shape = *value; break;
      case GraphModifierInputRole::target_curve: items.target = *value; break;
      case GraphModifierInputRole::morph_stop: items.stops.push_back(*value); break;
    }
  }
  const auto* input = std::get_if<GraphGeometryPtr>(&inputs.front());
  if (reads_maze) {
    // Maze Solution draws the first solved route of its Maze, in that member's space.
    auto output = std::make_shared<GraphGeometry>();
    if (input && *input) for (const auto& member : (*input)->members) {
      if (!member.maze_solution) continue;
      if (!finite_matrix(member.local_matrix)) return fail("Input geometry has an invalid path or transform.");
      GraphGeometry::Member solution{member.maze_solution, member.local_matrix, 0, 1, false};
      solution.filled_region = closed(*solution.path);
      output->members.push_back(std::move(solution));
      break;
    }
    return GraphValue{GraphGeometryPtr{std::move(output)}};
  }
  // Speed Lines draw without a guide and Circle Packing fills its Target without sources.
  static const GraphGeometryPtr kNoGeometry = std::make_shared<GraphGeometry>();
  if ((!input || !*input) && (node.native_type == "modifier.generate.speed-lines" ||
      node.native_type == "modifier.generate.circle-packing")) input = &kNoGeometry;
  if (!input || !*input) return fail("Connect Geometry to the Geometry input.");
  const auto& members = (*input)->members;
  if (members.size() > kMaximumClonerCount) return fail("Geometry exceeds the native member budget.");
  for (const auto& member : members)
    if (!member.path || !finite_matrix(member.local_matrix)) return fail("Input geometry has an invalid path or transform.");
  std::vector<AnimationValue> values;
  for (std::size_t port = geometry_count; port < inputs.size(); ++port) std::visit([&](const auto& value) {
    if constexpr (std::is_constructible_v<AnimationValue, decltype(value)>) values.emplace_back(value);
  }, inputs[port]);
  auto configured = configured_graph_modifier(node, values);
  if (!configured) return fail("Modifier settings have an incompatible type or value.");
  auto& document = configured->document;
  const auto& label = configured->type->label;

  if (const auto* bend = document.find_bend(configured->owner)) {
    auto result = graph_deformer_reads_inputs(bend->kind)
        ? evaluate_graph_referenced_deformer(document, *bend, *input, sockets, context, error, fields)
        : evaluate_graph_bend(*bend, *input, context, error, fields);
    const auto* output = result ? std::get_if<GraphGeometryPtr>(&*result) : nullptr;
    if (!output || *output == *input || (*output)->members.size() != members.size()) return result;
    // Deformation moves points in place; each member keeps its attributes.
    auto deformed = std::make_shared<GraphGeometry>(**output);
    for (std::size_t i = 0; i < members.size(); ++i) transfer_graph_attributes(members[i], deformed->members[i], true);
    // ... and its look (Set Appearance).
    carry_graph_member_appearance(**input, *deformed);
    return GraphValue{GraphGeometryPtr{std::move(deformed)}};
  }

  auto intent = *document.find_generate_modifier(configured->owner);
  if (graph_item_modifier(intent.kind)) {
    const auto& properties = configured->type->properties;
    for (std::size_t i = 0; i < properties.size() && i < values.size(); ++i)
      if (properties[i].id == kGraphHalftoneToneAttribute)
        if (const auto* name = std::get_if<std::string>(&values[i])) items.tone_attribute = *name;
    return evaluate_graph_item_modifier(document, intent, node.id, **input, items, time_seconds, context, error);
  }
  intent.id = node.id;
  if (members.empty()) return GraphValue{GraphGeometryPtr{std::make_shared<GraphGeometry>()}};
  std::vector<CanonicalPath> paths;
  paths.reserve(members.size());
  for (const auto& member : members) paths.push_back(*transform_canonical_path(member.path, member.local_matrix));
  if (intent.kind == GenerateModifierKind::transform) {
    // Rigid: one map about the center of the inputs' owner-local bounds (or the fixed
    // pivot); members keep their paths, attributes and instance placements.
    std::vector<Rect> boxes;
    boxes.reserve(members.size());
    for (const auto& member : members) boxes.push_back(transformed_bounds(member.path->bounds, member.local_matrix));
    const auto matrix = transform_modifier_matrix(intent.transform_modifier, transform_modifier_center(boxes));
    auto output = std::make_shared<GraphGeometry>(**input);
    for (auto& member : output->members) {
      member.local_matrix = compose(matrix, member.local_matrix);
      if (member.instance) member.instance = std::make_shared<const GraphInstancePlacement>(GraphInstancePlacement{
          member.instance->id, compose(matrix, member.instance->matrix)});
      if (!finite_matrix(member.local_matrix)) return fail("Transform produced a non-finite transform.");
    }
    return GraphValue{GraphGeometryPtr{std::move(output)}};
  }
  if (intent.kind == GenerateModifierKind::overlap_trim) {
    // Graph geometry has no stroke, so only the Gap pads the cutters. Consecutive
    // members sharing a multi-member index form one group, as hierarchy members do.
    std::vector<OverlapTrimMember> trim;
    trim.reserve(members.size());
    std::size_t group{};
    for (std::size_t i = 0; i < members.size(); ++i) {
      const bool shared = i && members[i].count > 1 && members[i].count == members[i - 1].count &&
          members[i].index == members[i - 1].index;
      if (!shared) ++group;
      trim.push_back({std::make_shared<const CanonicalPath>(std::move(paths[i])), 0.0, group, intent.distance, true});
    }
    const char* failure{};
    const auto trimmed = trim_overlap_paths(trim, context.quality, failure);
    if (!trimmed) return fail(std::string{failure});
    auto output = std::make_shared<GraphGeometry>();
    for (std::size_t i = 0; i < members.size(); ++i) {
      const auto& path = (*trimmed)[i];
      if (path->elements.empty()) continue;
      if (path == trim[i].silhouette) { output->members.push_back(members[i]); continue; }
      GraphGeometry::Member member{path, {}, members[i].index, members[i].count, false};
      member.filled_region = closed(*path);
      transfer_graph_attributes(members[i], member, false);
      carry_graph_member_look(members[i], member);
      output->members.push_back(std::move(member));
    }
    return GraphValue{GraphGeometryPtr{std::move(output)}};
  }
  geometry::GenerateEvaluationContext native;
  native.quality = context.quality;
  native.host_to_document = context.local_to_document;
  native.time_seconds = time_seconds;
  // Wired Fields sample as on the scene Generate modifier (GraphGenerateFields).
  GraphGenerateFields fielded(intent, paths, **input, fields);
  if (std::string message; !fielded.bind(native, message)) return fail(std::move(message));
  auto* sampling = fielded.sampling();
  GeneratePathDispatch dispatch;
  if (sampling && sampling->per_curve()) dispatch.generated = sampling->evaluate_per_curve({}, 100'000);
  else dispatch = evaluate_generate_paths({&paths, {}, {}, false, {}, {}}, fielded.intent(), 100'000, native);
  auto& generated = dispatch.generated;
  if (dispatch.aggregate_failed) return fail(label + " could not combine its contributors; native source bypass is active.");
  if (generated.overflow) return fail(label + " exceeded the native work/output budget.");
  const bool overlay = intent.kind == GenerateModifierKind::path_outline ||
      intent.kind == GenerateModifierKind::extrude || intent.kind == GenerateModifierKind::edge_highlight;
  if (generated.paths.empty()) {
    // The hierarchy shows the source alone for empty overlays.
    if (intent.kind == GenerateModifierKind::extrude || intent.kind == GenerateModifierKind::edge_highlight) return GraphValue{*input};
    if (generated.valid_empty) return GraphValue{GraphGeometryPtr{std::make_shared<GraphGeometry>()}};
    return fail(label + " has no usable contours; native source bypass is active.");
  }
  auto output = std::make_shared<GraphGeometry>();
  const auto produced = generated.paths.size();
  // Like the hierarchy Maze, primary members carry the solved route for Maze Solution.
  std::shared_ptr<const CanonicalPath> maze_solution;
  if (intent.kind == GenerateModifierKind::maze && produced > 1)
    maze_solution = std::make_shared<const CanonicalPath>(generated.paths[1].path);
  const auto* merged_look = first_graph_member_look({input, 1});
  for (std::size_t i = 0; i < produced; ++i) {
    auto& path = generated.paths[i];
    if (intent.kind == GenerateModifierKind::maze && path.role == geometry::GenerateRole::secondary &&
        !intent.maze.show_solution) continue;
    std::optional<std::size_t> origin = path.source_index;
    if (!origin && !path.source_indices.empty()) origin = path.source_indices.front();
    // Aggregating kinds report no provenance; a lone input member is the unambiguous source.
    if (!origin && members.size() == 1) origin = 0;
    const auto* source = origin && *origin < members.size() ? &members[*origin] : nullptr;
    GraphGeometry::Member member{std::make_shared<const CanonicalPath>(std::move(path.path)), {},
        source ? source->index : static_cast<std::uint32_t>(i), source ? source->count : static_cast<std::uint32_t>(produced), false};
    member.filled_region = closed(*member.path);
    if (maze_solution && path.role == geometry::GenerateRole::primary) member.maze_solution = maze_solution;
    if (source) transfer_graph_attributes(*source, member, false);
    // A result made from one shape keeps that shape's look; one made from several takes the
    // first look found among them (Set Appearance).
    if (source) carry_graph_member_look(*source, member);
    else if (merged_look) carry_graph_member_look(*merged_look, member);
    output->members.push_back(std::move(member));
  }
  if (overlay) output->members.insert(output->members.end(), members.begin(), members.end());
  return GraphValue{GraphGeometryPtr{std::move(output)}};
}
}  // namespace vecto::core
