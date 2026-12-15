#pragma once
#include <concepts>
#include <algorithm>
#include "vecto/core/match_const.hpp"
#include <unordered_map>
#include <span>
#include "vecto/core/appearance_probe.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/geometry_evaluation_context.hpp"
#include "vecto/core/sound_audio.hpp"
#include "vecto/core/spatial.hpp"
#include "vecto/core/image_intent.hpp"
#include <array>
#include <memory>
#include <stop_token>
#include "vecto/core/property_graph_node_kind.hpp"

namespace vecto::core {
inline constexpr std::string_view kNodeGraphPrefix = "graph.";
inline constexpr std::string_view kGraphTextContent = kTextContent;
inline constexpr std::size_t kGraphStringLimit = 65536;
[[nodiscard]] std::string_view graph_noise_output_name(GraphNoiseOutput);
[[nodiscard]] std::optional<GraphNoiseOutput> parse_graph_noise_output(std::string_view);
inline constexpr std::string_view kGraphNoiseFields[]{
#define NOISE_FIELD(MEMBER, LOW, HIGH) #MEMBER,
#include "noise_animation_fields.inc"
#undef NOISE_FIELD
};
// Evolution retains its original socket; the remaining canonical settings follow it.
inline constexpr std::size_t kGraphNoiseInputCount = 4 + std::size(kGraphNoiseFields);
[[nodiscard]] constexpr std::string_view graph_noise_input_field(std::size_t port) {
  if (port == 4) return "w";
  std::size_t index = 5;
  for (const auto field : kGraphNoiseFields) if (field != "w" && index++ == port) return field;
  return {};
}
// The Noise node shows and reads its percent Scale X/Y settings as factors (1 = 100 %), so a
// wired socket takes another Noise's output without rescaling. Stored values stay percent.
[[nodiscard]] constexpr bool graph_noise_factor_field(std::string_view field) noexcept {
  return field == "scale_x" || field == "scale_y";
}
inline constexpr double kGraphNoiseFactorPercent = 100.0;
[[nodiscard]] constexpr std::size_t graph_noise_input_port(std::string_view field) {
  for (std::size_t port = 4; port < kGraphNoiseInputCount; ++port)
    if (graph_noise_input_field(port) == field) return port;
  return kGraphNoiseInputCount;
}
// In a Material graph, Procedural Noise ports 1-3 are its 3D Offset, Rotation and Scale Vector3
// sockets (unused Sample Y and Domain sockets elsewhere). Their unwired values are the node's
// noise_transform, authored as graph.<tag>.<node>.<field>.x|y|z.
inline constexpr std::string_view kGraphNoiseTransformFields[]{"noise_offset", "noise_rotation", "noise_scale"};
// The socket of a transform parameter field ("noise_rotation.z"), else kGraphNoiseInputCount.
[[nodiscard]] constexpr std::size_t graph_noise_transform_port(std::string_view field) {
  for (std::size_t index = 0; index < std::size(kGraphNoiseTransformFields); ++index)
    if (field.starts_with(kGraphNoiseTransformFields[index]) && field.size() == kGraphNoiseTransformFields[index].size() + 2 &&
        field[field.size() - 2] == '.' && field.back() >= 'x' && field.back() <= 'z') return index + 1;
  return kGraphNoiseInputCount;
}
[[nodiscard]] bool valid_graph_noise_transform(const GraphNoiseTransform&) noexcept;
[[nodiscard]] inline const std::optional<Uuid>& graph_input(const PropertyGraphNode& node, std::size_t port) noexcept {
  static const std::optional<Uuid> empty;
  return port < node.inputs.size() ? node.inputs[port] : empty;
}
struct GraphNodeType final {
  PropertyGraphNodeKind kind;
  std::string_view id, label;
  std::size_t input_count;
  bool has_output;
};
inline constexpr std::array<GraphNodeType, 229> kGraphNodeTypes{{
    {PropertyGraphNodeKind::create_points, "create_points", "Create Points", 0, true},
    {PropertyGraphNodeKind::append_points, "append_points", "Append Points", 0, true},
    {PropertyGraphNodeKind::points_to_curve, "points_to_curve", "Points to Curve", 0, true},
    {PropertyGraphNodeKind::set_positions, "set_positions", "Set Positions", 0, true},
    {PropertyGraphNodeKind::point_context, "point_context", "Element Context", 0, true},
    {PropertyGraphNodeKind::store_named_attribute, "store_named_attribute", "Store Named Attribute", 0, true},
    {PropertyGraphNodeKind::read_named_attribute, "read_named_attribute", "Read Named Attribute", 0, true},
    {PropertyGraphNodeKind::remove_named_attribute, "remove_named_attribute", "Remove Named Attribute", 0, true},
    {PropertyGraphNodeKind::bezier_segment, "bezier_segment", "Bézier Segment", 0, true},
    {PropertyGraphNodeKind::set_handle_position, "set_handle_position", "Set Handle Position", 0, true},
    {PropertyGraphNodeKind::set_handle_type, "set_handle_type", "Set Handle Type", 0, true},
    {PropertyGraphNodeKind::set_curve_closed, "set_curve_closed", "Set Curve Closed", 0, true},
    {PropertyGraphNodeKind::delete_elements, "delete_elements", "Delete Elements", 0, true},
    {PropertyGraphNodeKind::separate_geometry, "separate_geometry", "Separate Geometry", 0, true},
    {PropertyGraphNodeKind::duplicate_elements, "duplicate_elements", "Duplicate Elements", 0, true},
    {PropertyGraphNodeKind::sort_elements, "sort_elements", "Sort Elements", 0, true},
    {PropertyGraphNodeKind::sample_at_index, "sample_at_index", "Sample Attribute at Index", 0, true},
    {PropertyGraphNodeKind::sample_nearest, "sample_nearest", "Sample Nearest", 0, true},
    {PropertyGraphNodeKind::sample_curve, "sample_curve", "Sample Curve", 0, true},
    {PropertyGraphNodeKind::curve_parameter, "curve_parameter", "Curve Parameter", 0, true},
    {PropertyGraphNodeKind::curve_length, "curve_length", "Curve Length", 0, true},
    {PropertyGraphNodeKind::anchor_info, "anchor_info", "Anchor Info", 0, true},
    {PropertyGraphNodeKind::shape_info, "shape_info", "Shape Info", 0, true},
    {PropertyGraphNodeKind::geometry_proximity, "geometry_proximity", "Geometry Proximity", 0, true},
    {PropertyGraphNodeKind::points_in_radius, "points_in_radius", "Points in Radius", 0, true},
    {PropertyGraphNodeKind::geometry_raycast, "geometry_raycast", "Geometry Raycast", 0, true},
    {PropertyGraphNodeKind::random_value, "random_value", "Random Value", 0, true},
    {PropertyGraphNodeKind::connect_neighbors, "connect_neighbors", "Connect Neighbors", 0, true},
    {PropertyGraphNodeKind::velocity, "velocity", "Velocity", 0, true},
    {PropertyGraphNodeKind::instance_on_points, "instance_on_points", "Instance on Points", 0, true},
    {PropertyGraphNodeKind::transform_instances, "transform_instances", "Transform Instances", 0, true},
    {PropertyGraphNodeKind::realize_instances, "realize_instances", "Realize Instances", 0, true},
    {PropertyGraphNodeKind::loop_begin, "loop_begin", "Loop Begin", 0, true},
    {PropertyGraphNodeKind::loop_end, "loop_end", "Loop End", 0, true},
    {PropertyGraphNodeKind::set_point_position, "set_point_position", "Set Point Position", 0, true},
    {PropertyGraphNodeKind::geometry_property, "geometry_property", "Geometry Property", 0, true},
    {PropertyGraphNodeKind::vector3, "vector3", "Vector3", 3, true},
    {PropertyGraphNodeKind::vector3_x, "vector3_x", "Vector3 X", 1, true},
    {PropertyGraphNodeKind::vector3_y, "vector3_y", "Vector3 Y", 1, true},
    {PropertyGraphNodeKind::vector3_z, "vector3_z", "Vector3 Z", 1, true},
    {PropertyGraphNodeKind::emit_particles, "emit_particles", "Emit from Shape", 0, true},
    {PropertyGraphNodeKind::collect_emitters, "collect_emitters", "Emitter Collection", 0, true},
    {PropertyGraphNodeKind::particle_prototypes, "particle_prototypes", "Prototype Collection", 0, true},
    {PropertyGraphNodeKind::initialize_particles, "initialize_particles", "Initialize Particles", 0, true},
    {PropertyGraphNodeKind::simulate_particles, "simulate_particles", "Simulate Particles", 0, true},
    {PropertyGraphNodeKind::particle_attribute, "particle_attribute", "Particle Attribute", 0, true},
    {PropertyGraphNodeKind::instance_particles, "instance_particles", "Instance on Particles", 0, true},
    {PropertyGraphNodeKind::output_particles, "output_particles", "Particle Output", 1, false},
    {PropertyGraphNodeKind::group, "group", "Node Group", 0, true},
    {PropertyGraphNodeKind::group_input, "group_input", "Group Input", 0, true},
    {PropertyGraphNodeKind::group_output, "group_output", "Group Output", 0, false},
    {PropertyGraphNodeKind::group_value, "group_value", "Group Socket", 1, true},
    {PropertyGraphNodeKind::primitive, "primitive", "Primitive", 0, true},
    {PropertyGraphNodeKind::boolean_geometry, "boolean_geometry", "Boolean Geometry", 0, true},
    {PropertyGraphNodeKind::combine_geometry, "combine_geometry", "Combine Geometry", 0, true},
    {PropertyGraphNodeKind::bounds, "bounds", "Bounds", 0, true},
    {PropertyGraphNodeKind::expand_stroke, "expand_stroke", "Expand Stroke", 0, true},
    {PropertyGraphNodeKind::path_offset, "path_offset", "Path Offset", 0, true},
    {PropertyGraphNodeKind::trim_curve, "trim_curve", "Trim Curve", 0, true},
    {PropertyGraphNodeKind::rounding, "rounding", "Rounding", 0, true},
    {PropertyGraphNodeKind::resampler, "resampler", "Resampler", 0, true},
    {PropertyGraphNodeKind::subdivide, "subdivide", "Subdivide", 0, true},
    {PropertyGraphNodeKind::reverse_curve, "reverse_curve", "Reverse Curve", 0, true},
    {PropertyGraphNodeKind::weld, "weld", "Weld", 0, true},
    {PropertyGraphNodeKind::bridge, "bridge", "Bridge", 0, true},
    {PropertyGraphNodeKind::close_gaps, "close_gaps", "Close Gaps", 0, true},
    {PropertyGraphNodeKind::cloner, "cloner", "Cloner", 0, true},
    {PropertyGraphNodeKind::automata, "automata", "Automata", 0, true},
    {PropertyGraphNodeKind::symmetry, "symmetry", "Symmetry", 0, true},
    {PropertyGraphNodeKind::blend_geometry, "blend_geometry", "Blend Geometry", 0, true},
    {PropertyGraphNodeKind::bend, "bend", "Bend", 0, true},
    {PropertyGraphNodeKind::modifier, "modifier", "Modifier", 0, true},
    {PropertyGraphNodeKind::field_list, "field_list", "Field List", 0, true},
    {PropertyGraphNodeKind::effector_list, "effector_list", "Effector List", 0, true},
    {PropertyGraphNodeKind::output_geometry, "output_geometry", "Geometry Output", 1, false},
    {PropertyGraphNodeKind::viewer, "viewer", "Viewer", 1, false},
    {PropertyGraphNodeKind::number, "number", "Number", 0, true},
    {PropertyGraphNodeKind::time_frame, "time_frame", "Time · Frame", 0, true},
    {PropertyGraphNodeKind::time_seconds, "time_seconds", "Time · Seconds", 0, true},
    {PropertyGraphNodeKind::time_fps, "time_fps", "Time · FPS", 0, true},
    {PropertyGraphNodeKind::add, "add", "Add", 2, true},
    {PropertyGraphNodeKind::subtract, "subtract", "Subtract", 2, true},
    {PropertyGraphNodeKind::multiply, "multiply", "Multiply", 2, true},
    {PropertyGraphNodeKind::divide, "divide", "Divide", 2, true},
    {PropertyGraphNodeKind::write_property, "write_property", "Write Property", 0, false},
    {PropertyGraphNodeKind::read_authored, "read_authored", "Read Property · Authored", 0, true},
    {PropertyGraphNodeKind::read_animated, "read_animated", "Read Property · Animated", 0, true},
    {PropertyGraphNodeKind::read_result, "read_result", "Read Property · Result", 0, true},
    {PropertyGraphNodeKind::read_at_time, "read_at_time", "Read Property · At Time", 1, true},
    {PropertyGraphNodeKind::minimum, "minimum", "Minimum", 2, true},
    {PropertyGraphNodeKind::maximum, "maximum", "Maximum", 2, true},
    {PropertyGraphNodeKind::absolute, "absolute", "Absolute", 1, true},
    {PropertyGraphNodeKind::negate, "negate", "Negate", 1, true},
    {PropertyGraphNodeKind::power, "power", "Power", 2, true},
    {PropertyGraphNodeKind::square_root, "square_root", "Square Root", 1, true},
    {PropertyGraphNodeKind::floor, "floor", "Floor", 1, true},
    {PropertyGraphNodeKind::ceil, "ceil", "Ceil", 1, true},
    {PropertyGraphNodeKind::round, "round", "Round", 1, true},
    {PropertyGraphNodeKind::modulo, "modulo", "Modulo", 2, true},
    {PropertyGraphNodeKind::sine, "sine", "Sine · Radians", 1, true},
    {PropertyGraphNodeKind::cosine, "cosine", "Cosine · Radians", 1, true},
    {PropertyGraphNodeKind::clamp, "clamp", "Clamp", 3, true},
    {PropertyGraphNodeKind::lerp, "lerp", "Linear Interpolation", 3, true},
    {PropertyGraphNodeKind::curve_map, "curve_map", "Curve Map", 5, true},
    {PropertyGraphNodeKind::clip_timing, "clip_timing", "Clip Timing", 0, true},
    {PropertyGraphNodeKind::roll_on_surface, "roll_on_surface", "Roll on Surface", 4, true},
    {PropertyGraphNodeKind::map_range, "map_range", "Map Range", 5, true},
    {PropertyGraphNodeKind::integer, "integer", "Integer", 0, true},
    {PropertyGraphNodeKind::boolean, "boolean", "Boolean", 0, true},
    {PropertyGraphNodeKind::geometry_output, "geometry_output", "Enum · Geometry Output", 0, true},
    {PropertyGraphNodeKind::vector2, "vector2", "Vector2", 2, true},
    {PropertyGraphNodeKind::vector_add, "vector_add", "Add", 2, true},
    {PropertyGraphNodeKind::vector_subtract, "vector_subtract", "Subtract", 2, true},
    {PropertyGraphNodeKind::vector_multiply, "vector_multiply", "Multiply", 2, true},
    {PropertyGraphNodeKind::vector_divide, "vector_divide", "Divide", 2, true},
    {PropertyGraphNodeKind::vector_multiply_add, "vector_multiply_add", "Multiply Add", 3, true},
    {PropertyGraphNodeKind::vector_cross, "vector_cross", "Cross Product", 2, true},
    {PropertyGraphNodeKind::vector_project, "vector_project", "Project", 2, true},
    {PropertyGraphNodeKind::vector_reflect, "vector_reflect", "Reflect", 2, true},
    {PropertyGraphNodeKind::vector_refract, "vector_refract", "Refract", 4, true},
    {PropertyGraphNodeKind::vector_faceforward, "vector_faceforward", "Faceforward", 3, true},
    {PropertyGraphNodeKind::vector_dot, "vector_dot", "Dot Product", 2, true},
    {PropertyGraphNodeKind::vector_distance, "vector_distance", "Distance", 2, true},
    {PropertyGraphNodeKind::vector_length, "vector_length", "Length", 1, true},
    {PropertyGraphNodeKind::vector_scale, "vector_scale", "Scale", 4, true},
    {PropertyGraphNodeKind::vector_normalize, "vector_normalize", "Normalize", 1, true},
    {PropertyGraphNodeKind::vector_absolute, "vector_absolute", "Absolute", 1, true},
    {PropertyGraphNodeKind::vector_power, "vector_power", "Power", 2, true},
    {PropertyGraphNodeKind::vector_sign, "vector_sign", "Sign", 1, true},
    {PropertyGraphNodeKind::vector_minimum, "vector_minimum", "Minimum", 2, true},
    {PropertyGraphNodeKind::vector_maximum, "vector_maximum", "Maximum", 2, true},
    {PropertyGraphNodeKind::vector_round, "vector_round", "Round", 1, true},
    {PropertyGraphNodeKind::vector_floor, "vector_floor", "Floor", 1, true},
    {PropertyGraphNodeKind::vector_ceil, "vector_ceil", "Ceil", 1, true},
    {PropertyGraphNodeKind::vector_fraction, "vector_fraction", "Fraction", 1, true},
    {PropertyGraphNodeKind::vector_modulo, "vector_modulo", "Modulo", 2, true},
    {PropertyGraphNodeKind::vector_wrap, "vector_wrap", "Wrap", 3, true},
    {PropertyGraphNodeKind::vector_snap, "vector_snap", "Snap", 2, true},
    {PropertyGraphNodeKind::vector_sine, "vector_sine", "Sine", 1, true},
    {PropertyGraphNodeKind::vector_cosine, "vector_cosine", "Cosine", 1, true},
    {PropertyGraphNodeKind::vector_tangent, "vector_tangent", "Tangent", 1, true},
    {PropertyGraphNodeKind::color, "color", "Color · Linear RGBA", 4, true},
    {PropertyGraphNodeKind::vector_x, "vector_x", "Vector2 · X", 1, true},
    {PropertyGraphNodeKind::vector_y, "vector_y", "Vector2 · Y", 1, true},
    {PropertyGraphNodeKind::color_red, "color_red", "Color · Linear Red", 1, true},
    {PropertyGraphNodeKind::color_green, "color_green", "Color · Linear Green", 1, true},
    {PropertyGraphNodeKind::color_blue, "color_blue", "Color · Linear Blue", 1, true},
    {PropertyGraphNodeKind::color_alpha, "color_alpha", "Color · Alpha", 1, true},
    {PropertyGraphNodeKind::equal, "equal", "Equal · Same Type", 2, true},
    {PropertyGraphNodeKind::less, "less", "Less Than", 2, true},
    {PropertyGraphNodeKind::greater, "greater", "Greater Than", 2, true},
    {PropertyGraphNodeKind::logical_and, "and", "And", 2, true},
    {PropertyGraphNodeKind::logical_or, "or", "Or", 2, true},
    {PropertyGraphNodeKind::logical_not, "not", "Not", 1, true},
    {PropertyGraphNodeKind::select, "select", "Select", 3, true},
    {PropertyGraphNodeKind::to_number, "to_number", "Convert Integer / Boolean to Number", 1, true},
    {PropertyGraphNodeKind::to_integer, "to_integer", "Round Number to Integer", 1, true},
    {PropertyGraphNodeKind::to_boolean, "to_boolean", "Number Is Nonzero", 1, true},
    {PropertyGraphNodeKind::degrees_to_radians, "degrees_to_radians", "Degrees to Radians", 1, true},
    {PropertyGraphNodeKind::radians_to_degrees, "radians_to_degrees", "Radians to Degrees", 1, true},
    {PropertyGraphNodeKind::noise, "noise", "Procedural Noise", kGraphNoiseInputCount, true},
    {PropertyGraphNodeKind::string, "string", "String", 0, true},
    {PropertyGraphNodeKind::concatenate, "concatenate", "Concatenate", 2, true},
    {PropertyGraphNodeKind::substring, "substring", "Substring", 3, true},
    {PropertyGraphNodeKind::replace, "replace", "Replace", 3, true},
    {PropertyGraphNodeKind::trim, "trim", "Trim", 1, true},
    {PropertyGraphNodeKind::uppercase, "uppercase", "Uppercase (ASCII)", 1, true},
    {PropertyGraphNodeKind::lowercase, "lowercase", "Lowercase (ASCII)", 1, true},
    {PropertyGraphNodeKind::string_length, "string_length", "String Length", 1, true},
    {PropertyGraphNodeKind::to_string, "to_string", "To String", 1, true},
    {PropertyGraphNodeKind::format, "format", "Format", 5, true},
    {PropertyGraphNodeKind::raycast, "raycast", "Raycast · Nearest", 5, true},
    {PropertyGraphNodeKind::raycast_farthest, "raycast_farthest", "Raycast · Farthest", 5, true},
    {PropertyGraphNodeKind::sample_field, "sample_field", "Sample Field", 6, true},
    {PropertyGraphNodeKind::field, "field", "Field", 0, true},
    // Track Sample: its two Boolean inputs are Hold and Solved Point; the mode is the output coordinate space.
    {PropertyGraphNodeKind::track_sample, "track_sample", "Track Sample · Destination Parent", 2, true},
    {PropertyGraphNodeKind::track_sample_local, "track_sample_local", "Track Sample · Destination Local", 2, true},
    {PropertyGraphNodeKind::track_sample_artboard, "track_sample_artboard", "Track Sample · Artboard", 2, true},
    {PropertyGraphNodeKind::track_sample_footage, "track_sample_footage", "Track Sample · Footage Local", 2, true},
    {PropertyGraphNodeKind::track_sample_source, "track_sample_source", "Track Sample · Source Pixels", 2, true},
    {PropertyGraphNodeKind::surface_sample, "surface_sample", "Surface Sample · Destination Parent", 5, true},
    {PropertyGraphNodeKind::surface_sample_local, "surface_sample_local", "Surface Sample · Destination Local", 5, true},
    {PropertyGraphNodeKind::surface_sample_artboard, "surface_sample_artboard", "Surface Sample · Artboard", 5, true},
    {PropertyGraphNodeKind::surface_sample_footage, "surface_sample_footage", "Surface Sample · Footage Local", 5, true},
    {PropertyGraphNodeKind::surface_sample_source, "surface_sample_source", "Surface Sample · Source Pixels", 5, true},
    // Surface Stabilize: Hold, Smooth, Auto Scale (Boolean), Smoothing and Reference Frame (Number).
    {PropertyGraphNodeKind::surface_stabilize, "surface_stabilize", "Surface Stabilize", 5, true},
    {PropertyGraphNodeKind::solved_camera_sample, "solved_camera_sample", "Solved Camera Sample", 1, true},
    // Landmark Sample: Distance (a rotation-only solve's directions) is its one Number input.
    {PropertyGraphNodeKind::landmark_sample, "landmark_sample", "Landmark Sample · Destination Parent", 1, true},
    {PropertyGraphNodeKind::landmark_sample_artboard, "landmark_sample_artboard", "Landmark Sample · Artboard", 1, true},
    // FX Graph image nodes (fx_graph.hpp). Input has two named outputs: Input and Object Original.
    {PropertyGraphNodeKind::fx_input, "fx_input", "Input", 0, true},
    {PropertyGraphNodeKind::fx_output, "fx_output", "Output", 2, false},
    {PropertyGraphNodeKind::fx_stage, "fx_stage", "FX", 1, true},
    {PropertyGraphNodeKind::fx_merge, "fx_merge", "Merge", 3, true},
    // Repeat Begin: one Image input; named outputs Image, Previous Image and Iteration.
    {PropertyGraphNodeKind::fx_repeat_begin, "fx_repeat_begin", "Repeat Begin", 1, true},
    // Rasterize: one Geometry input; its fills are its member's (object graphs only).
    {PropertyGraphNodeKind::fx_rasterize, "fx_rasterize", "Rasterize", 1, true},
    // Set Appearance: one Geometry input; its fills and strokes are its member's (object graphs only).
    {PropertyGraphNodeKind::set_appearance, "set_appearance", "Set Appearance", 0, true},
    {PropertyGraphNodeKind::shader_output, "shader_output", "Surface Output", 0, false},
    {PropertyGraphNodeKind::shader_position, "shader_position", "Position", 0, true},
    {PropertyGraphNodeKind::shader_normal, "shader_normal", "Normal", 0, true},
    {PropertyGraphNodeKind::shader_uv, "shader_uv", "UV", 0, true},
    {PropertyGraphNodeKind::shader_view_direction, "shader_view_direction", "View Direction", 0, true},
    {PropertyGraphNodeKind::shader_object_info, "shader_object_info", "Object Info", 0, true},
    {PropertyGraphNodeKind::shader_mix, "shader_mix", "Mix", 0, true},
    {PropertyGraphNodeKind::shader_gradient_ramp, "shader_gradient_ramp", "Gradient Ramp", 0, true},
    {PropertyGraphNodeKind::shader_levels, "shader_levels", "Levels", 0, true},
    {PropertyGraphNodeKind::shader_hue_saturation, "shader_hue_saturation", "Hue / Saturation", 0, true},
    {PropertyGraphNodeKind::shader_noise, "shader_noise", "Noise", 0, true},
    {PropertyGraphNodeKind::shader_color, "shader_color", "Color", 0, true},
    {PropertyGraphNodeKind::shader_image_texture, "shader_image_texture", "Image Texture", 0, true},
    {PropertyGraphNodeKind::shader_canvas_texture, "shader_canvas_texture", "Canvas Texture", 0, true},
    {PropertyGraphNodeKind::shader_mapping, "shader_mapping", "Mapping", 0, true},
    {PropertyGraphNodeKind::shader_camera_projection, "shader_camera_projection", "Camera Projection", 0, true},
    {PropertyGraphNodeKind::shader_normal_map, "shader_normal_map", "Normal Map", 0, true},
    {PropertyGraphNodeKind::shader_bump, "shader_bump", "Bump", 0, true},
    {PropertyGraphNodeKind::shader_bevel, "shader_bevel", "Bevel", 0, true},
    {PropertyGraphNodeKind::shader_fresnel, "shader_fresnel", "Fresnel", 0, true},
    {PropertyGraphNodeKind::shader_layer_weight, "shader_layer_weight", "Layer Weight", 0, true},
    {PropertyGraphNodeKind::shader_checker_texture, "shader_checker_texture", "Checker Texture", 0, true},
    {PropertyGraphNodeKind::shader_brick_texture, "shader_brick_texture", "Brick Texture", 0, true},
    {PropertyGraphNodeKind::shader_gradient_texture, "shader_gradient_texture", "Gradient Texture", 0, true},
    {PropertyGraphNodeKind::shader_flakes, "shader_flakes", "Flakes", 0, true},
    {PropertyGraphNodeKind::shader_texture_coordinate, "shader_texture_coordinate", "Texture Coordinate", 0, true},
    {PropertyGraphNodeKind::shader_light_path, "shader_light_path", "Light Path", 0, true},
    {PropertyGraphNodeKind::shader_ray_switch, "shader_ray_switch", "Ray Switch", 0, true},
    {PropertyGraphNodeKind::shader_particle_info, "shader_particle_info", "Particle Info", 0, true},
    {PropertyGraphNodeKind::shader_clone_info, "shader_clone_info", "Clone Info", 0, true},
    {PropertyGraphNodeKind::shader_wireframe, "shader_wireframe", "Wireframe", 0, true},
    // Data Sources (data-sources.md 8.4): socket-control value nodes, family Data.
    {PropertyGraphNodeKind::data_table, "data_table", "Data Table", 0, true},
    {PropertyGraphNodeKind::text_to_choice, "text_to_choice", "Text to Choice", 0, true}}};
// The most image inputs an FX Graph node stores: a filter's image, up to four side inputs
// (fx_graph_side_inputs) and its Mask input. A filter's or Merge's parameter sockets
// (input_properties, docs/features/fx-graph.md section 15) start at this port.
inline constexpr std::size_t kFxGraphMaxInputs = 6;
[[nodiscard]] constexpr const GraphNodeType* graph_node_type(PropertyGraphNodeKind kind) noexcept {
  for (const auto& type : kGraphNodeTypes) if (type.kind == kind) return &type;
  return nullptr;
}
// The operation is the authored mode. Family identity stays stable when it changes.
[[nodiscard]] constexpr bool graph_is_vector_math(PropertyGraphNodeKind kind) noexcept {
  return kind >= PropertyGraphNodeKind::vector_add && kind <= PropertyGraphNodeKind::vector_tangent;
}
[[nodiscard]] constexpr bool graph_vector_scalar_output(PropertyGraphNodeKind kind) noexcept {
  using K = PropertyGraphNodeKind;
  return kind == K::vector_cross || kind == K::vector_dot || kind == K::vector_distance || kind == K::vector_length;
}
[[nodiscard]] constexpr bool graph_vector_input(PropertyGraphNodeKind kind, std::size_t port) noexcept {
  using K = PropertyGraphNodeKind;
  if (!graph_is_vector_math(kind) || port >= 3) return false;
  const auto count = kind == K::vector_scale ? 1 : kind == K::vector_refract ? 2 : graph_node_type(kind)->input_count;
  return port < count;
}
// Vector sockets A/B/C and the scalar socket keep stable indices across modes.
[[nodiscard]] constexpr bool graph_input_active(PropertyGraphNodeKind kind, std::size_t port) noexcept {
  if (!graph_is_vector_math(kind)) return true;
  return graph_vector_input(kind, port) || (port == 3 &&
      (kind == PropertyGraphNodeKind::vector_scale || kind == PropertyGraphNodeKind::vector_refract));
}
[[nodiscard]] constexpr PropertyGraphNodeKind graph_node_family(PropertyGraphNodeKind kind) noexcept {
  using K = PropertyGraphNodeKind;
  if (graph_is_vector_math(kind)) return K::vector_add;
  switch (kind) {
    case K::time_frame: case K::time_seconds: case K::time_fps: return K::time_frame;
    case K::add: case K::subtract: case K::multiply: case K::divide:
    case K::minimum: case K::maximum: case K::absolute: case K::negate:
    case K::power: case K::square_root: case K::floor: case K::ceil: case K::round:
    case K::modulo: case K::sine: case K::cosine: case K::clamp: case K::lerp:
    case K::map_range: case K::degrees_to_radians: case K::radians_to_degrees: return K::add;
    case K::logical_and: case K::logical_or: case K::logical_not: return K::logical_and;
    case K::equal: case K::less: case K::greater: return K::equal;
    case K::read_authored: case K::read_animated: case K::read_result: case K::read_at_time: case K::write_property: return K::read_authored;
    case K::vector_x: case K::vector_y: return K::vector_x;
    case K::color_red: case K::color_green: case K::color_blue: case K::color_alpha: return K::color_red;
    case K::to_number: case K::to_integer: case K::to_boolean: return K::to_number;
    case K::uppercase: case K::lowercase: return K::uppercase;
    case K::raycast: case K::raycast_farthest: return K::raycast;
    case K::track_sample: case K::track_sample_local: case K::track_sample_artboard: case K::track_sample_footage:
    case K::track_sample_source: return K::track_sample;
    case K::surface_sample: case K::surface_sample_local: case K::surface_sample_artboard: case K::surface_sample_footage:
    case K::surface_sample_source: return K::surface_sample;
    case K::landmark_sample: case K::landmark_sample_artboard: return K::landmark_sample;
    default: return kind;
  }
}
[[nodiscard]] constexpr std::string_view graph_family_label(PropertyGraphNodeKind kind) noexcept {
  using K = PropertyGraphNodeKind;
  switch (graph_node_family(kind)) {
    case K::time_frame: return "Time";
    case K::add: return "Math";
    case K::logical_and: return "Boolean Logic";
    case K::equal: return "Compare";
    case K::read_authored: return "Object Properties";
    case K::vector_x: return "Vector Component";
    case K::vector_add: return "Vector Math";
    case K::color_red: return "Color Component";
    case K::to_number: return "Convert";
    case K::uppercase: return "String Case";
    case K::raycast: return "Raycast";
    case K::track_sample: return "Track Sample";
    case K::surface_sample: return "Surface Sample";
    case K::landmark_sample: return "Landmark Sample";
    default: return graph_node_type(kind)->label;
  }
}
[[nodiscard]] constexpr std::string_view graph_mode_label(PropertyGraphNodeKind kind) noexcept {
  using K = PropertyGraphNodeKind;
  switch (kind) {
    case K::time_frame: return "Frame";
    case K::time_seconds: return "Seconds";
    case K::time_fps: return "Frames per Second (FPS)";
    case K::read_authored: return "Authored";
    case K::read_animated: return "Animated";
    case K::read_result: return "Result";
    case K::read_at_time: return "At Time";
    case K::vector_x: return "X";
    case K::vector_y: return "Y";
    case K::color_red: return "Red";
    case K::color_green: return "Green";
    case K::color_blue: return "Blue";
    case K::color_alpha: return "Alpha";
    case K::to_number: return "To Number";
    case K::to_integer: return "To Integer";
    case K::to_boolean: return "To Boolean";
    case K::raycast: return "Nearest Hit";
    case K::raycast_farthest: return "Farthest Hit";
    case K::track_sample: return "Destination Parent";
    case K::track_sample_local: return "Destination Local";
    case K::track_sample_artboard: return "Artboard";
    case K::track_sample_footage: return "Footage Local";
    case K::track_sample_source: return "Source Pixels";
    case K::surface_sample: return "Destination Parent";
    case K::surface_sample_local: return "Destination Local";
    case K::surface_sample_artboard: return "Artboard";
    case K::surface_sample_footage: return "Footage Local";
    case K::surface_sample_source: return "Source Pixels";
    case K::landmark_sample: return "Destination Parent";
    case K::landmark_sample_artboard: return "Artboard";
    default: return graph_node_type(kind)->label;
  }
}
// The Data family (data-sources.md 8.4): value nodes with typed socket controls, evaluated
// like the modeling nodes but reading a Data Source through the pass.
[[nodiscard]] constexpr bool graph_is_data(PropertyGraphNodeKind kind) noexcept {
  return kind == PropertyGraphNodeKind::data_table || kind == PropertyGraphNodeKind::text_to_choice;
}
[[nodiscard]] constexpr bool graph_is_modeling(PropertyGraphNodeKind kind) noexcept {
  return (kind >= PropertyGraphNodeKind::create_points && kind <= PropertyGraphNodeKind::realize_instances) ||
      graph_is_data(kind);
}
[[nodiscard]] constexpr std::string_view graph_node_category(PropertyGraphNodeKind kind) noexcept {
  if (graph_is_data(kind)) return "Data";
  if (graph_is_modeling(kind)) return "Geometry";
  using K = PropertyGraphNodeKind;
  switch (graph_node_family(kind)) {
    case K::loop_begin: case K::loop_end: return "Loops";
    case K::set_point_position: case K::geometry_property: case K::bounds: case K::set_appearance: return "Geometry";
    case K::add: case K::to_number: case K::curve_map: return "Math";
    case K::clip_timing: case K::track_sample: case K::surface_sample: case K::landmark_sample: return "Input";
    case K::logical_and: case K::equal: case K::select: return "Logic";
    case K::read_authored: case K::write_property: return "Properties";
    case K::vector2: case K::vector_x: case K::vector_add: case K::vector3:
    case K::vector3_x: case K::vector3_y: case K::vector3_z: return "Vector";
    case K::emit_particles: case K::collect_emitters: case K::particle_prototypes:
    case K::initialize_particles: case K::simulate_particles: case K::particle_attribute:
    case K::instance_particles: case K::output_particles: return "Particles";
    case K::color: case K::color_red: return "Color";
    case K::noise: return "Noise";
    // Material graph nodes (shader-graph.md 5).
    case K::shader_position: case K::shader_normal: case K::shader_uv: case K::shader_view_direction:
    case K::shader_object_info: case K::shader_particle_info: case K::shader_clone_info:
    case K::shader_bevel: return "Input";
    case K::shader_light_path: case K::shader_ray_switch: case K::shader_wireframe: return "Input";
    case K::shader_mix: case K::shader_gradient_ramp: case K::shader_levels: case K::shader_hue_saturation:
    case K::shader_color: return "Color";
    case K::shader_noise: return "Noise";
    case K::shader_mapping: return "Vector";
    case K::shader_camera_projection: return "Input";
    case K::shader_texture_coordinate: return "Input";
    case K::shader_image_texture: case K::shader_canvas_texture: case K::shader_normal_map:
    case K::shader_bump: return "Texture";
    case K::shader_flakes: return "Texture";
    case K::shader_fresnel: case K::shader_layer_weight: return "Input";
    case K::shader_checker_texture: case K::shader_brick_texture: case K::shader_gradient_texture: return "Texture";
    case K::shader_output: return "Output";
    case K::sample_field: case K::field: return "Fields";
    case K::viewer: return "Output";
    case K::fx_input: case K::fx_output: case K::fx_stage: case K::fx_merge: case K::fx_repeat_begin: case K::fx_rasterize: return "FX";
    case K::raycast: case K::roll_on_surface: case K::output_geometry:
    case K::boolean_geometry: case K::combine_geometry: case K::expand_stroke: case K::path_offset: case K::trim_curve: case K::rounding: case K::resampler: case K::subdivide: case K::reverse_curve: case K::weld: case K::bridge: case K::close_gaps: case K::cloner: case K::automata: case K::field_list: case K::effector_list: case K::symmetry: case K::blend_geometry: case K::bend: case K::modifier: return "Geometry";
    case K::primitive: return "Primitives";
    case K::string: case K::concatenate: case K::substring: case K::replace:
    case K::trim: case K::uppercase: case K::string_length: case K::to_string:
    case K::format: return "String";
    default: return "Input";
  }
}
[[nodiscard]] constexpr bool graph_has_modes(PropertyGraphNodeKind kind) noexcept {
  const auto family = graph_node_family(kind);
  for (const auto& type : kGraphNodeTypes)
    if (type.kind != kind && graph_node_family(type.kind) == family) return true;
  return false;
}
// Retain dormant inputs and their animation when switching to a smaller mode.
[[nodiscard]] constexpr std::size_t graph_storage_input_count(PropertyGraphNodeKind kind) noexcept {
  std::size_t count = 0;
  for (const auto& type : kGraphNodeTypes) if (graph_node_family(type.kind) == graph_node_family(kind))
    count = count < type.input_count ? type.input_count : count;
  return count;
}
[[nodiscard]] inline bool graph_node_uses_time(const PropertyGraphNode& node) noexcept {
  using K = PropertyGraphNodeKind;
  if (node.kind == K::trim_curve) {
    for (std::size_t port = 0; port < node.input_properties.size(); ++port)
      if (node.input_properties[port] == "trim.speed" || node.input_properties[port] == "trim.distance_speed") {
        if (graph_input(node, port)) return true;
        if (port && port - 1 < node.native_values.size())
          if (const auto* speed = std::get_if<double>(&node.native_values[port - 1]); speed && *speed != 0) return true;
      }
    return false;
  }
  // Modifier nodes pass graph time to the native kind like the hierarchy evaluator does;
  // the rigid Transform map has no time input, so animation reaches it only through its values.
  if (node.kind == K::modifier && node.native_type == "modifier.generate.transform") return false;
  // Speed Lines change per frame only through Boil or Travel (speed_lines_time_driven).
  if (node.kind == K::modifier && node.native_type == "modifier.generate.speed-lines") {
    double hold = 0, amount = 0, travel = 0;
    for (std::size_t port = 1; port < node.input_properties.size(); ++port) {
      const auto& id = node.input_properties[port];
      auto* target = id == "speed_lines.boil_hold" ? &hold : id == "speed_lines.boil_amount" ? &amount :
          id == "speed_lines.travel" ? &travel : nullptr;
      if (!target) continue;
      if (graph_input(node, port)) return true;
      if (port - 1 < node.native_values.size()) {
        if (const auto* real = std::get_if<double>(&node.native_values[port - 1])) *target = *real;
        else if (const auto* whole = std::get_if<std::int64_t>(&node.native_values[port - 1])) *target = static_cast<double>(*whole);
      }
    }
    return (hold > 0 && amount > 0) || travel != 0;
  }
  return node.kind == K::time_frame || node.kind == K::time_seconds || node.kind == K::sample_field || node.kind == K::field || node.kind == K::modifier || node.kind == K::field_list || node.kind == K::effector_list || node.kind == K::automata ||
      node.kind == K::read_at_time || node.kind == K::velocity || node.kind == K::clip_timing || graph_node_family(node.kind) == K::track_sample ||
      graph_node_family(node.kind) == K::surface_sample || node.kind == K::surface_stabilize || node.kind == K::solved_camera_sample ||
      (node.kind == K::noise && ((node.noise.use_w && node.noise.speed != 0 && !node.inputs[4]) ||
          graph_input(node, graph_noise_input_port("speed")) || graph_input(node, graph_noise_input_port("use_w"))));
}
[[nodiscard]] constexpr bool graph_has_input_values(PropertyGraphNodeKind kind) noexcept {
  const auto* type = graph_node_type(kind);
  // At Time's Time socket means "current time" when unconnected, not a literal.
  return type && type->input_count > 0 && type->has_output && kind != PropertyGraphNodeKind::read_at_time;
}
[[nodiscard]] constexpr std::size_t graph_geometry_input_count(PropertyGraphNodeKind kind) noexcept {
  using K = PropertyGraphNodeKind;
  return kind == K::bounds || kind == K::set_appearance || kind == K::expand_stroke || kind == K::path_offset || kind == K::trim_curve || kind == K::rounding || kind == K::resampler || kind == K::subdivide || kind == K::reverse_curve || kind == K::weld || kind == K::bridge || kind == K::close_gaps || kind == K::cloner || kind == K::automata || kind == K::symmetry || kind == K::bend || kind == K::modifier ? 1 :
      kind == K::boolean_geometry || kind == K::combine_geometry || kind == K::blend_geometry ? 2 : 0;
}
[[nodiscard]] constexpr bool graph_is_particle(PropertyGraphNodeKind kind) noexcept {
  return kind >= PropertyGraphNodeKind::emit_particles && kind <= PropertyGraphNodeKind::instance_particles;
}
// Material graph nodes (shader-graph.md 5): native property schemas, all settings wireable.
[[nodiscard]] constexpr bool graph_is_shader(PropertyGraphNodeKind kind) noexcept {
  return kind >= PropertyGraphNodeKind::shader_output && kind <= PropertyGraphNodeKind::shader_wireframe;
}
// Material nodes with several results: each result is its own named output socket, as in
// Blender (shader-graph.md 5.1, graph_shader_outputs). Wires from them always name one.
[[nodiscard]] constexpr bool graph_shader_named_outputs(PropertyGraphNodeKind kind) noexcept {
  using K = PropertyGraphNodeKind;
  switch (kind) {
    case K::shader_view_direction:
    case K::shader_object_info:
    case K::shader_gradient_ramp:
    case K::shader_image_texture:
    case K::shader_canvas_texture:
    case K::shader_camera_projection:
    case K::shader_layer_weight:
    case K::shader_checker_texture:
    case K::shader_brick_texture:
    case K::shader_gradient_texture:
    case K::shader_flakes:
    case K::shader_texture_coordinate:
    case K::shader_light_path:
    case K::shader_particle_info:
    case K::shader_clone_info:
    case K::shader_wireframe: return true;
    default: return false;
  }
}
[[nodiscard]] constexpr bool graph_is_native(PropertyGraphNodeKind kind) noexcept {
  return kind == PropertyGraphNodeKind::primitive || kind == PropertyGraphNodeKind::field || kind == PropertyGraphNodeKind::field_list || kind == PropertyGraphNodeKind::effector_list ||
      graph_geometry_input_count(kind) != 0 || graph_is_particle(kind) || graph_is_shader(kind);
}
[[nodiscard]] constexpr std::size_t graph_native_input_count(PropertyGraphNodeKind kind) noexcept {
  using K = PropertyGraphNodeKind;
  if (kind == K::simulate_particles) return 1;
  if (kind == K::initialize_particles || kind == K::instance_particles ||
      kind == K::collect_emitters || kind == K::particle_prototypes || kind == K::emit_particles) return 2;
  // Set Appearance takes a Selection and four value sockets beside its geometry.
  if (kind == K::set_appearance) return 6;
  // Surface Output's Normal socket has no stored value: unconnected, the geometric normal.
  // Noise's Position socket: unconnected, Position (World).
  // Texture nodes' Mapping socket: unconnected, the projection's default coordinate (5.5).
  // Bump's and Bevel's Normal socket: unconnected, the surface normal (SG-007).
  // Mapping's Vector socket: unconnected, UV0 (shader-graph.md 5.5).
  if (kind == K::shader_noise || kind == K::shader_image_texture || kind == K::shader_mapping ||
      kind == K::shader_canvas_texture || kind == K::shader_bump || kind == K::shader_bevel) return 1;
  // Surface Output's Normal and Coat Normal: unconnected, the coat keeps the surface normal.
  if (kind == K::shader_output) return 2;
  // Fresnel's and Layer Weight's Normal socket: unconnected, the surface normal. Checker,
  // Brick and Gradient Texture's Vector socket: unconnected, Generated (shader-graph.md 5.5).
  if (kind == K::shader_fresnel || kind == K::shader_layer_weight || kind == K::shader_checker_texture ||
      kind == K::shader_brick_texture || kind == K::shader_gradient_texture) return 1;
  // Flakes' Vector (unconnected, Position Object) and Normal (unconnected, the surface normal).
  if (kind == K::shader_flakes) return 2;
  return kind == PropertyGraphNodeKind::field ? 1 : graph_geometry_input_count(kind);
}
[[nodiscard]] constexpr bool graph_has_reference(PropertyGraphNodeKind kind) noexcept {
  return kind == PropertyGraphNodeKind::write_property ||
      kind == PropertyGraphNodeKind::read_authored || kind == PropertyGraphNodeKind::read_animated || kind == PropertyGraphNodeKind::read_result ||
      kind == PropertyGraphNodeKind::read_at_time;
}
// Object Properties reads that offer Geometry carry the Source Look switch
// (PropertyGraphNode::source_look); At Time has no Geometry output.
[[nodiscard]] constexpr bool graph_has_source_look(PropertyGraphNodeKind kind) noexcept {
  return kind == PropertyGraphNodeKind::read_authored || kind == PropertyGraphNodeKind::read_animated ||
      kind == PropertyGraphNodeKind::read_result;
}
[[nodiscard]] constexpr bool graph_is_raycast(PropertyGraphNodeKind kind) noexcept {
  return kind == PropertyGraphNodeKind::raycast || kind == PropertyGraphNodeKind::raycast_farthest;
}
[[nodiscard]] constexpr bool graph_is_query(PropertyGraphNodeKind kind) noexcept {
  return graph_is_raycast(kind) || kind == PropertyGraphNodeKind::sample_field || kind == PropertyGraphNodeKind::clip_timing ||
      kind == PropertyGraphNodeKind::roll_on_surface || graph_node_family(kind) == PropertyGraphNodeKind::track_sample ||
      graph_node_family(kind) == PropertyGraphNodeKind::surface_sample || kind == PropertyGraphNodeKind::surface_stabilize ||
      kind == PropertyGraphNodeKind::solved_camera_sample || graph_node_family(kind) == PropertyGraphNodeKind::landmark_sample;
}
// Property sockets and spatial queries both have an explicit target and named outputs.
[[nodiscard]] constexpr bool graph_has_target(PropertyGraphNodeKind kind) noexcept {
  return graph_has_reference(kind) || graph_is_query(kind);
}
// A node that stores an object reference: target kinds and modifiers whose native
// kind reads a document object (graph_modifier_reference).
[[nodiscard]] bool graph_node_has_target(const PropertyGraphNode&) noexcept;
[[nodiscard]] std::string_view graph_input_label(PropertyGraphNodeKind, std::size_t);
[[nodiscard]] bool graph_number_input(PropertyGraphNodeKind, std::size_t);
[[nodiscard]] bool graph_boolean_input(PropertyGraphNodeKind, std::size_t);
[[nodiscard]] bool graph_number_parameter(PropertyGraphNodeKind, std::size_t);
[[nodiscard]] bool graph_boolean_parameter(PropertyGraphNodeKind, std::size_t);
[[nodiscard]] bool graph_string_input(PropertyGraphNodeKind, std::size_t);
[[nodiscard]] bool graph_string_parameter(PropertyGraphNodeKind, std::size_t);
[[nodiscard]] bool valid_graph_string(std::string_view);
struct GraphGeometry;
using GraphGeometryPtr = std::shared_ptr<const GraphGeometry>;
struct GraphField;
using GraphFieldPtr = std::shared_ptr<const GraphField>;
struct GraphParticleRecipe;
using GraphParticleRecipePtr = std::shared_ptr<const GraphParticleRecipe>;
struct GraphPrototypeCollection;
using GraphPrototypeCollectionPtr = std::shared_ptr<const GraphPrototypeCollection>;
struct GraphParticleField;
using GraphParticleFieldPtr = std::shared_ptr<const GraphParticleField>;
struct GraphElementField;
using GraphElementFieldPtr = std::shared_ptr<const GraphElementField>;
struct GraphEffector;
using GraphEffectorPtr = std::shared_ptr<const GraphEffector>;
using GraphValue = std::variant<double, std::int64_t, bool, std::string, Point, Color, GraphGeometryPtr, GraphFieldPtr,
    SpatialPoint, GraphParticleRecipePtr, GraphPrototypeCollectionPtr, GraphParticleFieldPtr, GraphElementFieldPtr, GraphEffectorPtr>;
[[nodiscard]] GraphValue graph_noise_input_value(const PropertyGraphNode&, std::size_t);
[[nodiscard]] std::string graph_value_text(const GraphValue&);
[[nodiscard]] std::optional<GraphValue> graph_operation(const PropertyGraphNode&,
    const std::vector<GraphValue>&, double seconds, std::string& error);
[[nodiscard]] std::optional<GraphValue> graph_string_operation(PropertyGraphNodeKind,
    const std::vector<GraphValue>&, std::string& error);
[[nodiscard]] std::optional<GraphValue> graph_vector_operation(PropertyGraphNodeKind,
    const std::vector<GraphValue>&, std::string& error);
[[nodiscard]] std::string graph_boolean_property(const Uuid& tag, const Uuid& node, std::size_t port);
[[nodiscard]] std::string graph_parameter_property(const Uuid& tag, const Uuid& node, std::string_view parameter);
[[nodiscard]] std::optional<AnimationValue> graph_parameter_base(const Document&, const Uuid&, std::string_view);
// Shared sample validation, applied only to a disposable graph evaluation document.
[[nodiscard]] bool apply_graph_property_sample(Document&, const AnimationSample&);
// The checks apply_graph_property_sample makes before it writes a sample (owner, property, value,
// binding): the binding it would write through, or an empty binding when a check rejects it.
// `named` must be bind_authored_property(property). A write through the binding can still fail:
// the descriptor's own write decides.
[[nodiscard]] PropertyBinding graph_property_sample_binding(const Document&, const Uuid& owner, std::string_view property,
    const AnimationValue& value, const PropertyBinding& named, const PropertyBinding& binding = {});
[[nodiscard]] bool valid_graph_parameter(const Document&, const AnimationPropertyAddress&, const AnimationValue&);
enum class GraphResourceType { none, geometry, field };
struct GraphWriteProperty final {
  std::string id, label;
  double minimum{-100000}, maximum{100000};
  AnimationValueType type{AnimationValueType::number};
  std::string second{}; // A Vec2D socket maps atomically to two numeric channels.
  std::string group{};
  GraphResourceType resource{};
  friend bool operator==(const GraphWriteProperty&, const GraphWriteProperty&) = default;
};
inline constexpr std::string_view kGraphGeometry = "geometry";
inline constexpr std::string_view kGraphField = "field";
// Read-only Object Properties › Motion sockets: World-space motion at the object's origin
// (units/s, units/s², degrees/s, scale/s; docs/features/object-field.md).
inline constexpr std::string_view kGraphMotionVelocity = "motion.velocity";
inline constexpr std::string_view kGraphMotionSpeed = "motion.speed";
inline constexpr std::string_view kGraphMotionAcceleration = "motion.acceleration";
inline constexpr std::string_view kGraphMotionAngularVelocity = "motion.angular_velocity";
inline constexpr std::string_view kGraphMotionScaleRate = "motion.scale_rate";
[[nodiscard]] constexpr bool graph_motion_socket(std::string_view socket) noexcept { return socket.starts_with("motion."); }
[[nodiscard]] std::vector<GraphWriteProperty> graph_read_properties(const Document&, const Uuid&);
inline constexpr std::string_view kGraphPosition = "transform.position";
inline constexpr std::string_view kGraphScale = "transform.scale";
inline constexpr std::string_view kGraphOrigin = "transform.origin";
[[nodiscard]] inline std::size_t graph_input_count(const PropertyGraphNode& node) {
  return graph_is_modeling(node.kind) || node.kind == PropertyGraphNodeKind::loop_begin || node.kind == PropertyGraphNodeKind::loop_end ||
      node.kind == PropertyGraphNodeKind::set_point_position || node.kind == PropertyGraphNodeKind::geometry_property || node.kind == PropertyGraphNodeKind::group || node.kind == PropertyGraphNodeKind::group_output ||
      node.kind == PropertyGraphNodeKind::write_property || graph_is_native(node.kind)
      ? node.input_properties.size()
      // An FX filter's side inputs depend on its FX kind (fx_graph_side_inputs); its card's
      // socket rows say which of these ports exist. Parameter sockets follow the image ports.
      : node.kind == PropertyGraphNodeKind::fx_stage || node.kind == PropertyGraphNodeKind::fx_merge
      ? kFxGraphMaxInputs + node.input_properties.size()
      : graph_node_type(node.kind)->input_count;
}
// Generic modifier nodes declare extra geometry sockets ("geometry.<n>") ahead of their properties.
[[nodiscard]] inline std::size_t graph_geometry_input_count(const PropertyGraphNode& node) {
  if (node.kind != PropertyGraphNodeKind::modifier) return graph_geometry_input_count(node.kind);
  std::size_t count = 0;
  while (count < node.input_properties.size() && node.input_properties[count].starts_with("geometry.")) ++count;
  return count == 0 ? 1 : count;
}
// A Cloner's second socket takes an Effector List; Effector List items each
// own a leading Field socket ("item.<id>.field").
inline constexpr std::string_view kGraphClonerEffectors = "effectors";
// A Set Appearance node's sockets after its geometry. Selection is a Boolean, sampled per
// curve when an element expression is wired in; unwired it selects everything. The four value
// sockets replace that value of the node's first fill or stroke per curve; unwired they leave
// the fill or stroke as authored. None of them has a value on the card.
struct GraphSetAppearanceSocket final {
  std::string_view id, label, type, help;
};
inline constexpr std::string_view kGraphSetAppearanceSelection = "selection";
inline constexpr std::size_t kGraphSetAppearanceSelectionPort = 1;
inline constexpr std::size_t kGraphSetAppearanceFillColorPort = 2;
inline constexpr std::size_t kGraphSetAppearanceFillOpacityPort = 3;
inline constexpr std::size_t kGraphSetAppearanceStrokeColorPort = 4;
inline constexpr std::size_t kGraphSetAppearanceStrokeWidthPort = 5;
inline constexpr std::array<GraphSetAppearanceSocket, 5> kGraphSetAppearanceSockets{{
    {kGraphSetAppearanceSelection, "Selection", "Boolean", "NodeGraphSetAppearanceSelection"},
    {"fill_color", "Fill Color", "Color", "NodeGraphSetAppearanceFillColor"},
    {"fill_opacity", "Fill Opacity", "Number", "NodeGraphSetAppearanceFillOpacity"},
    {"stroke_color", "Stroke Color", "Color", "NodeGraphSetAppearanceStrokeColor"},
    {"stroke_width", "Stroke Width", "Number", "NodeGraphSetAppearanceStrokeWidth"},
}};
// The Set Appearance socket at input `port`, or null for the geometry input and the settings.
[[nodiscard]] constexpr const GraphSetAppearanceSocket* graph_set_appearance_socket(PropertyGraphNodeKind kind,
    std::size_t port) noexcept {
  if (kind != PropertyGraphNodeKind::set_appearance) return nullptr;
  if (port < kGraphSetAppearanceSelectionPort) return nullptr;
  const auto index = port - kGraphSetAppearanceSelectionPort;
  return index < kGraphSetAppearanceSockets.size() ? &kGraphSetAppearanceSockets[index] : nullptr;
}
[[nodiscard]] inline std::size_t graph_native_input_count(const PropertyGraphNode& node) {
  if (node.kind == PropertyGraphNodeKind::effector_list) {
    std::size_t count = 0;
    while (count < node.input_properties.size() && node.input_properties[count].size() == 47 && node.input_properties[count].starts_with("item.") &&
        node.input_properties[count].ends_with(".field")) ++count;
    return count;
  }
  if (node.kind == PropertyGraphNodeKind::cloner || node.kind == PropertyGraphNodeKind::automata)
    return node.input_properties.size() > 1 && node.input_properties[1] == kGraphClonerEffectors ? 2 : 1;
  return node.kind == PropertyGraphNodeKind::modifier ? graph_geometry_input_count(node) : graph_native_input_count(node.kind);
}
[[nodiscard]] inline std::string_view graph_input_output(const PropertyGraphNode& node, std::size_t port) {
  return port < node.input_outputs.size() ? node.input_outputs[port] : std::string_view{};
}
// Append newly available sockets without reassigning existing wired destinations.
void configure_graph_properties(const Document&, const Uuid& owner, PropertyGraphNode&);
[[nodiscard]] std::size_t graph_property_port(const PropertyGraphNode&, std::string_view);
[[nodiscard]] std::string_view graph_property_type(const GraphWriteProperty&);
[[nodiscard]] std::vector<GraphWriteProperty> graph_properties(const Document&, const Uuid&);
[[nodiscard]] std::vector<GraphWriteProperty> graph_raycast_outputs();
[[nodiscard]] std::vector<GraphWriteProperty> graph_query_outputs(PropertyGraphNodeKind);
[[nodiscard]] std::optional<GraphWriteProperty> graph_property(const Document&, const Uuid&, std::string_view);
// The graph_properties entries that `ids` (catalog ids or Vec2D components) can resolve to, in
// catalog order and with identical contents, built without the rest of the catalog.
[[nodiscard]] std::vector<GraphWriteProperty> graph_properties_for(const Document&, const Uuid&, std::span<const std::string> ids);
// A catalog socket, or one component of a Vec2D socket ("transform.position.x" as a Number):
// a component write leaves the other component and its write ownership to other writers.
[[nodiscard]] std::optional<GraphWriteProperty> graph_socket_property(std::span<const GraphWriteProperty>, std::string_view);
[[nodiscard]] std::optional<AnimationValue> graph_property_base(const Document&, const Uuid&, std::string_view);
[[nodiscard]] std::optional<GraphValue> graph_property_value(const Document&, const Uuid&, const GraphWriteProperty&);
[[nodiscard]] std::string graph_property_first(const GraphWriteProperty&);
void apply_graph_writes(Document&, const std::vector<AnimationSample>&, std::uint64_t revision,
                        const std::vector<Uuid>& changed_owners);
[[nodiscard]] std::string graph_canonical_property(const Document&, const Uuid&, std::string_view);
[[nodiscard]] bool graph_properties_overlap(const Document&, const Uuid&, std::string_view, std::string_view);
[[nodiscard]] std::vector<Uuid> graph_objects(const Document&);
[[nodiscard]] std::optional<Uuid> resolve_graph_reference(const Document&, const Uuid& owner,
                                                        const GraphObjectReference&, std::string* error = nullptr);
[[nodiscard]] std::string graph_reference_path(const GraphObjectReference&);
[[nodiscard]] std::optional<std::vector<std::string>> parse_graph_reference_path(std::string_view);
// Refuses conflicting shared selectors before changing any reference.
[[nodiscard]] bool rename_graph_references(Document&, const Uuid&, std::string_view name);
// Copies node/track identities, retaining absolute object targets and relative paths.
void renew_graph_identities(NodeGraphTag&, std::vector<AnimationTrack>&, const Uuid& owner, bool renew_tag = true,
                            bool keep_external_inputs = false);
// Independent node copies include inherited base settings and source animation.
[[nodiscard]] NodeGraphTag copy_graph_nodes(const NodeGraphTag&, std::span<const Uuid>, const Uuid& owner,
                                           std::span<const AnimationTrack>, std::vector<AnimationTrack>& copied_tracks);
[[nodiscard]] inline std::array<double, 5> graph_input_defaults(PropertyGraphNodeKind kind) {
  auto values = PropertyGraphNode{}.input_values;
  if (kind == PropertyGraphNodeKind::clamp || kind == PropertyGraphNodeKind::map_range || kind == PropertyGraphNodeKind::substring ||
      kind == PropertyGraphNodeKind::curve_map) values[1] = 0;
  if (kind == PropertyGraphNodeKind::lerp) values[2] = .5;
  if (kind == PropertyGraphNodeKind::vector2) values[1] = 0;
  if (kind == PropertyGraphNodeKind::vector3) values = {0, 0, 0, 0, 1};
  if (kind == PropertyGraphNodeKind::color) values = {1, 1, 1, 1, 1};
  if (kind == PropertyGraphNodeKind::noise) values = {0, 0, 100, 100, 0};
  if (graph_is_raycast(kind)) values = {0, 0, 0, 1000, 0};
  if (kind == PropertyGraphNodeKind::sample_field) values = {0, 0, 0, 1, 0};
  if (graph_is_vector_math(kind)) values[3] = 1;
  if (kind == PropertyGraphNodeKind::surface_stabilize) values = {0, 0, 0, 15, 0};  // Smoothing 15 source frames
  if (graph_node_family(kind) == PropertyGraphNodeKind::landmark_sample) values[0] = 1000;  // Distance (directions), px
  return values;
}

[[nodiscard]] const NodeGraphTag* node_graph(const Document&, const NodeGraphRef&) noexcept;
[[nodiscard]] NodeGraphTag* mutable_node_graph(Document&, const NodeGraphRef&);
// The node with an id, and the node that owns the settings an instance node shares.
template <class G> requires std::same_as<std::remove_const_t<G>, NodeGraphTag>
[[nodiscard]] match_const_t<G, PropertyGraphNode>* graph_node(G& graph, const Uuid& id) noexcept {
  const auto it = std::ranges::find(graph.nodes, id, &PropertyGraphNode::id);
  return it == graph.nodes.end() ? nullptr : &*it;
}
template <class G> requires std::same_as<std::remove_const_t<G>, NodeGraphTag>
[[nodiscard]] match_const_t<G, PropertyGraphNode>* graph_node_settings(G& graph, const Uuid& id) noexcept {
  auto* node = graph_node(graph, id);
  for (std::size_t depth = 0; node && depth < graph.nodes.size() && !node->settings_source.empty(); ++depth)
    node = graph_node(graph, node->settings_source);
  return node && node->settings_source.empty() ? node : nullptr;
}
[[nodiscard]] NodeGraphTag resolved_graph_settings(const NodeGraphTag&);
// The source tag of a linked graph instance (the graph itself otherwise); null when missing.
[[nodiscard]] const NodeGraphTag* graph_instance_source(const Document&, const NodeGraphTag&) noexcept;
[[nodiscard]] std::string graph_enabled_property(const Uuid& tag);
[[nodiscard]] std::string graph_number_property(const Uuid& tag, const Uuid& node);
[[nodiscard]] std::string graph_input_property(const Uuid& tag, const Uuid& node, std::size_t port);
[[nodiscard]] bool valid_node_graph(const NodeGraphTag&) noexcept;
[[nodiscard]] bool same_graph_program(const NodeGraphTag&, const NodeGraphTag&);

struct GraphDiagnostic final {
  NodeGraphRef graph;
  Uuid node;
  std::string message;
};
// A published write a Write input takes directly from the matching Solved Camera Sample socket
// (solved_camera.hpp: the camera channel that socket drives). Its fields show this result, read-only,
// instead of the base value every other graph-driven field edits (animation_key_button.cpp).
// `applied`: the sample publishes a solved camera on the frame (off: the camera's own values pass
// through); `held`: Hold supplies the nearest solved frame's camera.
struct GraphSolvedWrite final {
  Uuid owner;
  std::string property;
  Uuid tracker;
  bool applied{}, held{};
};
struct GraphEvaluation final {
  std::vector<AnimationSample> writes;
  // FX Graph values (docs/features/fx-graph.md, section 15): the FX parameters an FX Graph
  // drives for one object carrying its Style. The sample's owner is the Style definition;
  // they are applied to that object's evaluated FX only (resolve_style_effects).
  struct FxOverride final {
    Uuid object;
    AnimationSample sample;
  };
  std::vector<FxOverride> fx_overrides;
  std::vector<GraphSolvedWrite> solved_writes;  // the subset of `writes` a Solved Camera Sample feeds
  std::unordered_map<std::string, GraphGeometryPtr> geometry;
  // The geometry wired into each Rasterize node (procedural-materials.md 4.1), keyed by
  // graph_rasterize_key(owner, node). Unchanged geometry keeps its pointer.
  std::unordered_map<std::string, GraphGeometryPtr> rasterized;
  // The Field wired into each FX node's Field socket (procedural-materials.md, MAT-012),
  // keyed by graph_fx_field_key(owner, member, field).
  std::unordered_map<std::string, GraphFieldPtr> fx_fields;
  std::unordered_map<std::string, GraphParticleRecipePtr> particles;
  std::vector<GraphDiagnostic> diagnostics;
  struct Inspection { NodeGraphRef graph; Uuid node; std::optional<GraphValue> value; std::string socket{}; };
  std::vector<Inspection> order;
  // Preview sinks never publish document writes or replace Geometry Output.
  std::vector<Inspection> viewers;
  std::size_t operations{}, cache_hits{}, topology_compiles{};
  double duration_ms{};
  // An Image Trace of a graph image is still tracing (procedural-materials.md 4.3): it shows its
  // previous result, so the frame is not final.
  bool pending{};
};
[[nodiscard]] inline std::string graph_rasterize_key(const Uuid& owner, const Uuid& node) {
  return owner.text() + ':' + node.text();
}
// Gives an evaluation copy its objects' FX Graph values (GraphEvaluation::fx_overrides,
// fx_graph.hpp), replacing any it held.
void apply_fx_graph_overrides(Document&, std::span<const GraphEvaluation::FxOverride>);
struct GraphNodeRef {
  NodeGraphRef graph; Uuid node; std::string socket{};
  friend bool operator==(const GraphNodeRef&, const GraphNodeRef&) = default;
};
namespace detail {
struct GraphProgramIndex;
// The engine's dense index of a compiled program (src/evaluation/node_graph_program.hpp). It
// belongs to the cache object it was built in: a copied or moved cache starts without one and
// rebuilds it on its next pass, and a moved-from cache drops its own.
class GraphProgramIndexHandle final {
 public:
  GraphProgramIndexHandle() noexcept;
  ~GraphProgramIndexHandle();
  GraphProgramIndexHandle(const GraphProgramIndexHandle&) noexcept;
  GraphProgramIndexHandle& operator=(const GraphProgramIndexHandle&) noexcept;
  GraphProgramIndexHandle(GraphProgramIndexHandle&&) noexcept;
  GraphProgramIndexHandle& operator=(GraphProgramIndexHandle&&) noexcept;
  [[nodiscard]] GraphProgramIndex& get();
  void reset() noexcept;
  // Heap bytes the index retains (capacities; a held authored document counts as one Document,
  // since it shares its stores with that document).
  [[nodiscard]] std::size_t bytes() const noexcept;
 private:
  std::unique_ptr<GraphProgramIndex> index_;
};
}  // namespace detail
// One bounded last-value cache per evaluation consumer; it is never part of authored intent and
// layout is absent from its keys. Between passes it borrows only `Expansion::source`: a tag in the
// storage the last pass's evaluated and authored documents shared, kept alive by the index's copy
// of that authored document.
struct GraphTrailState;
struct GraphAutomataState;
struct GraphEvaluationCache final {
  static constexpr std::size_t limit = 4096;
  struct ProgramNode {
    NodeGraphRef graph;
    Uuid node;
    PropertyGraphNodeKind kind;
    std::vector<std::optional<Uuid>> inputs;
    GraphObjectReference reference;
    std::vector<std::string> input_outputs, input_properties;
    std::optional<Uuid> target;
    std::vector<GraphWriteProperty> properties;
    std::string error;
    friend bool operator==(const ProgramNode&, const ProgramNode&) = default;
  };
  // A published socket and its channels' bindings, compiled with the program.
  struct Writer { std::size_t node{}, port{}; GraphWriteProperty property; PropertyBinding first{}, second{}; };
  struct Value {
    PropertyGraphNode parameters;
    std::vector<GraphValue> inputs;
    double seconds{};
    std::optional<GraphValue> result;
    std::string error;
    GeometryEvaluationContext geometry_context;
  };
  // Group expansion is a pure function of the graph tag and the Node Group definitions it looks up:
  // an entry is reused while its tag compares equal and each definition keeps the version it was
  // expanded with. A definition snapshot (or its absence) gets a new version whenever it differs.
  // `origins` holds, per node of `graph`, the authored node (and group socket) it stands for;
  // `generation` is new whenever the entry is rebuilt and `pass` names the last pass that used it.
  // `source` is the evaluated document's tag the entry matched in pass `source_pass` when that tag
  // was the authored document's own (shared) storage, which the engine's index then keeps alive.
  struct Expansion {
    NodeGraphTag authored;
    std::vector<std::pair<Uuid, std::uint64_t>> definitions;
    NodeGraphTag graph;
    std::vector<std::optional<GraphNodeRef>> origins;
    std::vector<GraphDiagnostic> diagnostics;
    std::uint64_t generation{}, pass{};
    const NodeGraphTag* source{};
    std::uint64_t source_pass{};
  };
  struct Definition { std::optional<NodeGraphTag> snapshot; std::uint64_t version{}; };
  Uuid document;
  std::vector<ProgramNode> program;
  std::vector<Writer> writers;
  std::unordered_map<std::string, std::vector<std::size_t>> destinations;
  std::unordered_map<std::string, Value> values;
  std::unordered_map<std::string, Expansion> expansions;  // by owner, tag and occurrence
  std::unordered_map<Uuid, Definition> definitions;
  std::uint64_t definition_versions{}, expansion_generations{}, passes{};
  detail::GraphProgramIndexHandle index;
  // Trail node history (GraphTrailState), released with this cache.
  std::shared_ptr<GraphTrailState> trail;
  // Automata node populations (GraphAutomataState), released with this cache.
  std::shared_ptr<GraphAutomataState> automata;
  // Renders and traces the images Image Trace nodes read (procedural-materials.md 4.3) off the
  // evaluation thread; empty where no renderer is attached. Kept when the cache resets.
  std::function<RenderedImageResult(const RenderedImageRequest&)> rendered_images;
};
// Transient editor inspection, never serialized or included in document history.
struct GraphViewportPreview final {
  GraphNodeRef node;
  std::optional<GraphValue> value;
  // The geometry at the node's first input (a Transform node's pivot reads its bounds), and
  // the other nodes selected with it, whose same settings its canvas handles edit too.
  std::optional<GraphValue> input;
  std::vector<Uuid> selected;
  std::uint64_t generation{};
  GraphEvaluationCache cache;
};
struct EvalContext;
class DataTableSnapshot;
// Input must already contain animation samples. Writes are disposable overlays.
// The context's local space is document space; each node receives its owner's frame.
// `outer`, when given, is the evaluation the graphs run in (nested captures inherit its chains).
[[nodiscard]] GraphEvaluation evaluate_node_graphs(const Document&, double frame, const Document* authored = nullptr,
    GraphEvaluationCache* cache = nullptr, std::span<const GraphNodeRef> inspected = {},
    const GeometryEvaluationContext& context = {},
    const std::function<bool(const Uuid&)>& include_owner = {},
    const ImagePixelResolver& images = {}, const SoundAudioResolver& audio = {},
    std::int64_t preview_iteration = -1, std::stop_token cancellation = {},
    const EvalContext* outer = nullptr, const DataTableSnapshot* data_tables = nullptr);
} // namespace vecto::core
