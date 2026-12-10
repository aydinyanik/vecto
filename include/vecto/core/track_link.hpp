#pragma once
// Link to Track (TRACK-001 P3b; docs/features/motion-tracking.md 4.6, 6.3-6.5): a Link Property
// graph tag (property_link.hpp, preset "link") whose Read stage is a Track Sample:
//
//   Track Sample (space, Hold) ─Position─[cage: ÷ Cage W/H]─[X / Y component]─┐
//                              ─Valid ──────────────────────────────────────── Track Link group ─→ Write
//   Read · Animated (the property's incoming value) ─[component]──────────────┘  (Strength, Offset)
//
// The group (an ordinary shared Node Group definition) selects Track + Offset on valid frames
// and the incoming value on ordinary loss, blended by Strength; in Add mode the incoming value is
// added. Offset and Strength are the group's ordinary graph-group inputs (animatable through the
// shared group-socket addresses); Hold and Solved Point are the Track Sample's Boolean inputs (Solved
// Point: the Track constraint's Use Solved Point, node_graph_tracking.hpp); the space is its mode. Linking or rewiring captures Offset at the current frame so the property does not jump.
// Envelope corner fields in Normalized mode keep their cage units: the track is mapped into the
// Envelope's current cage (its local rectangle Cage W × Cage H, as the corner handles draw it);
// that does not promise absolute corner placement when upstream bounds change. In Destinations
// mode (envelope_coordinates.hpp) the corner takes the track's local position directly, so it stays
// on the track whatever the cage does. The choice is made when the link is built.
#include "vecto/core/property_link.hpp"

#include <optional>
#include <string_view>
#include <vector>

namespace vecto::core {

// The property a track link may drive on `owner`: a Number, one Vec2D component, or a whole
// Vec2D socket (Position, a control's value, an Envelope corner, an FX position, ...).
[[nodiscard]] std::optional<GraphWriteProperty> track_link_target(const Document&, const Uuid& owner, std::string_view property);
[[nodiscard]] bool track_link_vector(const GraphWriteProperty& target) noexcept;
// The outputs a target accepts: Position for a Vec2D; Position X/Y, Valid and Quality for a Number.
[[nodiscard]] std::vector<TrackLinkOutput> track_link_outputs(const GraphWriteProperty& target);
[[nodiscard]] std::string_view track_link_output_label(TrackLinkOutput) noexcept;
// Defaults for a new link: a Y component reads Position Y, a Vec2D Position, else Position X.
// Transform Position reads Destination Parent; every other target Destination Local (object-space
// parameters; Envelope corners are then mapped into the cage).
[[nodiscard]] TrackLinkOutput track_link_default_output(const GraphWriteProperty&);
[[nodiscard]] TrackSampleSpace track_link_default_space(const GraphWriteProperty&);
// Whether the target is an Envelope corner (normalised cage units).
[[nodiscard]] bool track_link_cage(const Document&, const Uuid& owner, const GraphWriteProperty&);
// Whether the link's Track and Offset are in pixels: a Position output outside an Envelope cage.
[[nodiscard]] bool track_link_pixels(const Document&, const Uuid& owner, const PropertyLink&);

// Whether `tag` is a Link Property tag in the track form (it holds a Track Sample).
[[nodiscard]] bool track_link_tag(const NodeGraphTag&) noexcept;
// The shared group definitions the link form uses; adds the missing ones to `doc`.
[[nodiscard]] bool ensure_track_link_groups(Document&);
// A new track link on `owner` driving `property`, with no track yet (the property keeps its
// incoming value until a marker is picked). Adds the group definitions to `doc` when missing.
[[nodiscard]] std::optional<NodeGraphTag> make_track_link(Document&, const Uuid& owner, std::string_view property);
// Rebuilds `tag` for `link` (property_link.hpp build_property_link delegates here), keeping the
// Track Sample, group and Write identities and the group's Strength and Offset values.
[[nodiscard]] bool build_track_link(const Document&, const Uuid& owner, const PropertyLink&, NodeGraphTag&);
// Parses a track link (property_link delegates here); nullopt when it was rewired by hand.
[[nodiscard]] std::optional<PropertyLink> parse_track_link(const Document&, const Uuid& owner, const NodeGraphTag&);

// Animation addresses of a parsed link's Offset (X, or X and Y for a Vec2D), Strength and Hold.
[[nodiscard]] std::vector<AnimationPropertyAddress> track_link_offset_addresses(const Document&, const NodeGraphRef&, const PropertyLink&);
[[nodiscard]] std::optional<AnimationPropertyAddress> track_link_strength_address(const Document&, const NodeGraphRef&, const PropertyLink&);
[[nodiscard]] AnimationPropertyAddress track_link_hold_address(const NodeGraphRef&, const PropertyLink&);
// The Track Sample's Solved Point input (Boolean, Step).
[[nodiscard]] AnimationPropertyAddress track_link_solved_point_address(const NodeGraphRef&, const PropertyLink&);
// The group's Offset base value (X, Y; Y is 0 for a Number target).
[[nodiscard]] std::optional<Point> track_link_offset(const Document&, const NodeGraphTag&, const PropertyLink&);
// Writes the group's Offset base value into `tag`.
[[nodiscard]] bool set_track_link_offset(const Document&, NodeGraphTag&, const PropertyLink&, Point offset);

}  // namespace vecto::core
