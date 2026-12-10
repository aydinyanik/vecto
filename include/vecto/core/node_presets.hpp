#pragma once
#include "vecto/core/node_graph.hpp"
#include <span>

namespace vecto::core {
// Built-in Node FX presets. Applying one attaches an ordinary graph tag
// (Object Properties Read · Animated -> preset group -> Write) to the owner.
struct NodePreset final {
  std::string_view id, category, name;
};
[[nodiscard]] std::span<const NodePreset> node_presets() noexcept;
[[nodiscard]] const NodePreset* find_node_preset(std::string_view id) noexcept;
// The writable graph property (Number or Vec2D) addressed by an inspector
// component address such as "transform.position.x".
[[nodiscard]] std::optional<GraphWriteProperty> node_preset_target(const Document&, const Uuid& owner, std::string_view property);
[[nodiscard]] bool node_preset_supports(const Document&, const Uuid& owner, std::string_view property, std::string_view preset);
// Appends the preset graph tag to the owner's stack; reuses the shared definition.
// With `component_only`, a Vec2D preset affects just the addressed component
// (the other component's Amount starts at zero and stays editable).
[[nodiscard]] std::optional<NodeGraphRef> apply_node_preset(Document&, const Uuid& owner, std::string_view property,
                                                           std::string_view preset, bool component_only = false);
// Whether a Vec2D preset may affect just one component (not Roll on Surface).
[[nodiscard]] bool node_preset_allows_component(std::string_view preset);
// Component labels ("X"/"Y") of a Vec2D preset target; empty for a Number target.
[[nodiscard]] std::vector<std::pair<std::string, std::string>> node_preset_components(const GraphWriteProperty&);
// Graph tags on `owner` (in stack order, instances resolved) that write a
// component overlapping `property`.
[[nodiscard]] std::vector<NodeGraphRef> graphs_writing_property(const Document&, const Uuid& owner, std::string_view property);
} // namespace vecto::core
