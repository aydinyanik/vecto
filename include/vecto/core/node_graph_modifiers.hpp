#pragma once
#include "vecto/core/node_graph_native.hpp"

namespace vecto::core {
// The Modifier node family: every native Generate modifier and deformer kind,
// discovered from the native kind enums, factories, inspector eligibility and the
// shared authored-property registry. Native type ids are
// "modifier.generate.<kind name>" and "modifier.deformer.<kind name>".
[[nodiscard]] std::span<const NativeGraphNodeType> graph_modifier_types();
// The graph's one Transform node is the native Transform modifier.
inline constexpr std::string_view kGraphTransform = "modifier.generate.transform";
inline constexpr std::string_view kGraphTransformPositionX = "transform_modifier.position_x";
inline constexpr std::string_view kGraphTransformPositionY = "transform_modifier.position_y";
inline constexpr std::string_view kGraphTransformRotation = "transform_modifier.rotation";
inline constexpr std::string_view kGraphTransformScaleX = "transform_modifier.scale_x";
inline constexpr std::string_view kGraphTransformScaleY = "transform_modifier.scale_y";
inline constexpr std::string_view kGraphTransformUniformScale = "transform_modifier.uniform_scale";
inline constexpr std::string_view kGraphTransformPivotMode = "transform_modifier.pivot_mode";
inline constexpr std::string_view kGraphTransformPivotX = "transform_modifier.pivot_x";
inline constexpr std::string_view kGraphTransformPivotY = "transform_modifier.pivot_y";
// Graph-only Halftone setting: the Number (0-1 tone) or Color attribute of the
// incoming geometry that replaces the hierarchy's rendered-colour sampling.
inline constexpr std::string_view kGraphHalftoneToneAttribute = "halftone.tone_attribute";
[[nodiscard]] const NativeGraphNodeType* graph_modifier_type(std::string_view);
[[nodiscard]] bool configure_graph_modifier(PropertyGraphNode&, std::string_view type);
[[nodiscard]] bool valid_graph_modifier(const PropertyGraphNode&);
[[nodiscard]] std::vector<bool> graph_modifier_visible_properties(const PropertyGraphNode&);
[[nodiscard]] bool valid_graph_modifier_value(const PropertyGraphNode&, std::string_view, const AnimationValue&);
// The node's native Generate modifier or deformer set to its settings, in a
// private document; empty when the type is unknown or a setting is invalid.
[[nodiscard]] std::optional<GraphNativeSource> configured_graph_modifier(const PropertyGraphNode&,
    const std::vector<AnimationValue>& settings);
class GraphDeformerFields;
[[nodiscard]] std::optional<GraphValue> evaluate_graph_modifier(const PropertyGraphNode&,
    const std::vector<GraphValue>& inputs, std::string& error, double time_seconds,
    const GeometryEvaluationContext& context, GraphDeformerFields* fields = nullptr);

// Geometry sockets a native kind reads instead of a hierarchy child or object
// reference, declared as data. Port 0 relabels the main Geometry socket (a kind
// that has no children, like Maze Solution); port n > 0 is socket "geometry.<n>"
// after it. Sockets are graph-owner-local; an unconnected one evaluates like the
// hierarchy modifier without that child or reference.
enum class GraphModifierInputRole : std::uint8_t {
  guide_curve, rail_curve, fit_curve, cutters, maze, custom_shape, target_curve, morph_stop
};
struct GraphModifierInput {
  std::string_view type;
  std::size_t port;
  std::string_view label;
  GraphModifierInputRole role;
};
[[nodiscard]] std::vector<GraphModifierInput> graph_modifier_inputs(std::string_view type);
// Image Trace's port 0 is its Image input (procedural-materials.md 4.3): an image of the graph's
// image part wired into it is traced back into geometry in place of the referenced Image object.
[[nodiscard]] bool graph_modifier_image_input(const PropertyGraphNode&, std::size_t port) noexcept;
[[nodiscard]] std::string graph_modifier_input_label(const PropertyGraphNode&, std::size_t port);

// Native kinds that read a document object instead of a hierarchy child, declared
// as data. The node keeps it in its object reference (owner-relative path or
// absolute id); it is topology, never an animated value. A missing or wrong-type
// target is an evaluation error, like any other graph reference.
enum class GraphModifierReferenceRole : std::uint8_t { image, rig_binding };
struct GraphModifierReference {
  std::string_view type;
  std::string_view label;
  GraphModifierReferenceRole role;
};
[[nodiscard]] const GraphModifierReference* graph_modifier_reference(std::string_view type) noexcept;
[[nodiscard]] const GraphModifierReference* graph_modifier_reference(const PropertyGraphNode&) noexcept;

// Native kinds the Modifier family does not offer, and why. Exclusions are data:
// a kind served by a dedicated node names it; any other entry states the missing
// capability and the minimum addition it needs.
struct GraphModifierExclusion {
  std::string_view type;
  std::string_view dedicated_node;
  std::string_view reason;
  std::string_view minimum_addition;
};
[[nodiscard]] std::span<const GraphModifierExclusion> graph_modifier_exclusions() noexcept;
// Native settings a graph cannot drive faithfully (cross-frame history, document
// references); the node omits them and evaluates their neutral default.
struct GraphModifierPropertyExclusion {
  std::string_view property;
  std::string_view reason;
};
[[nodiscard]] std::span<const GraphModifierPropertyExclusion> graph_modifier_property_exclusions() noexcept;
}
