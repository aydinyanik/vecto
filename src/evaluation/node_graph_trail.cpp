#include "node_graph_trail.hpp"

#include "graph_attribute_transfer.hpp"
#include "vecto/core/animation.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/graph_geometry.hpp"
#include "vecto/core/node_graph_modifiers.hpp"

#include <algorithm>
#include <cmath>
#include <set>
#include <unordered_map>

namespace vecto::core::graph_engine {
namespace {
constexpr double kFrameBudget = 16384;
constexpr std::size_t kByteBudget = 32U * 1024U * 1024U, kPointBudget = 4096;

std::string trail_key(const Context& ctx) {
  const auto& graph = ctx.graph();
  std::string key = graph.owner.text() + '/' + graph.tag.text();
  for (const auto& group : graph.path) key += '/' + group.text();
  return key + '/' + ctx.node->id.text();
}

// A member's strand prefix: its instance id when it has one, else its position. No '/'.
std::string member_prefix(const GraphGeometry::Member& member, std::size_t position) {
  if (!member.instance) return std::to_string(position);
  auto id = "instance:" + member.instance->id;
  std::ranges::replace(id, '/', ':');
  return id;
}

std::vector<TrailSourcePoint> collect_points(const GraphGeometry& input, TrailTrace trace, AffineTransform world) {
  std::vector<TrailSourcePoint> result;
  std::set<std::string> identities;
  const auto append = [&](std::string identity, Point position) {
    if (result.size() <= kPointBudget && std::isfinite(position.x) && std::isfinite(position.y) &&
        identities.insert(identity).second) result.push_back({std::move(identity), position});
  };
  for (std::size_t m = 0; m < input.members.size() && result.size() <= kPointBudget; ++m) {
    const auto& member = input.members[m];
    const auto matrix = compose(world, member.local_matrix);
    const auto key = member_prefix(member, m);
    if (trace == TrailTrace::pivot) { append(key + "/pivot", transform_point(matrix, Point{})); continue; }
    if (!member.path) continue;
    const auto& path = *member.path;
    const auto signature = trail_topology_signature(path);
    for (std::size_t i = 0; i < path.elements.size() && result.size() <= kPointBudget; ++i) {
      const auto& element = path.elements[i];
      if (element.verb == PathVerb::close) continue;
      // Named point ids (Create Points, Points to Curve, curve anchors) survive reordering.
      const bool named = member.point_ids && i < member.point_ids->size() && !(*member.point_ids)[i].empty();
      const auto identity = named ? member.point_namespace + '/' + (*member.point_ids)[i] : signature + '/' + std::to_string(i);
      append(key + '/' + identity, transform_point(matrix, trail_element_endpoint(element)));
    }
  }
  return result;
}

std::size_t history_bytes(const std::map<std::string, TrailHistory>& generators) {
  std::size_t bytes{};
  for (const auto& [id, generator] : generators) {
    bytes += sizeof(TrailHistory) + id.capacity();
    for (const auto& [key, strand] : generator.strands)
      bytes += sizeof(TrailStrand) + key.capacity() + 1024 + strand.samples.size() * sizeof(TrailSample);
  }
  return bytes;
}

// Advances the artboard's replay to `target`, rebuilding it under the hierarchy's reset rules.
// Returns the replayed generators, or null with `error` set.
const std::map<std::string, TrailHistory>* replay(GraphPass& pass, GraphTrailState& state, const Uuid& owner,
    std::string& error) {
  const auto* board = pass.document.owning_artboard(owner);
  const double first = board ? board->timeline.playback_start : pass.document.timeline().playback_start;
  const double target = std::floor(pass.frame);
  auto& replay = state.replays[board ? board->id.text() : std::string{}];
  const auto clear = [&] { replay.history.reset(); replay.frame.reset(); };
  if (target < first || target - first > kFrameBudget) {
    clear();
    if (target >= first) { error = "Trail history exceeds the 16384-frame reconstruction budget"; return nullptr; }
    static const std::map<std::string, TrailHistory> kNone;
    return &kNone;
  }
  const auto& authored = pass.authored ? *pass.authored : pass.document;
  // Any authored edit may reach a graph's sources, so it rebuilds (as replay_inputs_changed does).
  if (!replay.history || replay.document != authored.id() || replay.revision != authored.mutation_revision() ||
      !replay.frame || target < *replay.frame || !(replay.context == pass.geometry_context)) {
    replay.history = std::make_unique<GraphEvaluationCache>();
    replay.history->document = authored.id();  // keeps the first pass from resetting the replay marker
    replay.history->trail = std::make_shared<GraphTrailState>();
    replay.history->trail->replaying = true;
    replay.frame = first - 1;
    replay.warning.clear();
    replay.document = authored.id();
    replay.revision = authored.mutation_revision();
    replay.context = pass.geometry_context;
  }
  if (!replay.warning.empty()) { error = replay.warning; return nullptr; }
  // Stepping forward evaluates only the new frames; full historical results are never retained.
  for (double sample = *replay.frame + 1; sample <= target; ++sample) {
    if (pass.cancellation.stop_requested()) { error = "Trail history evaluation was cancelled."; return nullptr; }
    Document sampled = authored;
    apply_animation_samples(sampled, sample_animation_frame(authored, sample, true), authored.mutation_revision() + 1, {});
    (void)evaluate_node_graphs(sampled, sample, &authored, replay.history.get(), {}, pass.geometry_context, {},
        pass.images, pass.audio, -1, pass.cancellation, pass.outer, pass.data_tables);
    replay.frame = sample;
    if (history_bytes(replay.history->trail->generators) > kByteBudget) {
      clear();
      replay.warning = "Trail history exceeds the 32 MiB sample cache budget";
      error = replay.warning;
      return nullptr;
    }
  }
  return &replay.history->trail->generators;
}
}  // namespace

std::optional<GraphValue> evaluate_graph_trail(GraphPass& pass, const Context& ctx,
    const std::vector<GraphValue>& inputs, std::string& error, const GeometryEvaluationContext& context) {
  const auto& node = *ctx.node;
  const auto fail = [&](std::string message) -> std::optional<GraphValue> { error = std::move(message); return {}; };
  const auto geometry_count = graph_geometry_input_count(node);
  if (inputs.size() != graph_input_count(node) || inputs.empty()) return fail("Modifier settings are invalid.");
  const auto* input = std::get_if<GraphGeometryPtr>(&inputs.front());
  if (!input || !*input) return fail("Connect Geometry to the Geometry input.");
  std::vector<AnimationValue> values;
  for (std::size_t port = geometry_count; port < inputs.size(); ++port) std::visit([&](const auto& value) {
    if constexpr (std::is_constructible_v<AnimationValue, decltype(value)>) values.emplace_back(value);
  }, inputs[port]);
  const auto configured = configured_graph_modifier(node, values);
  if (!configured) return fail("Modifier settings have an incompatible type or value.");
  const auto* generate = configured->document.find_generate_modifier(configured->owner);
  if (!generate) return fail("Modifier settings are invalid.");
  for (const auto& member : (*input)->members)
    if (!member.path) return fail("Input geometry has an invalid path or transform.");
  const auto world = context.local_to_document;
  const auto inv = inverse(world);
  if (!inv) return fail("Trail transform cannot be inverted");
  if (!pass.cache.trail) pass.cache.trail = std::make_shared<GraphTrailState>();
  auto& state = *pass.cache.trail;
  const auto key = trail_key(ctx);
  const auto& owner = ctx.graph().owner;
  // Trail Fields stacks belong to document objects; graph Trails use their base settings.
  const TrailFieldSamplers fields;
  const std::map<std::string, TrailHistory>* generators = &state.generators;
  if (state.replaying) {
    const auto* board = pass.document.owning_artboard(owner);
    const double fps = board ? board->timeline.fps : pass.document.timeline().fps;
    advance_trail_history(state.generators[key], *generate, collect_points(**input, generate->trail.trace, world),
        pass.frame, fps, *inv, fields);
  } else if (generators = replay(pass, state, owner, error); !generators) {
    return {};
  }
  auto output = std::make_shared<GraphGeometry>();
  const auto found = generators->find(key);
  if (found == generators->end()) return GraphValue{GraphGeometryPtr{std::move(output)}};
  const auto& history = found->second;
  if (history.overflow) return fail("Trail exceeds the 4096-strand or 200000-sample budget");
  // A strand's source member (by prefix) lends it that contour's Curve-domain attributes.
  std::unordered_map<std::string, std::size_t> sources;
  for (std::size_t m = 0; m < (*input)->members.size(); ++m) sources.emplace(member_prefix((*input)->members[m], m), m);
  const auto count = static_cast<std::uint32_t>(history.strands.size());
  std::uint32_t index{};
  for (const auto& [identity, strand] : history.strands) {
    const auto member_index = index++;
    const auto curve = trail_strand_curve(*generate, strand, *inv, fields, member_index, count, context.quality);
    if (!curve) continue;
    auto path = transform_canonical_path(std::make_shared<const CanonicalPath>(curve->path), *inv);
    if (!path || path->elements.empty()) continue;
    GraphGeometry::Member member{std::move(path), AffineTransform{}, member_index, count, false};
    if (const auto source = sources.find(identity.substr(0, identity.find('/'))); source != sources.end())
      transfer_graph_attributes((*input)->members[source->second], member, false);
    output->members.push_back(std::move(member));
  }
  return GraphValue{GraphGeometryPtr{std::move(output)}};
}
}  // namespace vecto::core::graph_engine
