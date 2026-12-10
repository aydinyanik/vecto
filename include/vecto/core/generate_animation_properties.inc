// Parameters of existing procedural objects; object kind and source topology
// are structural edits. Mode-dependent values remain valid dormant channels.
#define VECTO_PARTICLE_ANIM_false VECTO_PARAMETER_NUMBER
#define VECTO_PARTICLE_ANIM_true VECTO_PARAMETER_INTEGER
#define VECTO_PARTICLE_NUMBER(M, L, LOW, HIGH, D, I) VECTO_PARTICLE_ANIM_##I("particle." #M, particles.M, LOW, HIGH, kind == Kind::particle_system)
#include "vecto/core/particle_numbers.inc"
#undef VECTO_PARTICLE_NUMBER
#undef VECTO_PARTICLE_ANIM_false
#undef VECTO_PARTICLE_ANIM_true
#define VECTO_PARTICLE_CHOICE(M, L, T, D, ...) VECTO_PARAMETER_CHOICE("particle." #M, particles.M, particle_##M##_name, parse_particle_##M, kind == Kind::particle_system)
#include "vecto/core/particle_choices.inc"
#undef VECTO_PARTICLE_CHOICE
VECTO_PARAMETER_BOOL("particle.emission_enabled", particles.emission_enabled, kind == Kind::particle_system)
VECTO_PARAMETER_BOOL("particle.particle_collisions", particles.particle_collisions, kind == Kind::particle_system)
VECTO_PARAMETER_BOOL("particle.use_document_gravity", particles.use_document_gravity, kind == Kind::particle_system)
VECTO_PARAMETER_CHOICE("trail.trace", trail.trace, trail_trace_name, parse_trail_trace, kind == Kind::trail)
VECTO_PARAMETER_CHOICE("trail.length_mode", trail.length_mode, trail_length_mode_name, parse_trail_length_mode, kind == Kind::trail)
VECTO_PARAMETER_CHOICE("trail.remap_by", trail.remap_by, trail_remap_by_name, parse_trail_remap_by, kind == Kind::trail)
VECTO_PARAMETER_BOOL("trail.retract_at_rest", trail.retract_at_rest, kind == Kind::trail)
VECTO_PARAMETER_BOOL("trail.limit_speed_distance", trail.limit_speed_distance, kind == Kind::trail)
#define VECTO_TRAIL_NUMBER(M, L, LOW, HIGH, D) VECTO_PARAMETER_NUMBER("trail." #M, trail.M, LOW, HIGH, kind == Kind::trail)
#include "vecto/core/trail_numbers.inc"
#undef VECTO_TRAIL_NUMBER
VECTO_PARAMETER_CHOICE("image_trace.mode", image_trace.mode, image_trace_mode_name, parse_image_trace_mode, kind == Kind::image_trace)
VECTO_PARAMETER_BOOL("image_trace.ignore_white", image_trace.ignore_white, kind == Kind::image_trace)
#define VECTO_TRACE_ANIM_false VECTO_PARAMETER_NUMBER
#define VECTO_TRACE_ANIM_true VECTO_PARAMETER_INTEGER
#define VECTO_TRACE_NUMBER(M, L, LOW, HIGH, D, I) VECTO_TRACE_ANIM_##I("image_trace." #M, image_trace.M, LOW, HIGH, kind == Kind::image_trace)
#include "vecto/core/image_trace_properties.inc"
#undef VECTO_TRACE_NUMBER
#undef VECTO_TRACE_ANIM_false
#undef VECTO_TRACE_ANIM_true
VECTO_PARAMETER_CHOICE("maze.algorithm", maze.algorithm, maze_algorithm_name, parse_maze_algorithm, kind == Kind::maze)
VECTO_PARAMETER_CHOICE("maze.layout", maze.layout, maze_layout_name, parse_maze_layout, kind == Kind::maze)
VECTO_PARAMETER_CHOICE("maze.cut_mode", maze.cut_mode, maze_cut_mode_name, parse_maze_cut_mode, kind == Kind::maze)
VECTO_PARAMETER_BOOL("maze.automatic_openings", maze.automatic_openings, kind == Kind::maze)
VECTO_PARAMETER_BOOL("maze.show_solution", maze.show_solution, kind == Kind::maze)
#define VECTO_MAZE_ANIM_false VECTO_PARAMETER_NUMBER
#define VECTO_MAZE_ANIM_true VECTO_PARAMETER_INTEGER
#define VECTO_MAZE_NUMBER(M, L, LOW, HIGH, D, I) VECTO_MAZE_ANIM_##I("maze." #M, maze.M, LOW, HIGH, kind == Kind::maze)
#include "vecto/core/maze_numbers.inc"
#undef VECTO_MAZE_NUMBER
#undef VECTO_MAZE_ANIM_false
#undef VECTO_MAZE_ANIM_true
#define VECTO_PUZZLE_ANIM_false VECTO_PARAMETER_NUMBER
#define VECTO_PUZZLE_ANIM_true VECTO_PARAMETER_INTEGER
#define VECTO_PUZZLE_NUMBER(M, L, LOW, HIGH, I) VECTO_PUZZLE_ANIM_##I("puzzle." #M, puzzle.M, LOW, HIGH, kind == Kind::puzzle)
VECTO_PUZZLE_NUMBERS(VECTO_PUZZLE_NUMBER)
#undef VECTO_PUZZLE_NUMBER
#undef VECTO_PUZZLE_ANIM_false
#undef VECTO_PUZZLE_ANIM_true
#define VECTO_PUZZLE_CHOICE(M, L, N)   VECTO_PARAMETER_CHOICE("puzzle." #M, puzzle.M, puzzle_##M##_name, parse_puzzle_##M, kind == Kind::puzzle)
VECTO_PUZZLE_CHOICES(VECTO_PUZZLE_CHOICE)
#undef VECTO_PUZZLE_CHOICE
VECTO_PARAMETER_BOOL("puzzle.inset_border", puzzle.inset_border, kind == Kind::puzzle)
VECTO_PARAMETER_INTEGER("repeat.iterations", repeat.iterations, 1, kMaximumRepeatIterations, kind == Kind::repeat)
VECTO_PARAMETER_CHOICE("repeat.mode", repeat.mode, repeat_mode_name, parse_repeat_mode, kind == Kind::repeat)
VECTO_PARAMETER_CHOICE("repeat.output", repeat.output, repeat_output_name, parse_repeat_output, kind == Kind::repeat)
VECTO_PARAMETER_BOOL("repeat.include_source", repeat.include_source, kind == Kind::repeat)
VECTO_PARAMETER_CHOICE("repeat.draw_order", repeat.draw_order, repeat_draw_order_name, parse_repeat_draw_order, kind == Kind::repeat)
#define VECTO_TRANSFORM_MODIFIER_ANIMATION(M, L, LOW, HIGH, D) \
  VECTO_PARAMETER_NUMBER("transform_modifier." #M, transform_modifier.M, LOW, HIGH, kind == Kind::transform)
VECTO_TRANSFORM_MODIFIER_NUMBERS(VECTO_TRANSFORM_MODIFIER_ANIMATION)
#undef VECTO_TRANSFORM_MODIFIER_ANIMATION
VECTO_PARAMETER_BOOL("transform_modifier.uniform_scale", transform_modifier.uniform_scale, kind == Kind::transform)
VECTO_PARAMETER_CHOICE("transform_modifier.pivot_mode", transform_modifier.pivot_mode, transform_modifier_pivot_name, parse_transform_modifier_pivot, kind == Kind::transform)
VECTO_PARAMETER_CHOICE(kGenerateDrawOrder, draw_order, generated_draw_order_name, parse_generated_draw_order, generates_ordered_members(kind))
VECTO_PARAMETER_INTEGER(kGenerateDrawOrderSeed, draw_order_seed, 0, kGeneratedDrawOrderSeedMaximum, generates_ordered_members(kind))
// One entry per range: descriptor bounds are constant per entry.
VECTO_PARAMETER_NUMBER(kGenerateDistance, distance, -limit, limit, kind == Kind::path_offset)
VECTO_PARAMETER_NUMBER(kOverlapTrimGap, distance, 0.0, limit, kind == Kind::overlap_trim)
VECTO_PARAMETER_NUMBER(kGenerateDistance, distance, positive, limit, kind == Kind::sdf_blend || kind == Kind::extrude)
VECTO_PARAMETER_CHOICE(kGenerateLineJoin, line_join, generate_line_join_name, parse_generate_line_join, kind == Kind::path_offset || kind == Kind::path_outline)
VECTO_PARAMETER_CHOICE(kOutlineMode, outline_mode, outline_output_mode_name, parse_outline_output_mode, kind == Kind::path_outline)
VECTO_PARAMETER_BOOL(kOutlineSeparated, separated, kind == Kind::path_outline)
VECTO_PARAMETER_CHOICE(kOutlineAlignment, alignment, outline_alignment_name, parse_outline_alignment, kind == Kind::path_outline)
VECTO_PARAMETER_NUMBER(kOutlineOffset, outline_offset, -limit, limit, kind == Kind::path_outline)
VECTO_PARAMETER_NUMBER(kOutlineWidth, outline_width, 0.0, limit, kind == Kind::path_outline)
VECTO_PARAMETER_NUMBER(kGenerateStrength, strength, 0.0, 100.0, kind == Kind::sdf_blend)
VECTO_PARAMETER_NUMBER(kExtrudeDirection, direction, -limit, limit, kind == Kind::extrude)
VECTO_PARAMETER_BOOL(kExtrudeShowSides, extrude_show_sides, kind == Kind::extrude)
VECTO_PARAMETER_BOOL(kExtrudeShowRear, extrude_show_rear, kind == Kind::extrude)
VECTO_PARAMETER_CHOICE(kExtrudeProjection, projection, extrude_projection_name, parse_extrude_projection, kind == Kind::extrude)
VECTO_PARAMETER_NUMBER(kExtrudeVanishingX, vanishing_point.x, -limit, limit, kind == Kind::extrude)
VECTO_PARAMETER_NUMBER(kExtrudeVanishingY, vanishing_point.y, -limit, limit, kind == Kind::extrude)
VECTO_PARAMETER_NUMBER(kExtrudeFocalLength, focal_length, positive, limit, kind == Kind::extrude)
VECTO_PARAMETER_CHOICE(kGridPattern, grid_pattern, grid_split_pattern_name, parse_grid_split_pattern, kind == Kind::grid_split)
VECTO_PARAMETER_CHOICE(kGridOutput, grid_output, grid_split_output_name, parse_grid_split_output, kind == Kind::grid_split)
VECTO_PARAMETER_CHOICE(kGridFit, grid_fit, grid_split_fit_name, parse_grid_split_fit, kind == Kind::grid_split)
VECTO_PARAMETER_INTEGER(kGridDepth, grid_depth, 0, kMaximumGridDepth, kind == Kind::grid_split)
VECTO_PARAMETER_NUMBER(kGridMinCellSize, grid_min_cell_size, 1.0, limit, kind == Kind::grid_split)
VECTO_PARAMETER_NUMBER(kGridDetail, grid_detail, 0.0, 1.0, kind == Kind::grid_split)
VECTO_PARAMETER_NUMBER(kGridSplitBias, grid_split_bias, 0.0, 1.0, kind == Kind::grid_split)
VECTO_PARAMETER_NUMBER(kGridSplitProgress, grid_split_progress, 0.0, 1.0, kind == Kind::grid_split)
VECTO_PARAMETER_INTEGER(kGridColumns, columns, 1, 256, kind == Kind::grid_split)
VECTO_PARAMETER_INTEGER(kGridRows, rows, 1, 256, kind == Kind::grid_split)
VECTO_PARAMETER_NUMBER(kGridWidth, grid_width, positive, limit, kind == Kind::grid_split)
VECTO_PARAMETER_NUMBER(kGridHeight, grid_height, positive, limit, kind == Kind::grid_split)
VECTO_PARAMETER_INTEGER(kGridSeed, seed, 0, UINT32_MAX, kind == Kind::grid_split)
VECTO_PARAMETER_NUMBER(kGridRandomOffsetX, random_offset.x, -limit, limit, kind == Kind::grid_split)
VECTO_PARAMETER_NUMBER(kGridRandomOffsetY, random_offset.y, -limit, limit, kind == Kind::grid_split)
VECTO_PARAMETER_NUMBER(kGridRandomScale, random_scale, 0.0, limit, kind == Kind::grid_split)
VECTO_PARAMETER_NUMBER(kGridRandomScaleBias, random_scale_bias, -1.0, 1.0, kind == Kind::grid_split)
VECTO_PARAMETER_NUMBER(kGridRandomRotation, random_rotation, -limit, limit, kind == Kind::grid_split)
VECTO_PARAMETER_NUMBER(kRoundingRadius, radius, 0.0, limit, kind == Kind::rounding)
VECTO_PARAMETER_BOOL(kRoundingSharedLimit, shared_limit, kind == Kind::rounding)
VECTO_PARAMETER_NUMBER(kVertexBevelRadius, vertex_bevel.radius, 0.0, 1e6, kind == Kind::vertex_bevel)
VECTO_PARAMETER_NUMBER(kVertexBevelMinimumAngle, vertex_bevel.minimum_angle, 0.0, 180.0, kind == Kind::vertex_bevel)
VECTO_PARAMETER_NUMBER(kVertexBevelMaximumAngle, vertex_bevel.maximum_angle, 0.0, 180.0, kind == Kind::vertex_bevel)
VECTO_PARAMETER_NUMBER(kVertexBevelPatchBias, vertex_bevel.patch_bias, -1.0, 1.0, kind == Kind::vertex_bevel)
VECTO_PARAMETER_CHOICE(kVertexBevelStyle, vertex_bevel.style, vertex_bevel_style_name, parse_vertex_bevel_style, kind == Kind::vertex_bevel)
VECTO_PARAMETER_CHOICE(kBezierHandlesAnchorShape, bezier_handles.anchor_shape, marker_shape_name, parse_marker_shape, kind == Kind::bezier_handles)
VECTO_PARAMETER_NUMBER(kBezierHandlesAnchorSize, bezier_handles.anchor_size, 0.0, kBezierHandlesMaximumSize, kind == Kind::bezier_handles)
VECTO_PARAMETER_CHOICE(kBezierHandlesHandleShape, bezier_handles.handle_shape, marker_shape_name, parse_marker_shape, kind == Kind::bezier_handles)
VECTO_PARAMETER_NUMBER(kBezierHandlesHandleSize, bezier_handles.handle_size, 0.0, kBezierHandlesMaximumSize, kind == Kind::bezier_handles)
VECTO_PARAMETER_NUMBER(kBezierHandlesTangentLength, bezier_handles.tangent_length, 0.0, kBezierHandlesMaximumLength, kind == Kind::bezier_handles)
VECTO_PARAMETER_NUMBER(kBezierHandlesRotation, bezier_handles.rotation, -limit, limit, kind == Kind::bezier_handles)
VECTO_PARAMETER_BOOL(kBezierHandlesShowSource, bezier_handles.show_source, kind == Kind::bezier_handles)
VECTO_PARAMETER_BOOL(kBezierHandlesAlignToPath, bezier_handles.align_to_path, kind == Kind::bezier_handles)
VECTO_PARAMETER_BOOL(kBezierHandlesFlipDirection, bezier_handles.flip_direction, kind == Kind::bezier_handles)
VECTO_PARAMETER_NUMBER(kSymmetryCenterX, symmetry_center.x, -limit, limit, kind == Kind::symmetry)
VECTO_PARAMETER_NUMBER(kSymmetryCenterY, symmetry_center.y, -limit, limit, kind == Kind::symmetry)
VECTO_PARAMETER_INTEGER(kSymmetryAxes, symmetry_axes, 1, 16, kind == Kind::symmetry)
VECTO_PARAMETER_NUMBER(kSymmetryAngle, symmetry_angle, -limit, limit, kind == Kind::symmetry)
VECTO_PARAMETER_CHOICE(kSymmetryPattern, symmetry_pattern, symmetry_pattern_name, parse_symmetry_pattern, kind == Kind::symmetry)
VECTO_PARAMETER_BOOL(kSymmetryTrimOverlap, symmetry_trim_overlap, kind == Kind::symmetry)
VECTO_PARAMETER_INTEGER(kSubdivideDivisions, subdivisions, 2, 256, kind == Kind::subdivide)
VECTO_PARAMETER_NUMBER(kSegmentizeLength, segment_length, positive, limit, kind == Kind::segmentize)
VECTO_PARAMETER_CHOICE(kInterpolateMode, interpolate.mode, curve_interpolation_name, parse_curve_interpolation, kind == Kind::interpolate)
VECTO_PARAMETER_NUMBER(kInterpolateTension, interpolate.tension, 0.0, 100.0, kind == Kind::interpolate)
VECTO_PARAMETER_NUMBER(kInterpolateStrength, interpolate.strength, 0.0, 100.0, kind == Kind::interpolate)
VECTO_PARAMETER_CHOICE(kResampleInterpolation, interpolation.mode, curve_interpolation_name, parse_curve_interpolation, kind == Kind::resampler)
VECTO_PARAMETER_NUMBER(kResampleTension, interpolation.tension, 0.0, 100.0, kind == Kind::resampler)
VECTO_PARAMETER_CHOICE(kSubdivideInterpolation, interpolation.mode, curve_interpolation_name, parse_curve_interpolation, kind == Kind::subdivide)
VECTO_PARAMETER_NUMBER(kSubdivideTension, interpolation.tension, 0.0, 100.0, kind == Kind::subdivide)
VECTO_PARAMETER_CHOICE(kSegmentizeInterpolation, interpolation.mode, curve_interpolation_name, parse_curve_interpolation, kind == Kind::segmentize)
VECTO_PARAMETER_NUMBER(kSegmentizeTension, interpolation.tension, 0.0, 100.0, kind == Kind::segmentize)
VECTO_PARAMETER_NUMBER(kWeldDistance, weld_distance, positive, limit, kind == Kind::weld)
VECTO_PARAMETER_NUMBER(kBridgeMaximumDistance, bridge_max_distance, positive, limit, kind == Kind::bridge)
VECTO_PARAMETER_NUMBER(kBridgeCurvature, bridge_curvature, -1.0, 1.0, kind == Kind::bridge)
VECTO_PARAMETER_NUMBER(kCloseGapsDistance, close_gap_distance, positive, limit, kind == Kind::close_gaps)
VECTO_PARAMETER_BOOL(kCloseGapsSmooth, close_gap_smooth, kind == Kind::close_gaps)
VECTO_PARAMETER_INTEGER(kTriangulateTargetCount, target_triangles, 1, 256, kind == Kind::triangulate)
VECTO_PARAMETER_NUMBER(kDelaunayDensity, delaunay_density, 0.01, 1.0, kind == Kind::delaunay)
VECTO_PARAMETER_NUMBER(kConnectMaximumDistance, connect_max_distance, positive, kMaximumConnectNearestDistance, kind == Kind::connect_nearest)
VECTO_PARAMETER_INTEGER(kConnectLinks, connect_links, 1, kMaximumConnectNearestLinks, kind == Kind::connect_nearest)
// Packing uses integral Step channels for count/seed despite double storage.
#define VECTO_PACK_false VECTO_PARAMETER_NUMBER
#define VECTO_PACK_true VECTO_PARAMETER_INTEGER
#define VECTO_PACK_NUMBER(ID, MEMBER, LABEL, LOW, HIGH, DEFAULT, INTEGER) \
  VECTO_PACK_##INTEGER("packing." ID, packing.MEMBER, LOW, HIGH, kind == Kind::packing)
#include "vecto/core/packing_properties.inc"
#undef VECTO_PACK_NUMBER
#undef VECTO_PACK_false
#undef VECTO_PACK_true
VECTO_PARAMETER_BOOL("packing.fixed_layout", packing.fixed_layout, kind == Kind::packing)
