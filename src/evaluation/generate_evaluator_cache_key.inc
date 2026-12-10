std::size_t segment_count(const CanonicalPath& path) {
  return static_cast<std::size_t>(std::ranges::count_if(
      path.elements, [](const PathElement& element) {
        return element.verb != PathVerb::move && element.verb != PathVerb::close;
      }));
}

ContentFingerprint generate_cache_key(const GenerateModifierIntent& generate,
                               const std::vector<DrawItem>& items,
                               std::span<const Point> additional_points,
                               AffineTransform generate_inverse,
                                EvaluationQuality quality, double time_seconds) {
  ContentHasher stream;
  stream << generate.id.text();
  if (generate.kind == GenerateModifierKind::flow_trails &&
      generate.trail_noise.mapping == ScalarNoiseMapping::canvas)
    stream << std::hexfloat << generate_inverse.a << '|' << generate_inverse.b << '|'
           << generate_inverse.c << '|' << generate_inverse.d << '|'
           << generate_inverse.tx << '|' << generate_inverse.ty << '|';
  stream << static_cast<unsigned>(generate.kind) << '|'
         << static_cast<unsigned>(quality) << '|' << std::hexfloat
         << generate.distance << '|' << static_cast<unsigned>(generate.line_join) << '|'
         << static_cast<unsigned>(generate.outline_mode) << '|' << generate.separated << '|'
         << static_cast<unsigned>(generate.alignment) << '|' << generate.outline_offset << '|'
         << generate.outline_width << '|' << generate.strength << '|' << generate.direction << '|'
         << generate.extrude_show_sides << '|' << generate.extrude_show_rear << '|'
         << static_cast<unsigned>(generate.projection) << '|' << generate.vanishing_point.x << '|'
         << generate.vanishing_point.y << '|' << generate.focal_length << '|'
         << generate.columns << '|' << generate.rows << '|' << generate.grid_width << '|'
         << static_cast<unsigned>(generate.grid_pattern) << '|' << generate.grid_depth << '|'
         << static_cast<unsigned>(generate.grid_output) << '|' << static_cast<unsigned>(generate.grid_fit) << '|'
         << generate.grid_min_cell_size << '|' << generate.grid_detail << '|' << generate.grid_split_bias << '|'
         << generate.grid_split_progress << '|'
         << generate.grid_height << '|' << generate.seed << '|' << generate.random_offset.x << '|'
         << generate.random_offset.y << '|' << generate.random_scale << '|'
         << generate.random_scale_bias << '|' << generate.random_rotation << '|'
         << static_cast<unsigned>(generate.resample_mode) << '|' << generate.tolerance << '|'
         << generate.spacing << '|' << generate.radius << '|' << generate.shared_limit << '|'
         << generate.vertex_bevel.radius << '|' << generate.vertex_bevel.minimum_angle << '|'
         << generate.vertex_bevel.maximum_angle << '|' << generate.vertex_bevel.patch_bias << '|'
         << static_cast<unsigned>(generate.vertex_bevel.style) << '|'
         << static_cast<unsigned>(generate.bezier_handles.anchor_shape) << '|' << generate.bezier_handles.anchor_size << '|'
         << static_cast<unsigned>(generate.bezier_handles.handle_shape) << '|' << generate.bezier_handles.handle_size << '|'
         << generate.bezier_handles.tangent_length << '|' << generate.bezier_handles.rotation << '|'
         << generate.bezier_handles.align_to_path << '|' << generate.bezier_handles.flip_direction << '|'
         << generate.start << '|' << generate.end << '|' << generate.range_offset << '|'
         << generate.cross_cut.gap_size << '|' << generate.cross_cut.reverse_objects << '|'
         << generate.cross_cut.reverse_path << '|' << generate.cross_cut.trim_by_gap << '|'
         << static_cast<unsigned>(generate.extend_mode) << '|' << generate.extend_distance << '|'
          << generate.extend_start << '|' << generate.extend_end << '|'
          << generate.extend_stabilize << '|' << generate.extend_frames_back << '|'
          << generate.extend_frames_forward << '|'
         << static_cast<unsigned>(generate.distribution) << '|' << generate.symmetry_center.x << '|'
         << generate.symmetry_center.y << '|' << generate.symmetry_axes << '|'
         << generate.symmetry_angle << '|' << static_cast<unsigned>(generate.symmetry_pattern) << '|'
         << generate.symmetry_trim_overlap << '|' << generate.subdivisions << '|'
         << generate.segment_length << '|' << generate.weld_distance << '|'
         << static_cast<unsigned>(generate.interpolate.mode) << '|' << generate.interpolate.tension << '|'
         << generate.interpolate.strength << '|' << static_cast<unsigned>(generate.interpolation.mode) << '|'
         << generate.interpolation.tension << '|'
         << generate.bridge_max_distance << '|' << generate.bridge_curvature << '|'
         << generate.close_gap_distance << '|' << generate.close_gap_smooth << '|'
         << generate.target_triangles << '|' << generate.delaunay_density << '|'
         << generate.trail_copies << '|' << generate.trail_strength << '|'
         << generate.trail_normal_offset << '|' << static_cast<unsigned>(generate.trail_alignment) << '|'
         << generate.trail_noise_enabled << '|'
         << generate.trail_seed << '|'
         << generate.trail_warp_detail << '|' << generate.trail_profile[0] << '|'
         << generate.trail_profile[1] << '|' << generate.trail_profile[2] << '|'
         << generate.connect_max_distance << '|' << generate.connect_links;
  if (generate.kind == GenerateModifierKind::flow_trails) {
#define NOISE_FIELD(MEMBER, LOW, HIGH) stream << '|' << static_cast<double>(generate.trail_noise.MEMBER);
#include "vecto/core/noise_animation_fields.inc"
#undef NOISE_FIELD
    for (const auto& point : generate.trail_noise.remap)
      stream << '|' << point.position << '|' << point.value << '|' << point.in_handle.x << '|'
             << point.in_handle.y << '|' << point.out_handle.x << '|' << point.out_handle.y;
  }
  if (is_growth_kind(generate.kind)) {
#define VECTO_GROWTH_NUMBER(M, L, S, LOW, HIGH, D, I, F, K) stream << '|' << generate.growth.M;
#define VECTO_GROWTH_BOOL(M, L, S, D, K) stream << '|' << generate.growth.M;
#include "vecto/core/growth_properties.inc"
#undef VECTO_GROWTH_NUMBER
#undef VECTO_GROWTH_BOOL
  }
  if (generate.kind == GenerateModifierKind::edge_highlight) {
#define VECTO_HIGHLIGHT_NUMBER(M, L, LOW, HIGH, D) stream << '|' << generate.highlight.M;
#include "vecto/core/edge_highlight_properties.inc"
#undef VECTO_HIGHLIGHT_NUMBER
  }
  if (generate.kind == GenerateModifierKind::trim) {
    const auto& trim = generate.trim;
    stream << '|' << static_cast<unsigned>(trim.units) << '|' << trim.reverse << '|' << trim.connected_network;
#define VECTO_TRIM_PROPERTY(ID, MEMBER, LABEL, LOW, HIGH, DEFAULT, INTEGER) stream << '|' << trim.MEMBER;
#include "vecto/core/trim_properties.inc"
#undef VECTO_TRIM_PROPERTY
    for (const auto* profile : {&trim.count_profile, &trim.length_profile, &trim.speed_profile}) {
      stream << '|' << profile->size();
      for (const auto& point : *profile)
        stream << ':' << point.position << ':' << point.value << ':' << point.in_handle.x << ':'
               << point.in_handle.y << ':' << point.out_handle.x << ':' << point.out_handle.y;
    }
    if ((trim.units == TrimUnits::distance ? trim.distance_speed : trim.speed) != 0.0)
      stream << '|' << time_seconds;
  }
  if (generate.kind == GenerateModifierKind::maze) {
    stream << '|' << maze_algorithm_name(generate.maze.algorithm) << ':' << maze_layout_name(generate.maze.layout)
           << ':' << generate.maze.automatic_openings << ':' << maze_cut_mode_name(generate.maze.cut_mode)
           << ':' << (generate.maze.cutters ? generate.maze.cutters->text() : "");
#define VECTO_MAZE_NUMBER(M, L, LOW, HIGH, D, I) stream << ':' << generate.maze.M;
#include "vecto/core/maze_numbers.inc"
#undef VECTO_MAZE_NUMBER
  }
  stream << '|' << additional_points.size();
  for (const Point point : additional_points) stream << point.x << point.y;
  stream << items.size();
  for (const auto& item : items) {
    const auto relative = compose(generate_inverse, item.world_matrix);
    if (item.path) stream << path_fingerprint(*item.path); else stream << '0';
    stream << relative.a << relative.b << relative.c << relative.d << relative.tx << relative.ty;
  }
  return stream.finish();
}
