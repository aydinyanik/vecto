#pragma once
// Perspective stabilization graph (TRACK-002; docs/features/motion-tracking.md 7): an ordinary graph
// tag on the footage that drives a Corner Pin of the footage in Destinations mode:
//
//   Surface Stabilize (surface; Hold, Smooth, Auto Scale, Smoothing, Reference Frame) ─Corners/Valid─┐
//   Read Property · Animated (the pin's incoming mode and corners) ─────────────────────────────────┤
//   String "destinations" ──────────────────────────────────────────────── Select (Valid, ...) x5 ──┴→ Write
//
// The Write publishes Coordinate Mode = Destinations and the corners where the plate goes so the
// surface holds still (tracking_perspective_stabilization.hpp); one coupled group with the mode. The
// pin's own Strength blends the correction (an ordinary animatable FX field). The settings are the
// node's ordinary inputs, animatable through the graph-parameter path (Booleans Step).
#include "vecto/core/animation.hpp"
#include "vecto/core/document_primitives.hpp"
#include "vecto/core/track_ref.hpp"

#include <array>
#include <optional>
#include <utility>
#include <vector>

namespace vecto::core {
class Document;

// The node's input ports (graph_input_label "Surface Stabilize").
enum class SurfaceStabilizePort : std::size_t { hold = 0, smooth = 1, auto_scale = 2, smoothing = 3, reference = 4 };

struct SurfaceStabilize final {
  Uuid effect;  // the footage's Corner Pin
  Uuid node;    // the Surface Stabilize node
  TrackRef surface;
};
// A new tag on footage `owner` for its Corner Pin `effect` holding `surface` still, Reference Frame
// `reference` (a source frame number); none when the effect or the surface is missing.
[[nodiscard]] std::optional<NodeGraphTag> make_surface_stabilize(const Document&, const Uuid& owner, const Uuid& effect,
                                                                 const TrackRef& surface, double reference);
[[nodiscard]] std::optional<SurfaceStabilize> parse_surface_stabilize(const NodeGraphTag&);
[[nodiscard]] std::vector<std::pair<NodeGraphRef, SurfaceStabilize>> surface_stabilizes(const Document&, const Uuid& owner);
// A setting of the node as a graph-parameter address on `owner` (the Booleans' or the Numbers' port).
[[nodiscard]] AnimationPropertyAddress surface_stabilize_address(const Uuid& owner, const Uuid& tag, const Uuid& node,
                                                                 SurfaceStabilizePort port);
}  // namespace vecto::core
