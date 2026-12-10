namespace {
ModifierMapping evaluated_modifier_mapping(const Document& document, const BendIntent& bend,
                                           AffineTransform host) {
  ModifierMapping result{bend.id, {0, 0, bend.width, bend.height}, host};
  if (const auto mapping = perspective_plane_mapping(document, bend.id))
    if (const auto inv = inverse(host))
      result.projective = compose(projective(*inv),
          compose(mapping->source_world_to_world, projective(host)));
  return result;
}

bool same_warning(const std::optional<EvaluationWarning>& a, const std::optional<EvaluationWarning>& b) {
  return a.has_value() == b.has_value() && (!a || (a->owner == b->owner && a->detail == b->detail &&
      a->stale_cache == b->stale_cache && a->deterministic == b->deterministic));
}

bool finite_rect(Rect value) noexcept {
  return is_finite(value.x) && is_finite(value.y) && is_finite(value.width) &&
         is_finite(value.height);
}

std::shared_ptr<const CanonicalPath> rectangle_path(Rect bounds) {
  auto path = std::make_shared<CanonicalPath>();
  path->bounds = bounds;
  path->elements = {
      {PathVerb::move, {{{bounds.x, bounds.y}, {}, {}}}},
      {PathVerb::line, {{{bounds.x + bounds.width, bounds.y}, {}, {}}}},
      {PathVerb::line,
       {{{bounds.x + bounds.width, bounds.y + bounds.height}, {}, {}}}},
      {PathVerb::line, {{{bounds.x, bounds.y + bounds.height}, {}, {}}}},
      {PathVerb::close, {}}};
  return path;
}

std::array<Point, 4>
evaluated_artboard_quad(const ArtboardIntent &artboard) noexcept {
  const auto matrix = affine_from(artboard.transform);
  return {{transform_point(matrix, {0.0, 0.0}),
           transform_point(matrix, {artboard.width, 0.0}),
           transform_point(matrix, {artboard.width, artboard.height}),
           transform_point(matrix, {0.0, artboard.height})}};
}

// `layout` is the node's own layout, evaluated once by the caller for this
// visit. Without any Layout group no node has an assigned frame.
std::uint64_t subtree_structure_fingerprint(const Document &document,
                                            const Uuid &node, bool has_layouts,
                                            const LayoutResult *layout) noexcept {
  std::uint64_t value = 1469598103934665603ULL;
  const auto mix = [&](std::string_view part) {
    for (const unsigned char byte : part) {
      value ^= byte;
      value *= 1099511628211ULL;
    }
  };
  if (const auto kind = document.node_kind(node))
    value ^= static_cast<std::uint64_t>(*kind) + 0x9e3779b97f4a7c15ULL;
  if (const auto *children = document.children_of(node)) {
    for (const auto &child : *children)
      mix(child.text());
  }
  const auto frame_key = [&](Rect r) {
    for (double v : {r.x,r.y,r.width,r.height}) {
      value ^= std::bit_cast<std::uint64_t>(v); value *= 1099511628211ULL;
    }
  };
  if (has_layouts)
    if (const auto frame = layout_assigned_frame(document, node)) frame_key(*frame);
  // A Background or Material follows its artboard's size, which no node intent records.
  if (const auto kind = document.node_kind(node); kind == NodeKind::background || kind == NodeKind::material)
    if (const auto* board = document.owning_artboard(node)) frame_key({0, 0, board->width, board->height});
  if (layout) {
    frame_key(layout->frame); mix(layout->active_variant);
  }
  return value;
}

std::uint64_t bend_reference_fingerprint(const BendEvaluationContext& context) noexcept {
  std::uint64_t value = 1469598103934665603ULL;
  const auto mix = [&](std::uint64_t part) {
    value ^= part;
    value *= 1099511628211ULL;
  };
  // References are resolved into deformer space before hashing. Their identity
  // alone misses both geometry edits and transforms anywhere in either hierarchy.
  mix(context.projective.has_value());
  if (context.rig_binding_plan) mix(context.rig_binding_plan->fingerprint);
  if (context.rig_binding_part) mix(std::hash<Uuid>{}(context.rig_binding_part->part));
  if (context.puppet_plan) mix(context.puppet_plan->fingerprint);
  if (context.puppet_part) mix(std::hash<Uuid>{}(context.puppet_part->owner));
  if (context.puppet_plan) mix(std::uint64_t(context.raster_frame));
  mix(std::bit_cast<std::uint64_t>(context.slice_fraction));
  if (context.projective) for (const auto coefficient : context.projective->coefficients)
    mix(std::bit_cast<std::uint64_t>(coefficient));
  for (const auto& path : {context.spline_path, context.rail_path}) {
    mix(static_cast<bool>(path));
    if (!path) continue;
    mix(path->elements.size());
    mix(static_cast<std::uint64_t>(path->fill_rule));
    for (const double coordinate : {path->bounds.x, path->bounds.y,
                                   path->bounds.width, path->bounds.height})
      mix(std::bit_cast<std::uint64_t>(coordinate));
    for (const auto& element : path->elements) {
      mix(static_cast<std::uint64_t>(element.verb));
      for (const auto point : element.points) {
        mix(std::bit_cast<std::uint64_t>(point.x));
        mix(std::bit_cast<std::uint64_t>(point.y));
      }
    }
  }
  return value;
}

ContentFingerprint bend_cache_key(const BendIntent &bend,
                            const std::shared_ptr<const CanonicalPath> &input,
                            AffineTransform relative, Rect scope,
                            EvaluationQuality quality,
                            std::uint64_t reference_fingerprint, AffineTransform world) {
  ContentHasher stream;
  // The input's content, not its address: an address can be reused.
  stream << bend.id.text();
  if (input) stream << path_fingerprint(*input); else stream << '0';
  if (bend.kind == DeformerKind::noise && bend.noise.mapping == ScalarNoiseMapping::canvas)
    stream << std::hexfloat << world.a << '|' << world.b << '|' << world.c << '|'
           << world.d << '|' << world.tx << '|' << world.ty << '|';
  stream << std::hexfloat
         << relative.a << '|' << relative.b << '|' << relative.c << '|'
         << relative.d << '|' << relative.tx << '|' << relative.ty << '|'
         << scope.x << '|' << scope.y << '|' << scope.width << '|'
         << scope.height << '|' << static_cast<unsigned>(bend.kind) << '|'
         << static_cast<unsigned>(bend.space_mode) << '|' << static_cast<unsigned>(bend.wave.waveform) << '|'
         << bend.wave.skew << '|' << bend.wave.roundness << '|' << bend.wave.fullness << '|'
         << static_cast<unsigned>(bend.wave.bias) << '|'
         << bend.wave.whole_cycles << '|' << bend.strength << '|' << bend.amplitude << '|' << bend.frequency
         << '|' << bend.phase << '|' << bend.amount << '|' << bend.start << '|'
         << bend.end << '|' << static_cast<unsigned>(bend.axis) << '|'
         << static_cast<unsigned>(bend.mode) << '|' << bend.width << '|'
         << bend.height << '|' << bend.perspective_horizontal << '|'
         << bend.perspective_vertical << '|' << bend.grid_columns << '|'
         << bend.grid_rows
         << '|' << static_cast<unsigned>(bend.noise_direction_mode) << '|'
         << bend.noise_strength << '|' << bend.noise_offset << '|'
         << bend.noise_direction << '|' << bend.noise_iterations << '|'
         << bend.spline_offset << '|' << bend.spline_orient << '|'
         << static_cast<unsigned>(bend.spline_fit) << '|' << static_cast<unsigned>(bend.spline_boundary) << '|'
          << bend.spline_reverse << '|' << bend.spline_scale << '|'
          << bend.spline_rotation << '|' << bend.spline_normal_offset << '|'
          << bend.spline_stretch_to_rail << '|' << bend.spline_align_baseline << '|'
         << bend.curl_start << '|' << bend.curl_end << '|'
         << bend.curl_start_flip << '|' << bend.curl_end_flip << '|'
         << bend.curl_offset << '|'
         << static_cast<unsigned>(bend.curl_distribution) << '|'
         << bend.curl_coil << '|' << bend.curl_amount << '|' << bend.curl_connected_network << '|' << bend.radial_center.x << '|'
          << bend.radial_center.y << '|' << bend.radial_radius << '|'
          << bend.radial_scale << '|' << bend.radial_rotation << '|'
         << (bend.spline ? bend.spline->text() : std::string{}) << '|'
           << (bend.rail ? bend.rail->text() : std::string{}) << '|'
           << reference_fingerprint << '|';
  if (bend.kind == DeformerKind::mobius) {
    for (const auto coefficient : bend.mobius.coefficients)
      stream << coefficient.x << '|' << coefficient.y << '|';
    stream << bend.mobius.strength << '|' << bend.mobius.pole_limit << '|';
  }
  if (bend.kind == DeformerKind::julia) {
    const auto& value = bend.julia;
    stream << value.constant.x << '|' << value.constant.y << '|' << value.strength << '|'
           << value.falloff << '|' << value.scale << '|' << value.detail << '|';
  }
  if (bend.kind == DeformerKind::spirograph)
    stream << bend.spirograph.travel_length << '|' << bend.spirograph.cycle_length << '|'
           << bend.spirograph.amplitude << '|' << bend.spirograph.rotating_pen << '|'
           << bend.spirograph.path_offset << '|' << spirograph_alignment_name(bend.spirograph.alignment) << '|';
  if (bend.kind == DeformerKind::grid_snap)
    stream << bend.grid_snap_spacing.x << '|' << bend.grid_snap_spacing.y << '|'
           << bend.grid_snap_offset.x << '|' << bend.grid_snap_offset.y << '|'
           << bend.grid_snap_fuse << '|';
  if (bend.kind == DeformerKind::inflate)
    stream << bend.inflate.strength << '|' << bend.inflate.amount << '|' << bend.inflate.area << '|' << bend.inflate.tension << '|';
  if (bend.kind == DeformerKind::angle_snap)
    stream << bend.angle_snap_step << '|' << bend.angle_snap_strength << '|';
  if (bend.kind == DeformerKind::fit_curve)
    stream << bend.fit_curve.strength << '|' << bend.fit_curve.preservation << '|'
           << bend.fit_curve.offset << '|' << bend.fit_curve.smoothing << '|' << bend.fit_curve.auto_cage << '|'
           // Fit refines in document units, even when all modifier-local inputs stay unchanged.
           << world.a << '|' << world.b << '|' << world.c << '|' << world.d << '|';
  if (bend.kind == DeformerKind::slice_extend) {
    const auto& s=bend.slice_extend;
    stream << s.distance << '|' << s.blend_width << '|' << s.minimum_gap << '|' << s.soft_limit << '|'
           << slice_overlap_name(s.overlap) << '|' << s.symmetric << '|' << s.reverse << '|'
           << s.extend_ends << '|' << s.smooth << '|';
  }
  for (const auto &corner : bend.envelope_corners)
    stream << corner.x << '|' << corner.y << '|';
  stream << static_cast<unsigned>(bend.envelope_coordinate_mode) << '|' << static_cast<unsigned>(bend.envelope_interpolation) << '|';
  for (const auto &knot : bend.grid_knots)
    stream << knot.id.text() << '|' << knot.position.x << '|' << knot.position.y
           << '|' << knot.handle_u.x << '|' << knot.handle_u.y << '|'
           << knot.handle_v.x << '|' << knot.handle_v.y << '|' << knot.linked
           << '|';
#define NOISE_FIELD(MEMBER, LOW, HIGH) stream << static_cast<double>(bend.noise.MEMBER) << '|';
#include "vecto/core/noise_animation_fields.inc"
#undef NOISE_FIELD
  for (const auto &point : bend.noise.remap)
    stream << point.position << '|' << point.value << '|' << point.in_handle.x
           << '|' << point.in_handle.y << '|' << point.out_handle.x << '|'
           << point.out_handle.y << '|';
  stream << static_cast<unsigned>(quality);
  for (const auto* profile : {&bend.radial_scale_profile, &bend.radial_rotation_profile,
                             &bend.spline_scale_profile, &bend.spline_rotation_profile,
                             &bend.spirograph.radius_profile}) {
    stream << '|' << profile->size() << '|';
    for (const auto& point : *profile)
      stream << point.position << '|' << point.value << '|' << point.in_handle.x << '|'
             << point.in_handle.y << '|' << point.out_handle.x << '|' << point.out_handle.y << '|';
  }
  return stream.finish();
}

// Bend entries are capped per deformer and source path.
ContentFingerprint bend_cache_group(const BendIntent &bend,
                                    const std::shared_ptr<const CanonicalPath> &input) {
  ContentHasher stream;
  stream << bend.id.text();
  if (input) stream << path_fingerprint(*input); else stream << '0';
  return stream.finish();
}

} // namespace

