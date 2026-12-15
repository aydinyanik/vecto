#pragma once
// Link Property (LINK-001, rigging Stage 10b drivers): an ordinary graph tag on the driven
// object. Read · Result (source) → [Vec2D component / to Number] → Curve Map (range,
// inversion, curve and clamp) → [Add to / Multiply with the property's incoming value] →
// Write (one property, or one Vec2D component). A whole-vector link maps the source's Vec2D
// through the same one Curve Map, so X and Y share one range and curve (different mappings
// are two component links), and adds a Vec2D Offset that keeps each axis in place on a pick.
// There is no second mapping engine.
#include "vecto/core/node_graph.hpp"
#include "vecto/core/node_graph_tracking.hpp"
#include "vecto/core/track_ref.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace vecto::core {

inline constexpr std::string_view kPropertyLinkPreset = "link";

// How the mapped source composes with the property's incoming value (the writer
// below this tag in the object's stack, or its animation).
enum class PropertyLinkMode : std::uint8_t { replace, add, multiply };
[[nodiscard]] std::string_view property_link_mode_name(PropertyLinkMode) noexcept;
// Link to Track (track_link.hpp): which Track Sample output drives the property.
enum class TrackLinkOutput : std::uint8_t { position, position_x, position_y, valid, quality };

struct PropertyLink final {
  // Written property, component ("transform.position.x") or whole Vec2D socket ("transform.position").
  std::string target;
  std::optional<Uuid> source;   // Picked after creation with the shared sampler.
  std::string source_property;  // Read property or component; empty until a source is picked.
  PropertyLinkMode mode{PropertyLinkMode::replace};
  // Stable node identities: keys on the Curve Map ranges and curve survive rewiring.
  // `offset` is the Vector2 node of a whole-vector link, empty for any other link.
  Uuid read, curve, write, offset;
  // Link to Track (track_link.hpp): set for a track link (an empty TrackRef until a marker is
  // picked). `read` is then its Track Sample, `mix` the Track Link group (Strength, Offset) and
  // `curve` stays empty; `source`/`source_property` are unused.
  std::optional<TrackRef> track;
  TrackLinkOutput output{TrackLinkOutput::position};
  TrackSampleSpace space{TrackSampleSpace::destination_parent};
  Uuid mix;
  // Link to Data Source (data_link.hpp): set for a data link. `read` is then its Data Table,
  // `choice` its Text to Choice (choice targets), `curve` its Curve Map when Remap is on.
  bool data{};
  Uuid choice;
  friend bool operator==(const PropertyLink&, const PropertyLink&) = default;
};

struct PropertyLinkSource final {
  std::string id, label;
};

// The property a link may drive on `owner`: a graph-writable socket (a whole Vec2D
// included) or one Vec2D component.
[[nodiscard]] std::optional<GraphWriteProperty> property_link_target(const Document&, const Uuid& owner,
                                                                     std::string_view property);
// Whether the target is numeric (mapped through the Curve Map and composable).
[[nodiscard]] bool property_link_numeric(const GraphWriteProperty& target) noexcept;
// Whether the target is a whole Vec2D socket.
[[nodiscard]] bool property_link_vector(const GraphWriteProperty& target) noexcept;
// The whole Vec2D socket holding a component ("transform.position.x" -> "transform.position").
[[nodiscard]] std::optional<GraphWriteProperty> property_link_whole_vector(const Document&, const Uuid& owner,
                                                                           std::string_view component);
// Source properties on `source` compatible with `target`: whole Vec2D sockets for a
// whole-vector target; Numbers, Vec2D components, Integers and Booleans for a numeric
// target; the same value type otherwise. The target itself is excluded when the source
// is the driven object.
[[nodiscard]] std::vector<PropertyLinkSource> property_link_sources(const Document&, const Uuid& owner,
    const GraphWriteProperty& target, const Uuid& source);
// The preferred source property: a control's Value (X), a custom property, the same
// property, then the first compatible one.
[[nodiscard]] std::string property_link_default_source(const Document&, const Uuid& owner,
                                                       const GraphWriteProperty& target, const Uuid& source);
// The input range a source naturally spans (control/custom/Boolean ranges, else its socket range).
[[nodiscard]] std::pair<double, double> property_link_source_range(const Document&, const Uuid& source,
                                                                   std::string_view property);
// One written number of a link. `second` picks the Y component of a whole-vector link.
struct PropertyLinkChannel final {
  std::string property;
  bool second{};
};
// One channel for a plain link, one per axis for a whole-vector link.
[[nodiscard]] std::vector<PropertyLinkChannel> property_link_channels(const Document&, const Uuid& owner,
                                                                      const PropertyLink&);
// Parses a link tag; nullopt when it is not a link or its graph was rewired by hand.
[[nodiscard]] std::optional<PropertyLink> property_link(const Document&, const Uuid& owner, const NodeGraphTag&);
// A new link tag on `owner` driving `property` with no source yet (the property keeps
// its incoming value until a source is picked).
[[nodiscard]] std::optional<NodeGraphTag> make_property_link(const Document&, const Uuid& owner,
                                                             std::string_view property);
// Rebuilds the nodes of `tag` for `link`, keeping the Read, Curve Map and Write nodes
// (and the Curve Map's curve). A changed source or source property resets both ranges
// to the identity over the source's natural range (both axes' for a whole-vector link).
[[nodiscard]] bool build_property_link(const Document&, const Uuid& owner, const PropertyLink&, NodeGraphTag& tag);

}  // namespace vecto::core
