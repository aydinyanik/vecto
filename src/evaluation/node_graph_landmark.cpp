// Landmark Sample graph node (TRACK-003 T3b; motion-tracking.md 6.3, 6.5; node_graph_landmark.hpp).
#include "vecto/core/node_graph_landmark.hpp"
#include "node_graph_pass.hpp"
#include "vecto/core/camera_scene.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/motion_tracking.hpp"
#include "vecto/core/node_graph.hpp"
#include "vecto/core/node_graph_tracking.hpp"
#include "vecto/core/spatial.hpp"
#include <cmath>
#include "vecto/core/property_graph_node_kind.hpp"

namespace vecto::core {
bool graph_is_landmark_sample(PropertyGraphNodeKind kind) noexcept { return graph_node_family(kind) == PropertyGraphNodeKind::landmark_sample; }

std::vector<GraphWriteProperty> graph_landmark_sample_outputs() {
  using T = AnimationValueType;
  constexpr double limit = 1e9;
  return {{std::string(kLandmarkSamplePosition[0]), "Position X", -limit, limit, T::number, {}, "Landmark"},
          {std::string(kLandmarkSamplePosition[1]), "Position Y", -limit, limit, T::number, {}, "Landmark"},
          {std::string(kLandmarkSamplePosition[2]), "Position Z", -limit, limit, T::number, {}, "Landmark"},
          {std::string(kLandmarkSampleValid), "Valid", 0, 1, T::boolean, {}, "Landmark"}};
}

namespace graph_engine {
namespace {
struct LandmarkOutput final { ScenePoint position{}; bool valid{}; };
std::pair<std::optional<LandmarkOutput>, std::string> compute(GraphPass& pass, const Context& ctx) {
  const auto& node = *ctx.node;
  const auto& doc = pass.document;
  const auto& owner = ctx.graph().owner;
  const bool parent_space = node.kind == PropertyGraphNodeKind::landmark_sample;
  // The ordinary-loss payload: the owner's incoming position where the Position lives, else 0.
  LandmarkOutput incoming;
  if (const auto* t = doc.transform_of(owner); t && parent_space) incoming.position = {t->position.x, t->position.y, t->spatial.position_z};
  const auto ref = graph_track_of(node);
  // Pending (no track picked yet): the ordinary-loss payload, so a wired Position keeps the incoming value (review m14).
  if (!ref || ref->tracker.empty() || ref->track.empty()) return {incoming, {}};
  std::string error;
  const auto tracker_id = resolve_graph_reference(doc, owner, node.reference, &error);
  if (!tracker_id) return {std::nullopt, error.empty() ? "The Landmark Sample's Motion Tracker was deleted" : error};
  const auto* tracker = doc.motion_tracking.find(*tracker_id);
  if (!tracker) return {std::nullopt, "The Landmark Sample reads a Motion Tracker; this object is none"};
  if (!tracker->points.find(ref->track)) return {std::nullopt, "Track deleted: pick another track"};
  const auto distance = pass_input(pass, ctx, 0);
  const auto* metres = distance ? std::get_if<double>(&*distance) : nullptr;
  if (!metres || !std::isfinite(*metres)) return {std::nullopt, "Distance requires a Number value."};
  if (!tracker->solve || !scene_unusable_reason(tracker->solve.get(), false).empty()) return {incoming, {}};
  const auto point = scene_landmark(*tracker->solve, camera_scene_frame(*tracker->solve, tracker->scene), ref->track, *metres);
  if (!point) return {incoming, {}};
  if (!parent_space) return {LandmarkOutput{*point, true}, {}};
  // Destination Parent: the owner's parents' 3-D placement (with this pass's transform writes).
  const auto above = doc.parent_of(owner);
  if (!above || doc.find_artboard(*above)) return {LandmarkOutput{*point, true}, {}};
  std::vector<Uuid> chain;
  for (std::optional<Uuid> at = above; at && chain.size() < 4096; at = doc.parent_of(*at)) chain.push_back(*at);
  const auto* placement = pass_track_placement(pass, chain, error);
  if (!error.empty()) return {std::nullopt, error};
  const auto parent = spatial_world(placement ? *placement : doc, *above);
  const auto inverse_parent = parent ? inverse(*parent) : std::nullopt;
  if (!inverse_parent) return {std::nullopt, "The graph owner's parent placement is singular"};
  const auto local = inverse_parent->map({(*point)[0], (*point)[1], (*point)[2]});
  return {LandmarkOutput{{local.x, local.y, local.z}, true}, {}};
}
} // namespace

std::optional<GraphValue> evaluate_landmark_sample(GraphPass& pass, const Context& ctx, std::string_view socket) {
  auto at = pass.landmarks.find(ctx.index());
  if (at == pass.landmarks.end()) {
    auto [output, problem] = compute(pass, ctx);
    at = pass.landmarks.emplace(ctx.index(), std::pair{output ? std::optional{std::pair{output->position, output->valid}} : std::nullopt,
                                                       std::move(problem)}).first;
    ++pass.result.operations;
  }
  const auto& [output, problem] = at->second;
  if (!problem.empty() || !output) { pass_diagnose(pass, ctx, problem.empty() ? "Landmark Sample is unavailable." : problem); return std::nullopt; }
  if (socket == kLandmarkSampleValid) return GraphValue{output->second};
  for (std::size_t i = 0; i < 3; ++i)
    if (socket == kLandmarkSamplePosition[i]) return GraphValue{output->first[i]};
  pass_diagnose(pass, ctx, "Landmark Sample output socket is unavailable.");
  return std::nullopt;
}
} // namespace graph_engine
} // namespace vecto::core
