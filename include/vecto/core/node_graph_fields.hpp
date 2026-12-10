#pragma once
#include "vecto/core/node_graph_native.hpp"
#include "vecto/core/graph_field.hpp"

namespace vecto::core {
[[nodiscard]] bool graph_field_reference_parameter(const Document&, const Uuid&, std::string_view);
[[nodiscard]] bool valid_graph_field_reference(const Document&, std::string_view, const AnimationValue&);
[[nodiscard]] std::span<const NativeGraphNodeType> graph_field_types();
[[nodiscard]] const NativeGraphNodeType* graph_field_type(std::string_view);
[[nodiscard]] bool configure_graph_field(PropertyGraphNode&, std::string_view);
[[nodiscard]] bool valid_graph_field(const PropertyGraphNode&);
[[nodiscard]] bool valid_graph_field_profile(std::string_view, const std::vector<SplineProfilePoint>&);
[[nodiscard]] bool valid_graph_field_value(const PropertyGraphNode&, std::string_view, const AnimationValue&);
[[nodiscard]] std::vector<bool> graph_field_visible_properties(const PropertyGraphNode&);
// The Field Type a Field node constructs (its Type setting).
[[nodiscard]] FieldKind graph_field_node_kind(const PropertyGraphNode&);
// Whether a Field of `kind` reads its response curve `profile` (kGraphFieldProfiles order:
// Remap, Along Path, Envelope, Response, Noise). The node keeps every curve; this decides
// which it offers.
[[nodiscard]] bool graph_field_profile_used(FieldKind kind, std::size_t profile);
// Whether a Field of `kind` takes anything from a wired Field data input: data the node cannot
// author (painted values, Selection Set rows, audio and beats, source lists, Time's
// per-parameter inputs) or a resource an empty reference inherits.
[[nodiscard]] bool graph_field_reads_data(FieldKind kind);
[[nodiscard]] GraphFieldPtr evaluate_graph_field(std::shared_ptr<Document>& workspace, const Document&, const Uuid& owner,
    const PropertyGraphNode&, std::span<const GraphValue>, std::string& error);
// The evaluation's private construction document, shared by Field and Effector
// nodes so constructed Effectors can layer constructed Fields.
[[nodiscard]] Document& graph_construction_workspace(std::shared_ptr<Document>& workspace, const Document&);
// Sets a Field constructor's settings on `field` in `document`; `references`
// also resolves image, path and point references. False when a value is invalid.
[[nodiscard]] bool apply_graph_field_values(Document& document, const Uuid& field, const NativeGraphNodeType& type,
    std::span<const AnimationValue> settings, bool references);
struct ScalarNoiseSettings;
// Bounds and choices of the shared scalar_noise.* and effector.sound.* settings
// that Field and Effector nodes both expose.
void graph_procedural_property_metadata(NativeGraphProperty&, const ScalarNoiseSettings&, const SoundObjectIntent&);
}
