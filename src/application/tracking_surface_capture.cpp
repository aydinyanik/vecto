#include "tracking_surface_capture.hpp"

#include "vecto/core/animation.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/motion_tracking.hpp"
#include "vecto/core/node_graph.hpp"
#include "vecto/core/node_graph_tracking.hpp"
#include "vecto/core/track_constraint.hpp"

#include <variant>

namespace vecto::core {
namespace {
const GraphValue* evaluated(const GraphEvaluation& graphs, const NodeGraphRef& ref, const Uuid& node, std::string_view socket) {
  for (const auto& item : graphs.order)
    if (item.graph.owner == ref.owner && item.graph.tag == ref.tag && item.node == node && item.socket == socket && item.value)
      return &*item.value;
  return nullptr;
}
}  // namespace

bool tracking_carries(const Document& doc, const Uuid& tracker, const Uuid& object) {
  if (object == tracker) return true;
  for (auto at = std::optional{doc.motion_tracking.footage(tracker)}; at && !at->empty(); at = doc.parent_of(*at))
    if (*at == object) return true;
  return false;
}

std::optional<std::vector<SurfaceCaptured>> capture_surface_samples(
    const Document& candidate, double frame, const std::vector<std::pair<NodeGraphRef, Uuid>>& samples, const TrackRef& surface,
    std::string& error) {
  const auto* tracker = candidate.motion_tracking.find(surface.tracker);
  const auto* track = tracker ? tracker->points.find(surface.track) : nullptr;
  if (!track) { error = "Pick a surface track"; return std::nullopt; }
  auto sampled = candidate;
  apply_animation_samples(sampled, sample_animation_frame(candidate, frame), candidate.mutation_revision(), {});
  // Every output, the lens sockets too whether wired or not: placements are captured in the lens's
  // ideal domain exactly as the sample maps them back.
  std::vector<GraphNodeRef> inspected;  // a query node's request inspects every output
  for (const auto& [ref, sample] : samples) inspected.push_back({ref, sample, {}});
  const auto graphs = evaluate_node_graphs(sampled, frame, &candidate, nullptr, inspected);
  std::vector<SurfaceCaptured> captured;
  for (const auto& [ref, sample] : samples) {
    const auto* valid = evaluated(graphs, ref, sample, kTrackSampleValid);
    if (!valid || !std::holds_alternative<bool>(*valid) || !std::get<bool>(*valid)) {
      // A tracked frame whose corners miss the conversion domain is not a lost frame.
      TrackConstraintLookup lookup(sampled, frame, &candidate);
      ConstraintTarget target;
      target.object = surface.tracker;
      target.track = ConstraintTrackRef{surface.track, {}};
      error = lookup.sample(target, false).valid
          ? "The surface lies too far out in the artwork's local space (beyond ±1 000 000 units): "
            "reset the artwork's scale or group it at a normal scale, then try again"
          : "\"" + track->name + "\" has no tracked sample on this frame: go to a tracked frame and try again";
      return std::nullopt;
    }
    SurfaceCaptured entry;
    for (std::size_t c = 0; c < 4; ++c) {
      const auto* corner = evaluated(graphs, ref, sample, kSurfaceSampleCorners[c]);
      if (!corner || !std::holds_alternative<Point>(*corner)) { error = "The surface cannot be converted into the artwork's space"; return std::nullopt; }
      entry.quad[c] = std::get<Point>(*corner);
    }
    const auto number = [&](std::string_view socket) {
      const auto* value = evaluated(graphs, ref, sample, socket);
      return value && std::holds_alternative<double>(*value) ? std::get<double>(*value) : 0.;
    };
    if (const auto* center = evaluated(graphs, ref, sample, kSurfaceSampleLensCenter); center && std::holds_alternative<Point>(*center)) {
      entry.lens = {true, number(kSurfaceSampleLensFocal), std::get<Point>(*center), number(kSurfaceSampleLensK1), number(kSurfaceSampleLensK2),
                    number(kSurfaceSampleLensAspect), number(kSurfaceSampleLensSkew)};
      const auto* model = evaluated(graphs, ref, sample, kSurfaceSampleLensModel);
      if (const auto kind = model && std::holds_alternative<std::string>(*model) ? lens_model_of_id(std::get<std::string>(*model)) : std::nullopt)
        entry.lens.model = *kind;
      entry.lens.k3 = number(kSurfaceSampleLensK3); entry.lens.p1 = number(kSurfaceSampleLensP1); entry.lens.p2 = number(kSurfaceSampleLensP2);
      if (!(entry.lens.focal > 0) || !(entry.lens.aspect > 0)) entry.lens = {};
    }
    captured.push_back(entry);
  }
  return captured;
}
}  // namespace vecto::core
