#pragma once
// The node kinds of every graph (node graphs, FX Graphs, Material graphs). Only code that names
// a kind includes this: document_primitives.hpp declares the enum opaquely, so adding a kind
// rebuilds the graph code, not everything that includes document.hpp.
#include <cstdint>

namespace vecto::core {

enum class PropertyGraphNodeKind : std::uint8_t {
  number, time_frame, time_seconds, time_fps,
  add, subtract, multiply, divide, write_property,
  read_authored, read_animated, read_result,
  minimum, maximum, absolute, negate, power, square_root, floor, ceil, round,
  modulo, sine, cosine, clamp, lerp, map_range,
  integer, boolean, geometry_output, vector2, color, vector_x, vector_y,
  color_red, color_green, color_blue, color_alpha, equal, less, greater,
  logical_and, logical_or, logical_not, select, to_number, to_integer,
  to_boolean, degrees_to_radians, radians_to_degrees, noise,
  string, concatenate, substring, replace, trim, uppercase, lowercase, string_length,
  to_string, format, raycast, raycast_farthest, sample_field, field, primitive, output_geometry, viewer,
  vector_add, vector_subtract, vector_multiply, vector_divide, vector_multiply_add,
  vector_cross, vector_project, vector_reflect, vector_refract, vector_faceforward,
  vector_dot, vector_distance, vector_length, vector_scale, vector_normalize,
  vector_absolute, vector_power, vector_sign, vector_minimum, vector_maximum,
  vector_round, vector_floor, vector_ceil, vector_fraction, vector_modulo,
  vector_wrap, vector_snap, vector_sine, vector_cosine, vector_tangent,
  boolean_geometry, combine_geometry, expand_stroke, path_offset, trim_curve, rounding, resampler, subdivide, reverse_curve, weld, bridge, close_gaps, cloner, symmetry, blend_geometry, bend,
  group, group_input, group_output, group_value,
  vector3, vector3_x, vector3_y, vector3_z,
  emit_particles, collect_emitters, particle_prototypes, initialize_particles,
  simulate_particles, particle_attribute, instance_particles, output_particles,
  read_at_time, curve_map, clip_timing, roll_on_surface,
  loop_begin, loop_end, set_point_position, geometry_property, bounds,
  // Track Sample (motion tracking query), one mode per output coordinate space.
  track_sample, track_sample_local, track_sample_artboard, track_sample_footage, track_sample_source,
  // Surface Sample (planar track query: four corners), one mode per output coordinate space.
  surface_sample, surface_sample_local, surface_sample_artboard, surface_sample_footage, surface_sample_source,
  // Surface Stabilize (perspective stabilization of the footage a surface is tracked on).
  surface_stabilize,
  // Solved Camera Sample (a Motion Tracker's camera solve as native camera values; solved_camera.hpp).
  solved_camera_sample,
  // Landmark Sample (a reconstructed landmark's 3-D position in the aligned scene; node_graph_landmark.hpp).
  landmark_sample, landmark_sample_artboard,
  create_points, append_points, points_to_curve, set_positions, point_context,
  store_named_attribute, read_named_attribute, remove_named_attribute,
  bezier_segment, set_handle_position, set_handle_type, set_curve_closed,
  delete_elements, separate_geometry, duplicate_elements, sort_elements,
  sample_at_index, sample_nearest, sample_curve, curve_parameter, curve_length, anchor_info, shape_info,
  geometry_proximity, points_in_radius, geometry_raycast, random_value, connect_neighbors, velocity,
  instance_on_points, transform_instances, realize_instances, modifier, field_list, effector_list, automata,
  // FX Graph image nodes (fx_graph.hpp): the container's input, its result, one filter, and Merge.
  fx_input, fx_output, fx_stage, fx_merge,
  // Repeat Begin: opens an FX Graph Repeat zone closed by a Repeat End member (fx_repeat).
  fx_repeat_begin,
  // Rasterize (object graphs, procedural-materials.md 4.1): draws the geometry wired into its
  // one input with its member's fills; a member node like fx_stage.
  fx_rasterize,
  // Set Appearance (node-graphs.md): marks the geometry wired into it to be drawn with its
  // member's fills and strokes. A native geometry node that also owns a member.
  set_appearance,
  // Material graph nodes (shader-graph.md 5): legal only in a document Material's graph,
  // where they compile to a shader program. Keep them contiguous (graph_is_shader).
  shader_output, shader_position, shader_normal, shader_uv, shader_view_direction,
  shader_object_info, shader_mix, shader_gradient_ramp, shader_levels, shader_hue_saturation, shader_noise, shader_color,
  shader_image_texture, shader_canvas_texture, shader_mapping, shader_camera_projection, shader_normal_map, shader_bump, shader_bevel,
  shader_fresnel, shader_layer_weight, shader_checker_texture, shader_brick_texture, shader_gradient_texture,
  shader_flakes, shader_texture_coordinate, shader_light_path, shader_ray_switch, shader_particle_info,
  shader_clone_info, shader_wireframe,
  // Data Sources (data-sources.md 8.4): Data Table reads one cell; Text to Choice maps text to
  // an enum choice. Kept after the Material block so graph_is_shader stays one range.
  data_table, text_to_choice
};

}  // namespace vecto::core
