#pragma once
// Pin to Surface (TRACK-002; docs/features/motion-tracking.md 4.8, 6.3, 6.6, 8.1): an ordinary
// graph tag on the artwork that drives one of its Corner Pins in Destinations mode:
//
//   Vector2 (placement UV) x4 ─→ Surface Sample · Destination Local (surface, Hold) ─Corners/Valid─┐
//   Read Property · Animated (the pin's incoming mode and corners) ────────────────────────────────┤
//   String "destinations" ─────────────────────────────────────────────── Select (Valid, ...) x5 ──┴→ Write
//
// On valid frames the Write publishes Coordinate Mode = Destinations and the four corners (the
// placements mapped through the frame's surface homography, in the artwork's local space). The
// Surface Sample's Hold is on by default, so a lost frame keeps the nearest valid corners; with
// Hold off an ordinary loss makes the five Selects pass the complete incoming tuple. Mode and corners are one
// coupled group (node_graph_coupled_writes.hpp): a genuine failure publishes none of them.
// The placements are surface UV (the unit square is the surface's corner quad): Pin to Surface
// captures them so the artwork does not move on the pin frame; Snap to Surface resets them to the
// unit corners. They are ordinary Vector2 inputs, animatable through the graph-parameter path.
#include "vecto/core/animation.hpp"
#include "vecto/core/document_primitives.hpp"
#include "vecto/core/node_graph_tracking.hpp"
#include "vecto/core/track_ref.hpp"
#include "vecto/core/tracking_lens.hpp"

#include <array>
#include <optional>
#include <string>
#include <vector>

namespace vecto::core {
class Document;

// The Envelope form (Pin to Surface · Envelope, spec 8.2): the same graph on an Envelope, its Write
// publishing the Envelope's Coordinate Mode = Destinations and its four corners (the placements
// mapped through the frame's surface homography into the Envelope's own, cage, space); the corners
// match the surface, the interior stays Envelope's bilinear map.
struct SurfacePin final {
  Uuid effect;    // the driven Corner Pin (empty for an Envelope pin)
  Uuid sample;    // the Surface Sample node
  std::array<Uuid, 4> placements{};  // Vector2 nodes, TL..BL
  TrackRef surface;
  bool envelope{};  // drives the owner's Envelope corners instead of a Corner Pin
};
// The pin a graph tag holds (recognised by structure: one Surface Sample feeding one Write of a
// Corner Pin's corners), or none for any other graph.
[[nodiscard]] std::optional<SurfacePin> parse_surface_pin(const NodeGraphTag&);
// A new pin tag on `owner` for Corner Pin `effect` (an effect of the owner's own style) reading
// `surface` with placements `uv` in `space`: Destination Local for a drawable's pin (owner-local
// coordinates), Artboard for a group's pin (it filters the group's paint scope, which works in
// artboard coordinates); none when the effect or the surface is missing.
[[nodiscard]] std::optional<NodeGraphTag> make_surface_pin(const Document&, const Uuid& owner, const Uuid& effect,
                                                           const TrackRef& surface, const std::array<Point, 4>& uv,
                                                           TrackSampleSpace space = TrackSampleSpace::destination_local);
// A new Envelope pin tag on Envelope `owner` reading `surface` with placements `uv` (Destination
// Local: the Envelope's own space, its cage domain); none when the owner is not an Envelope.
[[nodiscard]] std::optional<NodeGraphTag> make_surface_pin_envelope(const Document&, const Uuid& owner, const TrackRef& surface,
                                                                    const std::array<Point, 4>& uv);
// The Envelope properties an Envelope pin writes: the four corner sockets, then the Coordinate Mode.
[[nodiscard]] std::array<std::string, 5> surface_pin_envelope_properties();
// The pins on `owner` (attached graph tags, in stack order).
[[nodiscard]] std::vector<std::pair<NodeGraphRef, SurfacePin>> surface_pins(const Document&, const Uuid& owner);
// The eight placement components (TL u, TL v, ..., BL v) as graph-parameter addresses on `owner`.
[[nodiscard]] std::vector<AnimationPropertyAddress> surface_pin_placement_addresses(const Uuid& owner, const Uuid& tag,
                                                                                  const SurfacePin&);
// The pin's Hold (its Surface Sample's Boolean input) as a graph-parameter address on `owner`.
[[nodiscard]] AnimationPropertyAddress surface_pin_hold_address(const Uuid& owner, const Uuid& tag, const SurfacePin&);
// The placements a pin's Vector2 nodes hold (base values).
[[nodiscard]] std::optional<std::array<Point, 4>> surface_pin_placements(const NodeGraphTag&, const SurfacePin&);
// The placement (surface UV) that puts a pinned corner at `point` on this frame: from the pin's
// placements `uv` and the corners they map to now (`placed`, the evaluated Corner Pin
// destinations, in `point`'s space), through the inverse of the frame's surface homography. None
// when either quad is degenerate or `point` lies beyond the surface's horizon.
// `lens`: the pin's own lens (corner_pin_lens of the evaluated pin; none by default).
[[nodiscard]] std::optional<Point> surface_pin_placement_for(const std::array<Point, 4>& uv, const std::array<Point, 4>& placed,
                                                             Point point, const TrackingLens& lens = {}) noexcept;
// The Corner Pin property ids a pin writes, "effect.<id>.corner_pin.top_left" .. "...coordinate_mode",
// then the lens ("...lens_center", "...lens_focal", "...lens_k1", "...lens_k2", "...lens_aspect", "...lens_skew",
// "...lens_model", "...lens_k3", "...lens_p1", "...lens_p2"; the whole shared lens model, TRACK-004).
[[nodiscard]] std::array<std::string, 15> surface_pin_properties(const Uuid& effect);
}  // namespace vecto::core
