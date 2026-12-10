#pragma once
#include "vecto/core/node_graph_native.hpp"

namespace vecto::core {
// Native Effector kinds as Effector List item types, discovered from the kind
// enum, the native factory, inspector eligibility and the shared
// authored-property registry. Type ids are "effector.<kind name>". Target and
// Spline Effectors lead with their object reference (a Uuid text, or empty).
[[nodiscard]] std::span<const NativeGraphNodeType> graph_effector_types();
[[nodiscard]] const NativeGraphNodeType* graph_effector_type(std::string_view);
[[nodiscard]] bool valid_graph_effector_settings(std::string_view type, std::span<const AnimationValue>);
[[nodiscard]] std::vector<bool> graph_effector_visible_settings(std::string_view type, std::span<const AnimationValue>);
// The native Effector set to the settings (references excluded) in a private
// document; empty when the type is unknown or a setting is invalid.
[[nodiscard]] std::optional<GraphNativeSource> configured_graph_effector(std::string_view type,
    std::span<const AnimationValue>);

// Native Effector kinds the family does not offer, and why.
struct GraphEffectorExclusion {
  std::string_view type;
  std::string_view reason;
  std::string_view minimum_addition;
};
[[nodiscard]] std::span<const GraphEffectorExclusion> graph_effector_exclusions() noexcept;
}
