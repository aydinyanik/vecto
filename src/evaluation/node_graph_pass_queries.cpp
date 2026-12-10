// Property reads (Authored, Animated, Result, At Time) and the query nodes of a pass: raycasts,
// Roll on Surface, Clip Timing, Track and Surface Samples, Sample Field, Field and particle nodes.
#include "node_graph_motion.hpp"
#include "node_graph_pose.hpp"
#include "node_graph_pass.hpp"
#include "vecto/core/node_graph_landmark.hpp"
#include "node_graph_program.hpp"
#include "vecto/core/color_component_animation.hpp"
#include "vecto/core/graph_particles.hpp"
#include "vecto/core/node_graph_clip_timing.hpp"
#include "vecto/core/node_graph_lists.hpp"
#include "vecto/core/node_graph_fields.hpp"
#include "vecto/core/node_graph_pose.hpp"
#include "vecto/core/node_graph_tag_properties.hpp"

#include <algorithm>
#include <cmath>

namespace vecto::core::graph_engine {
namespace {
bool component_id(std::string_view id) noexcept {
  return id.size() > 2 && (id.ends_with(".x") || id.ends_with(".y") || id.ends_with("_x") || id.ends_with("_y"));
}
// A targeted lookup of `asked` (graph_properties_for) builds the entry of `id` exactly as a lookup of
// `id` alone does when it asks for every id that entry depends on: `id` itself, or the pair base of
// the component `asked` (its family includes the base, both components and their alternates).
bool lookup_covers(std::string_view asked, std::string_view id) noexcept {
  if (asked == id) return true;
  return component_id(asked) && !component_id(id) && asked.substr(0, asked.size() - 2) == id;
}
// The catalog entry a read socket addresses (null: unavailable), one lookup per target and socket
// per pass: graph_property(document, target, socket), or the same entry of a write's lookup that
// asked for that id this pass.
const GraphWriteProperty* read_spec(GraphPass& pass, const Uuid& target, std::string_view socket) {
  auto& entries = pass.read_specs[target];
  for (const auto& entry : entries) if (entry.socket == socket) return entry.spec;
  auto& entry = entries.emplace_back(GraphPass::ReadSpec{std::string(socket), nullptr, nullptr});
  if (const auto at = pass.index.write_targets.find(target); at != pass.index.write_targets.end())
    for (const auto index : at->second) {
      const auto& write = pass.cache.program[index];
      bool connected = false;
      for (std::size_t port = 0; port < write.input_properties.size() && port < write.inputs.size() && !connected; ++port)
        connected = write.inputs[port] && lookup_covers(write.input_properties[port], socket);
      if (!connected) continue;
      const auto found = std::ranges::find(write.properties, socket, &GraphWriteProperty::id);
      entry.spec = found == write.properties.end() ? nullptr : &*found;
      return entry.spec;
    }
  if (auto found = graph_property(pass.document, target, socket)) {
    entry.owned = std::make_unique<const GraphWriteProperty>(std::move(*found));
    entry.spec = entry.owned.get();
  }
  return entry.spec;
}

// A connected Geometry Output in a lower graph tag on the reader's own object.
std::optional<Context> previous_geometry_output(const GraphPass& pass, const Context& reader) {
  std::optional<Context> found;
  for (const auto& ctx : pass.contexts)
    if (ctx.node->kind == K::output_geometry && graph_input(*ctx.node, 0) && ctx.graph().owner == reader.graph().owner &&
        ctx.slot->stack < reader.slot->stack) found.emplace(ctx);
  return found;
}

std::optional<GraphValue> read_component(GraphPass& pass, const Context& ctx, const Uuid& target, std::string_view id,
                                         const std::optional<double>& at_frame) {
  const auto& node = *ctx.node;
  const auto& document = pass.document;
  std::optional<GraphValue> value;
  const auto* list = pass.index.destination(target, destination_address(id));
  // Result reads the top of the stack; Animated reads the writer below this graph tag.
  std::optional<std::size_t> source;
  if (list) {
    if (node.kind == K::read_result && pass_stacked(pass, *list)) source = list->back();
    else if (node.kind == K::read_animated) source = pass_previous_writer(pass, *list, ctx);
  }
  if (source || (node.kind == K::read_result && list)) {
    if (source) value = pass_write(pass, *source);
    if (value && source && pass_coupled_failed(pass, *source)) value.reset();
    if (value && source) {
      const auto& written = pass.writers[*source].compiled->property;
      if (const auto* point = std::get_if<Point>(&*value)) value = id == written.second ? point->y : point->x;
      const auto component = parse_color_component_property(id);
      const auto written_component = parse_color_component_property(written.id);
      if (component && std::holds_alternative<Color>(*value)) value = color_component_value(std::get<Color>(*value), component->component);
      else if (!component && written_component && std::holds_alternative<double>(*value)) {
        const auto base = graph_property_base(document, target, id);
        if (base && std::holds_alternative<Color>(*base)) value = color_with_component(std::get<Color>(*base), written_component->component, std::get<double>(*value));
        else value.reset();
      }
    }
    if (!value) pass_diagnose(pass, ctx, "Result is unavailable because its writer is invalid or conflicting.");
  } else if (node.kind == K::read_at_time) {
    if (!at_frame) return value;
    const auto& source_document = pass.authored ? *pass.authored : document;
    const auto owner = graph_property_owner(source_document, target, id);
    const auto sample = [&](std::string_view property) -> std::optional<AnimationValue> {
      const auto* track = source_document.find_composed_read_animation_track(owner, property);
      return track && track->enabled ? sample_track(*track, *at_frame) : std::nullopt;
    };
    auto sampled = sample(id);
    // Colors compose as sampling does (CORE-077): a whole color takes its enabled
    // channel tracks, and a channel without its own track reads the whole color's.
    const auto component = parse_color_component_property(id);
    if (!sampled && component)
      if (const auto whole = sample(component->color_property); whole && std::holds_alternative<Color>(*whole))
        sampled = color_component_value(std::get<Color>(*whole), component->component);
    if (!sampled) sampled = graph_property_base(source_document, target, id);
    if (sampled && !component && std::holds_alternative<Color>(*sampled)) {
      const auto original = std::get<Color>(*sampled);
      auto channels = animation_oklch(original);
      bool channel_sampled = false;
      bool rgb = false;
      for (const auto channel : kColorAnimationComponents) {
        const auto channel_value = sample(color_component_animation_property(id, channel));
        const auto* number = channel_value ? std::get_if<double>(&*channel_value) : nullptr;
        if (!number || !std::isfinite(*number)) continue;
        double next = *number;
        if (channel == ColorAnimationComponent::alpha) next = std::clamp(next, 0.0, 1.0);
        else if (channel == ColorAnimationComponent::chroma) next = std::max(next, 0.0);
        color_component(channels, channel) = next;
        channel_sampled = true;
        rgb |= channel != ColorAnimationComponent::alpha;
      }
      if (channel_sampled) {
        Color composed = rgb ? color_in_space(animation_rgb(channels), original.space) : original;
        composed.alpha = channels.alpha;
        sampled = composed;
      }
    }
    if (sampled) std::visit([&](const auto& v) { value = GraphValue{v}; }, *sampled);
  } else {
    const auto base = graph_property_base(node.kind == K::read_authored && pass.authored ? *pass.authored : document, target, id);
    if (base) std::visit([&](const auto& v) { value = GraphValue{v}; }, *base);
  }
  return value;
}

std::optional<GraphValue> raycast(GraphPass& pass, const Context& ctx, std::string_view socket) {
  const auto& node = *ctx.node;
  std::optional<GraphValue> value;
  auto at = pass.ray_results.find(ctx.index());
  if (at == pass.ray_results.end()) {
    GraphRaycastResult hit;
    std::vector<GraphValue> args;
    for (std::size_t port = 0; port < graph_input_count(node); ++port)
      if (const auto v = pass_input(pass, ctx, port)) args.push_back(*v);
    const auto target = resolve_graph_reference(pass.document, ctx.graph().owner, node.reference, &hit.error);
    if (args.size() != graph_input_count(node)) hit.error = "Raycast input is unavailable.";
    if (hit.error.empty() && target) {
      if (!pass.raycasts) pass.raycasts.emplace(pass.document, pass.frame, pass.outer);
      hit = pass.raycasts->cast(*target, node.kind, args); ++pass.result.operations;
    }
    if (!hit.error.empty()) pass_diagnose(pass, ctx, hit.error);
    at = pass.ray_results.emplace(ctx.index(), std::move(hit)).first;
  } else ++pass.result.cache_hits;
  if (const auto output = at->second.outputs.find(std::string(socket)); output != at->second.outputs.end()) value = output->second;
  else if (at->second.error.empty()) pass_diagnose(pass, ctx, "Raycast output socket is unavailable.");
  return value;
}

std::optional<GraphValue> roll_on_surface(GraphPass& pass, const Context& ctx, std::string_view socket) {
  const auto& node = *ctx.node;
  std::optional<GraphValue> value;
  // One solve per node and evaluation serves both outputs.
  auto at = pass.roll_results.find(ctx.index());
  if (at == pass.roll_results.end()) {
    std::string error;
    std::optional<GraphRollResult> solved;
    const auto shape = pass_input(pass, ctx, 0), travel = pass_input(pass, ctx, 1), start_x = pass_input(pass, ctx, 2),
               start_rotation = pass_input(pass, ctx, 3);
    const auto* shape_geometry = shape ? std::get_if<GraphGeometryPtr>(&*shape) : nullptr;
    const auto* travel_point = travel ? std::get_if<Point>(&*travel) : nullptr;
    const auto* owner = pass.document.transform_of(ctx.graph().owner);
    GraphGeometryPtr ground;
    if (!node.reference.absolute || node.reference.target.empty()) error = "Pick the ground object to roll on.";
    else if (const auto target = resolve_graph_reference(pass.document, ctx.graph().owner, node.reference, &error)) {
      ground = pass.resources.geometry(*target, ctx.graph().owner, false, error);
    }
    if (error.empty() && (!shape_geometry || !*shape_geometry || !travel_point || !owner || !ground || !start_x || !start_rotation ||
        !std::holds_alternative<double>(*start_x) || !std::holds_alternative<double>(*start_rotation)))
      error = "Roll on Surface needs Geometry, Position, Start X and Start Rotation.";
    if (error.empty())
      solved = graph_roll_on_surface(**shape_geometry, *ground, *owner, *travel_point,
          std::get<double>(*start_x), std::get<double>(*start_rotation), error);
    ++pass.result.operations;
    at = pass.roll_results.emplace(ctx.index(), std::pair{solved, error}).first;
    if (!error.empty()) pass_diagnose(pass, ctx, error);
  }
  if (const auto& solved = at->second.first) {
    if (socket == "position") value = solved->position;
    else if (socket == "rotation") value = solved->rotation;
  }
  return value;
}

std::optional<GraphValue> track_sample(GraphPass& pass, const Context& ctx, std::string_view socket) {
  const auto& node = *ctx.node;
  std::optional<GraphValue> value;
  std::string error;
  const auto hold = pass_input(pass, ctx, 0);
  const auto* held = hold ? std::get_if<bool>(&*hold) : nullptr;
  if (!pass.tracks) pass.tracks.emplace(pass.document, pass.frame, pass.authored, pass.geometry_context.quality == EvaluationQuality::final,
                                        pass.outer ? pass.outer->shutter_center : std::nullopt);
  // Surface Sample placements: connected Vec2D inputs, else the surface's own corners.
  auto uv = kSurfaceUnitCorners;
  for (std::size_t port = 1; port <= 4 && graph_is_surface_sample(node.kind) && error.empty(); ++port)
    if (graph_input(node, port)) {
      const auto v = pass_input(pass, ctx, port);
      const auto* p = v ? std::get_if<Point>(&*v) : nullptr;
      if (p && std::isfinite(p->x) && std::isfinite(p->y)) uv[port - 1] = *p;
      else error = "Surface Sample placements require finite Vector2 values.";
    }
  const Document* placement = nullptr;
  if (held && error.empty()) {
    auto chain = pass.placement_chains.find(ctx.index());
    if (chain == pass.placement_chains.end())
      chain = pass.placement_chains.emplace(ctx.index(), pass.tracks->placement_chain(node, ctx.graph().owner)).first;
    placement = pass_track_placement(pass, chain->second, error);
  }
  // Use Solved Point (a Track Sample's second input): the Track constraint's solved-point sampling.
  bool solved_point{};
  if (graph_is_track_sample(node.kind) && error.empty()) {
    const auto solved = pass_input(pass, ctx, 1);
    if (const auto* flag = solved ? std::get_if<bool>(&*solved) : nullptr) solved_point = *flag;
    else error = "Solved Point requires a Boolean value.";
  }
  if (!held) error = "Hold requires a Boolean value.";
  else if (!error.empty()) {}
  else if (const auto sample = pass.tracks->sample(node, ctx.graph().owner, *held, error, placement, &uv, solved_point)) {
    const bool surface = graph_is_surface_sample(node.kind);
    const auto corner = std::ranges::find(kSurfaceSampleCorners, socket);
    if (socket == kTrackSampleValid) value = sample->valid;
    else if (socket == kTrackSampleQuality) value = sample->quality;
    else if (!surface && socket == kTrackSamplePosition) value = sample->position;
    else if (surface && corner != kSurfaceSampleCorners.end()) value = sample->corners[std::size_t(corner - kSurfaceSampleCorners.begin())];
    else if (surface && sample->lens_unusable && (socket == kSurfaceSampleLensCenter || socket == kSurfaceSampleLensModel || sample->lens(socket)))
      error = "The tracker's lens cannot be carried into this node's space (its scale or focal length is out of range); position and corners are unaffected";
    else if (surface && socket == kSurfaceSampleLensCenter) value = sample->lens_center;
    else if (surface && socket == kSurfaceSampleLensModel) value = std::string(lens_model_id(sample->lens_model));
    else if (const auto lens = surface ? sample->lens(socket) : std::nullopt) value = *lens;
    else error = "Track Sample output socket is unavailable.";
  }
  if (!error.empty()) pass_diagnose(pass, ctx, error);
  ++pass.result.operations;
  return value;
}

std::optional<GraphValue> sample_field(GraphPass& pass, const Context& ctx, std::string_view socket) {
  const auto& node = *ctx.node;
  std::optional<GraphValue> value;
  std::string error;
  std::vector<GraphValue> args;
  for (std::size_t port = 0; port < 5; ++port)
    if (const auto v = pass_input(pass, ctx, port)) args.push_back(*v);
  GraphFieldPtr field;
  if (graph_input(node, 5)) {
    const auto v = pass_input(pass, ctx, 5);
    if (v && std::holds_alternative<GraphFieldPtr>(*v)) field = std::get<GraphFieldPtr>(*v);
    if (!field) error = "Sample Field requires a Field input.";
  } else if (const auto target = resolve_graph_reference(pass.document, ctx.graph().owner, node.reference, &error))
    field = pass.resources.field(*target, error);
  if (socket != "weight") error = "Sample Field output socket is unavailable.";
  else if (args.size() != 5) error = "Sample Field input is unavailable.";
  if (error.empty() && field) {
    if (!pass.fields) pass.fields.emplace(pass.document, pass.authored ? *pass.authored : pass.document, pass.frame, pass.images, pass.audio);
    if (const auto weight = pass.fields->sample(field, ctx.graph().owner, args, error)) value = *weight;
    ++pass.result.operations;
  }
  if (!error.empty()) pass_diagnose(pass, ctx, error);
  return value;
}
}  // namespace

bool graph_reads_property(PropertyGraphNodeKind kind) noexcept {
  return kind == K::read_authored || kind == K::read_animated || kind == K::read_result || kind == K::read_at_time;
}

std::optional<GraphValue> evaluate_property_read(GraphPass& pass, const Context& ctx, std::string_view socket) {
  const auto& node = *ctx.node;
  const auto& document = pass.document;
  std::optional<GraphValue> value;
  std::string error;
  const auto target = resolve_graph_reference(document, ctx.graph().owner, node.reference, &error);
  if (!target) pass_diagnose(pass, ctx, error);
  // At Time samples the property's own animation (pre-graph) at the connected time in seconds;
  // unconnected, it is the current time.
  std::optional<double> at_frame;
  if (node.kind == K::read_at_time) {
    // Seconds convert through the referenced object's own artboard clock, since its
    // keys are frames of that artboard (CORE-078).
    const auto* board = target ? document.owning_artboard(*target) : nullptr;
    if (!board) board = document.owning_artboard(ctx.graph().owner);
    const double rate = board ? board->timeline.fps : document.timeline().fps;
    if (!graph_input(node, 0)) at_frame = pass.frame;
    else if (const auto time = pass_input(pass, ctx, 0)) {
      const auto* number = std::get_if<double>(&*time);
      const auto* point = std::get_if<Point>(&*time);
      const double seconds = number ? *number : point ? point->x : std::nan("");
      if (std::isfinite(seconds)) at_frame = seconds * rate;
      else pass_diagnose(pass, ctx, "Time must be a finite Number of seconds.");
    }
  }
  const bool resource = socket == kGraphGeometry || socket == kGraphField;
  if (target && resource && node.kind == K::read_at_time) {
    // Never return current-time Geometry from a time-addressed read (CORE-080).
    pass_diagnose(pass, ctx, "At Time reads property animation; Geometry and Field outputs are unavailable.");
  } else if (target && resource) {
    auto& query = node.kind == K::read_authored ? pass.authored_resources : pass.resources;
    const auto below = socket == kGraphGeometry && node.kind != K::read_authored && *target == ctx.graph().owner
        ? previous_geometry_output(pass, ctx) : std::nullopt;
    if (below) value = pass_input(pass, *below, 0);
    else if (socket == kGraphField) { if (const auto field = query.field(*target, error)) value = field; }
    else if (const auto geometry = query.geometry(*target, ctx.graph().owner, node.source_look, error)) value = geometry;
    if (!error.empty()) pass_diagnose(pass, ctx, error);
  }
  const bool motion = graph_motion_socket(socket);
  if (target && motion) {
    // Authored reads a stationary pose; At Time reads the keyed motion at its time.
    const auto at = node.kind == K::read_authored ? std::nullopt : node.kind == K::read_at_time ? at_frame : std::optional{pass.frame};
    if (node.kind != K::read_at_time || at_frame) {
      value = graph_motion_value(pass.authored ? *pass.authored : document, *target, socket, at, error);
      if (!error.empty()) pass_diagnose(pass, ctx, error);
    }
  }
  const bool pose = graph_pose_socket(socket);
  if (target && pose) value = evaluate_pose_read(pass, ctx, *target, socket);
  const GraphWriteProperty* property{};
  if (target && !resource && !motion && !pose) property = read_spec(pass, *target, socket);
  if (target && !property && !resource && !motion && !pose) pass_diagnose(pass, ctx, "Property is unavailable on the referenced object.");
  if (property) {
    const auto& spec = *property;
    value = read_component(pass, ctx, *target, graph_property_first(spec), at_frame);
    if (!spec.second.empty()) {
      const auto second = read_component(pass, ctx, *target, spec.second, at_frame);
      if (value && second && std::holds_alternative<double>(*value) && std::holds_alternative<double>(*second))
        value = Point{std::get<double>(*value), std::get<double>(*second)};
      else value.reset();
    }
  }
  return value;
}

bool graph_is_pass_query(PropertyGraphNodeKind kind) noexcept {
  return graph_is_raycast(kind) || kind == K::roll_on_surface || kind == K::clip_timing || graph_samples_track(kind) ||
      kind == K::sample_field || kind == K::field || graph_is_list(kind) || graph_is_particle(kind) || kind == K::solved_camera_sample;
}

std::optional<GraphValue> evaluate_pass_query(GraphPass& pass, const Context& ctx, std::string_view socket) {
  const auto& node = *ctx.node;
  if (graph_is_raycast(node.kind)) return raycast(pass, ctx, socket);
  if (node.kind == K::roll_on_surface) return roll_on_surface(pass, ctx, socket);
  if (node.kind == K::clip_timing) {
    std::string error;
    std::optional<GraphValue> value;
    std::optional<Uuid> target;
    // An absolute picked clip; the default owner-relative reference means "active clip".
    if (node.reference.absolute && !node.reference.target.empty()) target = resolve_graph_reference(pass.document, ctx.graph().owner, node.reference, &error);
    if (error.empty()) value = graph_clip_timing(pass.document, ctx.graph().owner, target, pass.frame, socket, error);
    if (!error.empty()) pass_diagnose(pass, ctx, error);
    return value;
  }
  if (node.kind == K::surface_stabilize) return evaluate_surface_stabilize(pass, ctx, socket);
  if (node.kind == K::solved_camera_sample) return evaluate_solved_camera(pass, ctx, socket);
  if (graph_is_landmark_sample(node.kind)) return evaluate_landmark_sample(pass, ctx, socket);
  if (graph_samples_track(node.kind)) return track_sample(pass, ctx, socket);
  if (node.kind == K::sample_field) return sample_field(pass, ctx, socket);
  std::vector<GraphValue> args;
  for (std::size_t port = 0; port < graph_input_count(node); ++port)
    if (const auto v = pass_input(pass, ctx, port)) args.push_back(*v);
  std::string error;
  std::optional<GraphValue> value;
  if (node.kind == K::field) {
    if (++pass.constructed_fields > 64) error = "Graph exceeds the 64 constructed Fields per evaluation budget.";
    else if (const auto field = evaluate_graph_field(pass.field_workspace, pass.document, ctx.graph().owner, node, args, error)) value = field;
  } else if (node.kind == K::field_list) {
    if ((pass.constructed_fields += graph_list_items(node).size()) > 64)
      error = "Graph exceeds the 64 constructed Fields per evaluation budget.";
    else if (const auto field = evaluate_graph_field_list(pass.field_workspace, pass.document, ctx.graph().owner, node, args, error)) value = field;
  } else if (node.kind == K::effector_list) {
    if ((pass.constructed_effectors += graph_list_items(node).size()) > 64)
      error = "Graph exceeds the 64 constructed Effectors per evaluation budget.";
    else if (const auto effectors = evaluate_graph_effector_list(pass.field_workspace, pass.document, ctx.graph().owner, node, args, error)) value = effectors;
  } else value = evaluate_graph_particle_node(pass.document, ctx.graph().owner, node, args, error);
  if (!error.empty()) pass_diagnose(pass, ctx, error);
  ++pass.result.operations;
  return value;
}
}  // namespace vecto::core::graph_engine
