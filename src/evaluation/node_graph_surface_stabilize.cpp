// Surface Stabilize graph node (TRACK-002; docs/features/motion-tracking.md 6.3, 7): the corners a
// Corner Pin on the footage takes in Destinations mode so the node's surface holds still in
// perspective (tracking_perspective_stabilization.hpp). Its owner is the footage the surface is
// tracked on, so the corners are in the owner's (the footage's) local space.
#include "node_graph_pass.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/motion_tracking.hpp"
#include "vecto/core/node_graph_tracking.hpp"
#include "vecto/core/tracking_perspective_stabilization.hpp"

#include <algorithm>
#include <cmath>

namespace vecto::core::graph_engine {
std::optional<GraphValue> evaluate_surface_stabilize(GraphPass& pass, const Context& ctx, std::string_view socket) {
  const auto& node = *ctx.node;
  std::optional<GraphValue> value;
  std::string error;
  PerspectiveStabilizeSettings settings;
  const auto boolean = [&](std::size_t port, bool& out) {
    const auto v = pass_input(pass, ctx, port);
    if (const auto* b = v ? std::get_if<bool>(&*v) : nullptr) out = *b;
    else if (error.empty()) error = "Surface Stabilize's Hold, Smooth and Auto Scale require Boolean values.";
  };
  const auto number = [&](std::size_t port) -> double {
    const auto v = pass_input(pass, ctx, port);
    const auto* n = v ? std::get_if<double>(&*v) : nullptr;
    if (n && std::isfinite(*n)) return *n;
    if (error.empty()) error = "Surface Stabilize's Smoothing and Reference Frame require finite numbers.";
    return 0;
  };
  boolean(0, settings.hold);
  boolean(1, settings.smooth);
  boolean(2, settings.auto_scale);
  settings.smoothing = std::llround(std::max(0.0, number(3)));
  settings.reference_frame = number(4);
  const auto ref = graph_track_of(node);
  const auto& owner = ctx.graph().owner;
  if (error.empty()) {
    if (!ref) error = "Pick a surface track";
    else if (ref->tracker.empty() || ref->track.empty()) {
      // Pending (no surface picked yet): the pin keeps its incoming values.
      if (socket == kTrackSampleValid) value = false;
      else if (socket == kSurfaceStabilizeAutoScale) value = 1.0;
      else value = Point{};
    } else if (!pass.document.motion_tracking.find(ref->tracker))
      error = "The Motion Tracker was deleted: pick another surface";
    else if (pass.document.motion_tracking.footage(ref->tracker) != owner)
      error = "Surface Stabilize belongs on the footage its surface is tracked on";
  }
  if (error.empty() && !value) {
    if (!pass.tracks)
      pass.tracks.emplace(pass.document, pass.frame, pass.authored, pass.geometry_context.quality == EvaluationQuality::final,
                          pass.outer ? pass.outer->shutter_center : std::nullopt);
    auto found = pass.stabilizations.find(ctx.index());
    if (found == pass.stabilizations.end())
      found = pass.stabilizations.emplace(ctx.index(), perspective_stabilization(pass.tracks->lookup(), ref->tracker, ref->track, settings)).first;
    const auto& result = found->second;
    const auto corner = std::ranges::find(kSurfaceSampleCorners, socket);
    if (!result.problem.empty()) error = result.problem;
    else if (socket == kTrackSampleValid) value = result.valid;
    else if (socket == kSurfaceStabilizeAutoScale) value = result.auto_scale;
    else if (corner != kSurfaceSampleCorners.end()) value = result.corners[std::size_t(corner - kSurfaceSampleCorners.begin())];
    else error = "Surface Stabilize output socket is unavailable.";
  }
  if (!error.empty()) pass_diagnose(pass, ctx, error);
  ++pass.result.operations;
  return value;
}
}  // namespace vecto::core::graph_engine
