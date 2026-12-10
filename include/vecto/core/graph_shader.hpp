#pragma once

// Material graph node schemas (docs/features/shader-graph.md 5). Shader nodes are native
// property nodes: every setting is a stored, keyable value and, where its type allows, a
// wireable socket. The compiler (src/evaluation/shader_graph_compiler.cpp) lowers them.

#include "vecto/core/node_graph_native.hpp"

#include <optional>
#include <span>
#include <string_view>
#include <vector>
#include "vecto/core/property_graph_node_kind.hpp"

namespace vecto::core {

// Property ids of the Surface Output (5.7).
inline constexpr std::string_view kShaderNormalSocket = "shader.normal";
// The coat's own normal (OpenPBR geometry_coat_normal): unconnected, the surface normal, so the
// Normal socket bends only the base under a smooth coat.
inline constexpr std::string_view kShaderCoatNormalSocket = "shader.coat_normal";
inline constexpr std::string_view kShaderBaseColor = "shader.base_color";
inline constexpr std::string_view kShaderMetallic = "shader.metallic";
inline constexpr std::string_view kShaderRoughness = "shader.roughness";
inline constexpr std::string_view kShaderCoat = "shader.coat";
inline constexpr std::string_view kShaderTransmission = "shader.transmission";
inline constexpr std::string_view kShaderSubsurface = "shader.subsurface";
inline constexpr std::string_view kShaderIor = "shader.ior";
inline constexpr std::string_view kShaderSubsurfaceRadius = "shader.subsurface_radius";
// OpenPBR layer settings (shader-graph.md 5.7): one value per frame each, read by the path
// tracer only. Diffuse Roughness is base_diffuse_roughness; Specular and Specular Color are
// specular_weight/specular_color (the metal edge tint); the Coat, Transmission and Thin Film
// settings are their OpenPBR namesakes. Transmission Depth is a document length and Thin Film
// Thickness is in nanometres.
inline constexpr std::string_view kShaderDiffuseRoughness = "shader.diffuse_roughness";
inline constexpr std::string_view kShaderSpecular = "shader.specular";
inline constexpr std::string_view kShaderSpecularColor = "shader.specular_color";
inline constexpr std::string_view kShaderCoatColor = "shader.coat_color";
inline constexpr std::string_view kShaderCoatRoughness = "shader.coat_roughness";
inline constexpr std::string_view kShaderCoatIor = "shader.coat_ior";
inline constexpr std::string_view kShaderCoatDarkening = "shader.coat_darkening";
inline constexpr std::string_view kShaderTransmissionColor = "shader.transmission_color";
inline constexpr std::string_view kShaderTransmissionDepth = "shader.transmission_depth";
inline constexpr std::string_view kShaderThinFilm = "shader.thin_film";
inline constexpr std::string_view kShaderThinFilmThickness = "shader.thin_film_thickness";
inline constexpr std::string_view kShaderThinFilmIor = "shader.thin_film_ior";
inline constexpr std::string_view kShaderEmission = "shader.emission";
inline constexpr std::string_view kShaderEmissionStrength = "shader.emission_strength";
inline constexpr std::string_view kShaderOpacity = "shader.opacity";
// The Occlusion Map socket (white = open) and the Occlusion setting (0..1, shown 0-100 %) that
// scales it: used AO = 1 - strength * (1 - map), so 0 means no occlusion (SG-007).
inline constexpr std::string_view kShaderOcclusion = "shader.occlusion";
inline constexpr std::string_view kShaderOcclusionStrength = "shader.occlusion_strength";
// Displacement (SG-007): moves geometry along the normal by (Displacement - Midlevel) *
// Displacement Scale, on every mesh with the Material, diced to the Dicing Rate. The Scale is
// the document distance between Displacement 0 and 1; 0 turns displacement off.
inline constexpr std::string_view kShaderDisplacement = "shader.displacement";
inline constexpr std::string_view kShaderDisplacementScale = "shader.displacement_scale";
inline constexpr std::string_view kShaderDisplacementMidlevel = "shader.displacement_midlevel";
inline constexpr std::string_view kShaderAlphaMode = "shader.alpha_mode";
inline constexpr std::string_view kShaderAlphaCutoff = "shader.alpha_cutoff";
inline constexpr std::string_view kShaderDoubleSided = "shader.double_sided";
inline constexpr std::string_view kShaderUnlit = "shader.unlit";
// Shadow Catcher (solids-3d.md 6b): a mesh with this Material is a path-traced shadow catcher,
// as a Shadow Catcher object's plane is. Shadows on Transparent lets its shadows cover
// transparent canvas areas. Both keyable with Step; the Filament preview does not draw it.
inline constexpr std::string_view kShaderShadowCatcher = "shader.shadow_catcher";
inline constexpr std::string_view kShaderShadowsOnTransparent = "shader.shadows_on_transparent";
inline constexpr std::string_view kShaderPositionSocket = "shader.position";
// Bump (5.4, SG-007): a height to a World Normal. Its leading socket is kShaderNormalSocket
// (unconnected, the surface normal), so Bump and Normal Map chain.
inline constexpr std::string_view kShaderBumpHeight = "shader.height";
inline constexpr std::string_view kShaderBumpStrength = "shader.strength";
inline constexpr std::string_view kShaderBumpDistance = "shader.distance";
inline constexpr std::string_view kShaderBumpInvert = "shader.invert";
// Bevel (5.4): rounded-edge normals traced over the shaded object within Radius (World,
// document units) with Samples probe rays. Its leading socket is kShaderNormalSocket too.
inline constexpr std::string_view kShaderBevelRadius = "shader.radius";
inline constexpr std::string_view kShaderBevelSamples = "shader.samples";
// Texture nodes (5.5): the Mapping socket and the settings that select a texture slot.
inline constexpr std::string_view kShaderMappingSocket = "shader.mapping";
// Mapping (5.5): its leading Vector socket (unconnected, UV0 as a Vector3).
inline constexpr std::string_view kShaderVectorSocket = "shader.vector";
inline constexpr std::string_view kShaderProjection = "shader.projection";
inline constexpr std::string_view kShaderInterpretation = "shader.interpretation";
inline constexpr std::string_view kShaderWrapU = "shader.wrap_u";
inline constexpr std::string_view kShaderWrapV = "shader.wrap_v";
// Image Texture frame ranges (5.5, texture_sequence.hpp): whole numbers, keyable, and wireable
// by values that are the same at every point.
inline constexpr std::string_view kShaderTiming = "shader.timing";
inline constexpr std::string_view kShaderRangeStart = "shader.range_start";
inline constexpr std::string_view kShaderRangeEnd = "shader.range_end";
inline constexpr std::string_view kShaderLoops = "shader.loops";
inline constexpr std::string_view kShaderFrameStart = "shader.frame_start";
inline constexpr std::string_view kShaderFrameEnd = "shader.frame_end";
inline constexpr std::string_view kShaderFrameRate = "shader.frame_rate";
inline constexpr std::string_view kShaderStartOffset = "shader.start_offset";

// Flakes (5.4): car-paint platelets. Two leading sockets: Vector (unconnected, Position
// Object) and Normal (kShaderNormalSocket, unconnected, the surface normal).
inline constexpr std::string_view kShaderFlakesVectorSocket = "shader.flakes_vector";
inline constexpr std::string_view kShaderFlakesSize = "shader.flakes_size";
inline constexpr std::string_view kShaderFlakesCoverage = "shader.flakes_coverage";
inline constexpr std::string_view kShaderFlakesSpread = "shader.flakes_spread";
inline constexpr std::string_view kShaderFlakesLayers = "shader.flakes_layers";
inline constexpr std::string_view kShaderFlakesSeed = "shader.flakes_seed";
inline constexpr std::string_view kShaderFlakesColorVariation = "shader.flakes_color_variation";
inline constexpr std::string_view kShaderFlakesColor = "shader.flakes_color";

// Checker, Brick and Gradient Texture (5.5): their leading Vector socket (unconnected,
// Generated coordinates, as in Blender).
inline constexpr std::string_view kShaderProceduralVectorSocket = "shader.procedural_vector";

// Wireframe (5.3): the shaded triangles' edges as Color and Fac. Wire Color, Background and
// Thickness are wireable, so any node may vary them per point; Units and Hide Internal Edges
// are settings (Step).
inline constexpr std::string_view kShaderWireframeColor = "shader.wireframe_color";
inline constexpr std::string_view kShaderWireframeBackground = "shader.wireframe_background";
inline constexpr std::string_view kShaderWireframeThickness = "shader.wireframe_thickness";
inline constexpr std::string_view kShaderWireframeUnits = "shader.wireframe_units";
inline constexpr std::string_view kShaderWireframeHideInternal = "shader.wireframe_hide_internal";

[[nodiscard]] constexpr bool graph_shader_procedural_texture(PropertyGraphNodeKind kind) noexcept {
    return kind == PropertyGraphNodeKind::shader_checker_texture || kind == PropertyGraphNodeKind::shader_brick_texture ||
           kind == PropertyGraphNodeKind::shader_gradient_texture;
}

[[nodiscard]] constexpr bool graph_shader_texture(PropertyGraphNodeKind kind) noexcept {
    return kind == PropertyGraphNodeKind::shader_image_texture || kind == PropertyGraphNodeKind::shader_canvas_texture;
}

[[nodiscard]] const NativeGraphNodeType* graph_shader_type(PropertyGraphNodeKind);
[[nodiscard]] bool configure_graph_shader(PropertyGraphNode&, std::string_view type_id);
[[nodiscard]] bool valid_graph_shader(const PropertyGraphNode&);
// Load-time upgrade of a Material node saved by an earlier version: a Surface Output without
// the Coat Normal socket gains it at port 1 (its wires shift one port up), and settings appended
// since the file was written take their defaults. Call after reading its native values.
void upgrade_graph_shader_layout(PropertyGraphNode&);
[[nodiscard]] bool valid_graph_shader_value(const PropertyGraphNode&, std::string_view, const AnimationValue&);
// Socket type names shared with the editor's port types ("Number", "Color", "Vector3",
// "Vec2D", "Enum", "Boolean"); empty for a port the node does not have.
[[nodiscard]] std::string_view graph_shader_input_type(const PropertyGraphNode&, std::size_t port);
[[nodiscard]] std::string_view graph_shader_input_label(const PropertyGraphNode&, std::size_t port);
// One output socket of a Material node with several results (graph_shader_named_outputs):
// `id` is what a wire stores in PropertyGraphNode::input_outputs, `type` a socket type name.
struct GraphShaderOutput final {
    std::string_view id;
    std::string_view label;
    std::string_view type;
};
// The output sockets of a kind with several results, in Blender's order; empty for a kind with
// one unnamed output.
[[nodiscard]] std::span<const GraphShaderOutput> graph_shader_outputs(PropertyGraphNodeKind);
// The index of `socket` in graph_shader_outputs (0 for the unnamed output of a single-output
// kind); nullopt when the node has no such output.
[[nodiscard]] std::optional<std::size_t> graph_shader_output_index(PropertyGraphNodeKind, std::string_view socket);
// The type of output `socket` (empty: the single output); empty for an output the node lacks.
[[nodiscard]] std::string_view graph_shader_output_type(const PropertyGraphNode&, std::string_view socket = {});
// The stored value of a property, if the node has it.
[[nodiscard]] const AnimationValue* graph_shader_value(const PropertyGraphNode&, std::string_view property);
// Stores a valid value of a property the node has; false otherwise, leaving the node unchanged.
[[nodiscard]] bool set_graph_shader_value(PropertyGraphNode&, std::string_view property, AnimationValue);
// A ramp from black at 0 to white at 1, with new stop ids.
[[nodiscard]] std::vector<GradientStop> default_shader_ramp();
[[nodiscard]] bool valid_shader_ramp(const std::vector<GradientStop>&);

// Kinds a Material graph may contain (4.1): the shader kinds and the value kinds with a
// lowering (5.4). Everything else is refused with a reason.
[[nodiscard]] bool shader_graph_kind_legal(PropertyGraphNodeKind) noexcept;

// Structure a stored Material graph must have: exactly one Surface Output, only legal kinds,
// valid shader node settings, no reusable groups (inlining comes later). Wiring types and
// rates are checked by the compiler, which disables the graph with a reason instead.
[[nodiscard]] bool valid_material_graph(const NodeGraphTag&);
// A Material graph with one Surface Output whose values are those of new_surface_material().
[[nodiscard]] NodeGraphTag new_material_graph();
// The Surface Output of a Material graph (the first one; a Material graph has exactly one).
[[nodiscard]] const PropertyGraphNode* shader_surface_output(const NodeGraphTag&);

}  // namespace vecto::core