bool same_draw_item(const DrawItem &left, const DrawItem &right) noexcept {
  return left.path == right.path && left.local_clip_path == right.local_clip_path &&
         same_draw_item_besides_outlines(left, right);
}

bool same_draw_item_besides_outlines(const DrawItem &left, const DrawItem &right) noexcept {
  const bool same_paint_plan =
      left.text_paint_plan == right.text_paint_plan ||
      (left.text_paint_plan && right.text_paint_plan &&
       *left.text_paint_plan == *right.text_paint_plan);
  return left.image_key == right.image_key && left.image_pixels == right.image_pixels &&
         same_video_retime(left.video_retime, right.video_retime) && same_video_provenance(left.video_provenance, right.video_provenance) &&
         same_paint_raster(left.paint_raster, right.paint_raster) &&
         same_raster_warp(left.raster_warp, right.raster_warp) && same_data_gradient_field(left.data_field, right.data_field) &&
         left.owner == right.owner && left.source == right.source &&
         left.world_matrix == right.world_matrix &&
         left.local_bounds == right.local_bounds &&
         left.transformed_bounds == right.transformed_bounds &&
         left.visual_bounds == right.visual_bounds &&
         left.local_clip == right.local_clip &&
         left.color == right.color && same_paint_plan &&
          left.stale == right.stale && left.modifiers == right.modifiers &&
          left.composite_scopes == right.composite_scopes &&
         left.appearance_layers == right.appearance_layers &&
         left.appearance_program == right.appearance_program &&
         left.style_program == right.style_program &&
          left.appearance_resolved == right.appearance_resolved &&
           left.generated_instance == right.generated_instance &&
           left.particle_instance == right.particle_instance && left.particle_pose == right.particle_pose &&
           left.particle_batch == right.particle_batch &&
           (left.particle_paint == right.particle_paint ||
            (left.particle_paint && right.particle_paint && *left.particle_paint == *right.particle_paint)) &&
          left.halftone_mark == right.halftone_mark &&
          left.maze_solution == right.maze_solution &&
         left.continuous_blend_owner == right.continuous_blend_owner &&
         left.continuous_blend_parameter == right.continuous_blend_parameter &&
         left.continuous_blend_path == right.continuous_blend_path &&
         left.instance_index == right.instance_index &&
         left.member_index == right.member_index && left.member_count == right.member_count &&
         left.member_draw_order == right.member_draw_order &&
         left.instance_source_index == right.instance_source_index &&
         left.instance_source_root == right.instance_source_root &&
         left.clone_occurrences == right.clone_occurrences &&
         left.expansion_path == right.expansion_path &&
         (left.instance_placements == right.instance_placements ||
          (left.instance_placements && right.instance_placements &&
           *left.instance_placements == *right.instance_placements)) &&
         left.instance_viewport_display == right.instance_viewport_display &&
         left.instance_show_index == right.instance_show_index &&
         left.modifier_mappings == right.modifier_mappings &&
         left.role == right.role && left.stroke == right.stroke;
}
