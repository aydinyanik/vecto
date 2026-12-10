#pragma once
#include "vecto/core/node_presets.hpp"
#include <span>

namespace vecto::core {
// How a preset's attached graph is wired around its shared group definition.
enum class NodePresetWiring : std::uint8_t {
  plain,    // Read -> group -> Write.
  time,     // Group Time -> Read Property · At Time; blended outside the group.
  curve,    // Read -> own Curve Map -> group Mapped.
  field,    // Own Sample Field (picked Field) at the object's position -> group Weight.
  surface,  // Own downward Raycast onto the picked object -> group Hit/Hit Position.
  counter,  // Group Text -> Write Text Content.
  timecode, // Own Clip Timing -> group -> Write Text Content and Fill Opacity.
  roll,     // Own Roll on Surface (picked ground) -> group -> Write Position and Rotation.
};
// Which property a preset can be applied to.
enum class NodePresetTarget : std::uint8_t { numeric, position, text };
struct NodePresetSpec final {
  NodePreset preset;
  NodePresetWiring wiring{};
  NodePresetTarget target{};
};
[[nodiscard]] std::span<const NodePresetSpec> node_preset_specs() noexcept;
[[nodiscard]] const NodePresetSpec* find_node_preset_spec(std::string_view id) noexcept;
// Shared definition identity per preset, value type and interface version.
[[nodiscard]] std::string node_preset_definition_id(std::string_view preset, bool vector);
[[nodiscard]] std::optional<NodeGraphTag> build_node_preset(std::string_view preset, bool vector);
// The Link to Track group (track_link.hpp; not a Node FX preset): Value (incoming), Strength,
// Track, Valid, Offset and Add; on valid frames Track + Offset replaces the incoming value (Add:
// is added to it). Its definition id is node_preset_definition_id("track_link", vector).
[[nodiscard]] NodeGraphTag build_track_link_group(bool vector);
} // namespace vecto::core
