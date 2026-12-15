#include "vecto/core/document.hpp"
#include "vecto/core/fx_graph.hpp"
#include "vecto/core/graph_effects.hpp"
#include "vecto/core/instance_overrides.hpp"
#include "vecto/core/particle_references.hpp"
#include "vecto/core/reference_animation.hpp"
#include "vecto/core/spatial.hpp"
#include "vecto/core/node_graph_groups.hpp"
#include "vecto/core/time_field_dependencies.hpp"
#include "vecto/core/procedural_animation.hpp"
#include "vecto/core/artboard_render_settings.hpp"
#include "vecto/core/layout_channels.hpp"
#include "vecto/core/transform_prefix.hpp"
#include "vecto/core/blend_spacing_animation.hpp"
#include "vecto/core/blend_alignment_animation.hpp"
#include "vecto/core/blend_sources.hpp"
#include "vecto/core/filter_layer_animation.hpp"
#include "vecto/core/stroke_animation.hpp"
#include "vecto/core/appearance_compositing_animation.hpp"
#include "vecto/core/effect_animation.hpp"
#include "vecto/core/effect_fields.hpp"
#include "vecto/core/field_layers.hpp"
#include "vecto/core/material_animation.hpp"
#include "vecto/core/point_population.hpp"
#include "vecto/core/modifier_field_targets.hpp"
#include "vecto/core/primitive_field_targets.hpp"
#include "vecto/core/grid_warp_animation.hpp"
#include "vecto/core/attachment.hpp"
#include "vecto/core/fluid_intent.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/paint_layer.hpp"
#include "vecto/core/physics.hpp"
#include "vecto/core/physics_bake_intent.hpp"
#include "vecto/core/physics_constraint.hpp"
#include "vecto/core/physics_force.hpp"
#include "vecto/core/mask_object.hpp"
#include "vecto/core/rope.hpp"
#include "solid_tags.hpp"
#include "audio_fx_properties.hpp"
#include "layer_3d_document.hpp"
#include "vecto/core/swatch.hpp"
#include "vecto/core/video_intent.hpp"
#include "transform_validation.hpp"
#include "motion_tracking_validation.hpp"
#include "document_hierarchy_validation.hpp"

#include <algorithm>
#include <cmath>
#include <set>
#include <unordered_map>
#include <unordered_set>

namespace vecto::core {
namespace {
using detail::finite_transform;
}  // namespace

bool Document::finite(std::stop_token stop, const std::unordered_set<Uuid>* intrinsic_scope) const noexcept {
  const auto intrinsic = [&](const Uuid& id) { return !intrinsic_scope || intrinsic_scope->contains(id); };
  if (!valid_motion_tracking_state(*this)) return false;
  if (!valid_reference_organization(*reference_organization_)) return false;
  if (!valid_saved_pixel_selections(saved_pixel_selections_.values())) return false;
  if (!valid_camera_scene(*this) || !valid_alembic_references(*this) || !valid_gltf_hierarchy(*this)) return false;
  if(!attachments.valid_attachments() || !valid_swatches(*this) || !valid_graph_groups(*this))return false;
  if (!valid_data_sources(*this)) return false;
  if (stop.stop_requested()) return false;
  for (const auto& board : artboards_)
    if (!valid_render_settings(board) || (board.editorial && !valid_editorial(*board.editorial)) ||
        !valid_editorial_markers(board.markers)) return false;
  for (const auto& node : texts_)
    for (const auto& span : node.spans) if (span.style.color && !valid_color(*span.style.color)) return false;
  for (const auto& node : point_clouds_) if (!valid_color(node.display_color)) return false;
  for (const auto& node : generate_modifiers_)
    if (!valid_color(node.primary_fill.color) || !valid_color(node.secondary_fill.color) ||
        !valid_color(node.tertiary_fill.color)) return false;
  if (!is_uuid_v7(id_.text()) || artboards_.empty()) return false;
  std::unordered_set<Uuid> identities{id_};
  for(const auto& role:attachment_roles_)if(!identities.insert(role.id).second)return false;
  for(const auto& tag:attachment_tags_)if(!identities.insert(tag.id).second)return false;
  std::unordered_set<Uuid> physics_owners, physics_boards;
  for (const auto& world : physics_worlds_)
    if (!valid_physics(world) || !is_uuid_v7(world.id.text()) ||
        !identities.insert(world.id).second || !find_artboard(world.artboard) ||
        !physics_boards.insert(world.artboard).second) return false;
  for (const auto& body : rigid_bodies_)
    if (!valid_physics(body) || !is_uuid_v7(body.id.text()) ||
        !identities.insert(body.id).second || !object_of(body.owner) ||
        !owning_artboard(body.owner) || !physics.physics_world(owning_artboard(body.owner)->id) ||
        !physics_owners.insert(body.owner).second) return false;
  if (!valid_3d_state(*this)) return false;
  for(const auto& rope:ropes_) {
    if(!valid_rope(rope)||!is_uuid_v7(rope.id.text())||!identities.insert(rope.id).second||
        !compatible_rope_owner(*this,rope)||physics.rigid_body(rope.owner)||!owning_artboard(rope.owner)||
        !physics.physics_world(owning_artboard(rope.owner)->id)||!physics_owners.insert(rope.owner).second)return false;
    for(const auto& a:rope.attachments)if(!identities.insert(a.id).second)return false;
  }
#include "fluid_validation.inc"
  std::unordered_set<Uuid> owned;
  std::set<std::string> baked_owners;
  for (const auto& bake:physics_bakes_) {
    const auto* body=physics.rigid_body(bake.owner);
    if (!body || body->enabled || !bake.source || bake.first>bake.last || bake.first < -1000000000 || bake.last>1000000000 ||
        !baked_owners.insert(bake.owner.text()).second) return false;
    const auto* cloner=find_generate_modifier(bake.owner);
    if(!bake.clones.empty()&&(!cloner||cloner->kind!=GenerateModifierKind::cloner||!bake.source->tracks.empty()))return false;
    std::string previous_path;
    for(const auto& clone:bake.clones) {
      if(!valid_clone_bake_path(clone.path)||(!previous_path.empty()&&clone.path<=previous_path)||
          !finite_transform(clone.base)||clone.base.affine)return false;
      previous_path=clone.path;
    }
    std::set<std::string> properties, backup_ids;
    for (const auto& track:bake.source->tracks) {
      if (track.owner!=bake.owner || !is_uuid_v7(track.id.text()) || !backup_ids.insert(track.id.text()).second ||
          track.value_type!=AnimationValueType::number || !properties.insert(track.property).second ||
          (track.property!=kTransformPositionX && track.property!=kTransformPositionY && track.property!=kTransformRotation) ||
          !valid_animation_curve_time(track) || !valid_animation_track_settings(track.value_type, track.settings)) return false;
      std::optional<double> previous;
      for (const auto& key:track.keys) {
        if (stop.stop_requested() || !is_uuid_v7(key.id.text()) || !backup_ids.insert(key.id.text()).second ||
            !std::holds_alternative<double>(key.value) || !finite_animation_value(key.value) ||
            key.frame < -1000000000 || key.frame>1000000000 || (previous && key.frame<=*previous) ||
            !valid_animation_tangents(key.tangents) ||
            (key.procedure && !valid_animation_procedure(*key.procedure)) ||
            (key.departure_procedure && !valid_animation_procedure(*key.departure_procedure)) ||
            !valid_motion_connection(key.motion_connection) ||
            (key.interpolation!=AnimationInterpolation::linear && key.interpolation!=AnimationInterpolation::step &&
             key.interpolation!=AnimationInterpolation::spline)) return false;
        previous=key.frame;
      }
    }
  }
  identities.reserve(1 + artboards_.size() + groups_.size() + instances_.size() + bends_.size() +
      booleans_.size() + blends_.size() + generate_modifiers_.size() * 4 + effectors_.size() + fields_.size() * 5 +
      texts_.size() * 2 + primitives_.size() * 3 +
      (point_clouds_.size() + point_generators_.size()));
  owned.reserve(texts_.size() + groups_.size() + instances_.size() +
      bends_.size() + booleans_.size() + blends_.size() + generate_modifiers_.size() + effectors_.size() +
      fields_.size() + primitives_.size() + (point_clouds_.size() + point_generators_.size()));
  for (const auto& board : artboards_) {
    if (!is_uuid_v7(board.id.text()) || !identities.insert(board.id).second ||
        !is_finite(board.width) || !is_finite(board.height) || board.width <= 0.0 ||
        board.height <= 0.0 || !valid_artboard_settings(board.settings, board.width, board.height) ||
        !valid_artboard_audio(board.audio_output) || !finite_transform(board.transform) ||
        board.visibility == Visibility::inherit || !is_finite(board.timeline.fps) ||
        board.timeline.fps <= 0.0 || board.timeline.fps > 1000.0 ||
        !is_finite(board.timeline.shutter_angle) || board.timeline.shutter_angle < 0 || board.timeline.shutter_angle > 360 ||
        board.timeline.playback_start > board.timeline.playback_end)
      return false;
  }
  for (const auto& source : fx_branch_sources_) if (!is_uuid_v7(source.id.text()) || !is_uuid_v7(source.owner.text()) || !is_uuid_v7(source.definition.text()) || !is_uuid_v7(source.group.text()) || !identities.insert(source.id).second) return false;
  auto validate_common = [&](const auto& value) {
    const bool blend_valid = supports_object_blend_mode(*this, value.id, value.blend_mode);
    return is_uuid_v7(value.id.text()) && identities.insert(value.id).second &&
           finite_transform(value.transform) && (!intrinsic(value.id) || valid_layout_item(value.layout_item)) && is_finite(value.opacity) &&
           value.opacity >= 0.0 && value.opacity <= 1.0 && blend_valid &&
           !ignore_clip_name(value.ignore_clip).empty() &&
           (!value.clip_children || supports_child_clipping(value.id));
  };
  for (const auto& value : texts_) {
    if (!validate_common(value) || !valid_text_intent(value) ||
        (value.path_binding && [&] {
          const auto* path = find_path(value.path_binding->path);
          if (path)
            return value.path_binding->contour >= path->contours.size();
          if (find_primitive(value.path_binding->path))
            return value.path_binding->contour != 0;
          return true;
        }())) return false;
    std::unordered_set<Uuid> assigned_effectors;
    if (!std::ranges::all_of(value.effectors, [&](const EffectorAssignment& assignment) {
          return find_effector(assignment.effector_id) &&
              assigned_effectors.insert(assignment.effector_id).second;
        })) return false;
  }
  for (const auto& value : physics_forces_)
    if (!validate_common(value) || !valid_force(value)) return false;
  for (const auto& value : physics_constraints_)
    if (!validate_common(value) || !valid_constraint(value)) return false;
  for (const auto& value : masks_) if (!validate_common(value)) return false;
  if (!masks.valid()) return false;
  if (!physics.valid_constraint_worlds()) return false;
  for (const auto& value : groups_)
    if (!validate_common(value) || !valid_composition_group(value) || !valid_drawing_group(value) || !valid_bone_group(value) || !valid_pattern_group(value) ||
        !valid_particles_3d_group(value) || !valid_selection_group(value) || !valid_live_paint_group(value) || !valid_dimension_group(value) ||
        (value.composition && !find_artboard(value.composition->source)) ||
        (value.editorial && !valid_editorial(*value.editorial)) || (value.layout && (!valid_layout(*value.layout) || value.filter_layer)) ||
        !valid_filter_layer_group(value)) return false;
  for (const auto& value : instances_) {
    if (!validate_common(value) || !contains_node(value.source) ||
        value.source == value.id || !valid_instance_overrides(*this, value) ||
        std::ranges::any_of(value.children, [&](const Uuid& child) {
          return !find_bend(child) && !find_generate_modifier(child);
        }))
      return false;
  }
  for (const auto& value : bends_) {
    if (!validate_common(value) || !valid_deformer_intent(value) ||
        !valid_deformer_target_animation(*this, value) || !valid_grid_warp_animation(*this, value)) return false;
    for(const auto& point:value.noise.remap)
      if(!identities.insert(point.id).second) return false;
    for (const auto* profile : {&value.radial_scale_profile, &value.radial_rotation_profile,
                                &value.spline_scale_profile, &value.spline_rotation_profile,
                                &value.spirograph.radius_profile})
      for (const auto& point : *profile)
        if (!identities.insert(point.id).second) return false;
    for (const auto& knot : value.grid_knots) {
      if (!identities.insert(knot.id).second) return false;
    }
  }
  for (const auto& value : booleans_) {
    if (!validate_common(value) || !std::isfinite(value.punch_direction)) return false;
  }
  for (const auto& value : blends_) {
    for (const auto* profile : {&value.fill_profile, &value.stroke_profile, &value.shape_profile}) {
      if (!valid_trim_profile(*profile, 1.0)) return false;
      for (const auto& point : *profile)
        if (!identities.insert(point.id).second) return false;
    }
    const auto supported_source = [&](const Uuid& id) {
      const auto kind = node_kind(id);
      return kind && is_blend_source_kind(*kind);
    };
    std::vector<Uuid> sources;
    for (const auto& child : value.children)
      if (supported_source(child)) sources.push_back(child);
    if (!validate_common(value) ||
        value.source_a != (sources.empty()
            ? std::nullopt : std::optional<Uuid>{sources[0]}) ||
        value.source_b != (sources.size() < 2
            ? std::nullopt : std::optional<Uuid>{sources[1]}) ||
        value.intermediate_count > 998 || blend_color_space_name(value.color_space).empty() ||
        blend_spline_name(value.shape_spline).empty() || blend_spline_name(value.color_spline).empty() ||
        !is_finite(value.distance) || value.distance < 0.000001 ||
        !is_finite(value.range_start) || value.range_start < 0.0 || value.range_start > 1.0 ||
        !is_finite(value.range_end) || value.range_end < 0.0 || value.range_end > 1.0 ||
        !is_finite(value.range_offset) || std::abs(value.range_offset) > kBlendRangeOffsetLimit ||
        (value.align == BlendAlign::path && !value.spine) ||
        !std::ranges::all_of(value.children, [&](const Uuid& child) {
          return supported_source(child) || find_effector(child) || masks.find(child);
        }) ||
        value.start_anchor_a.has_value() != value.start_anchor_b.has_value())
      return false;
    std::unordered_set<Uuid> assigned_effectors;
    if (value.effectors.size() > 16 ||
        !std::ranges::all_of(value.effectors, [&](const EffectorAssignment& assignment) {
          return find_effector(assignment.effector_id) &&
              is_finite(assignment.strength) && !assignment.selection_id &&
              !assignment.weight_map_id &&
              assignment.member_anchor <= GeneratedMemberAnchor::baseline &&
              assigned_effectors.insert(assignment.effector_id).second;
        }))
      return false;
    if (value.spine) {
      if (!is_curve_reference_source(*this, *value.spine) ||
          *value.spine == value.id) return false;
      auto cursor = parent_of(*value.spine);
      while (cursor) {
        if (*cursor == value.id) return false;
        cursor = parent_of(*cursor);
      }
    }
    if (value.start_anchor_a &&
        (!is_uuid_v7(value.start_anchor_a->text()) ||
         !is_uuid_v7(value.start_anchor_b->text())))
      return false;
    std::unordered_set<Uuid> left_pairs;
    std::unordered_set<Uuid> right_pairs;
    for (const auto& pair : value.segment_pairs)
      if (!value.start_anchor_a || !is_uuid_v7(pair.source_a.text()) ||
          !is_uuid_v7(pair.source_b.text()) ||
          !left_pairs.insert(pair.source_a).second ||
          !right_pairs.insert(pair.source_b).second) return false;
  }
  for (const auto& value : generate_modifiers_) {
#include "particle_identity_validation.inc"
    if ((value.kind == GenerateModifierKind::trail && !valid_trail_intent(value.trail)) || !valid_repeat_intent(value.repeat) || !valid_transform_modifier(value.transform_modifier) || !valid_modifier_input(value.input)) return false;
    const bool valid_range = is_finite(value.start) && is_finite(value.end) &&
        value.start >= 0.0 && value.start <= 1.0 && value.end >= 0.0 && value.end <= 1.0;
    if (!validate_common(value) || !valid_image_trace_intent(value.image_trace) || !valid_maze_intent(value.maze) || (value.kind == GenerateModifierKind::halftone && !valid_halftone_intent(value.halftone)) || !valid_speed_lines_intent(value.speed_lines) || !valid_cloner_intent(value) || !is_finite(value.distance) ||
        ((value.kind == GenerateModifierKind::sdf_blend ||
          value.kind == GenerateModifierKind::extrude) && value.distance <= 0.0) ||
        !valid_edge_highlight(value.highlight) ||
        (value.kind == GenerateModifierKind::overlap_trim && value.distance < 0.0) ||
        !is_finite(value.outline_offset) || !is_finite(value.outline_width) ||
        value.outline_width < 0.0 || !is_finite(value.strength) || value.strength < 0.0 ||
        value.strength > 100.0 || !is_finite(value.direction) ||
        !is_finite(value.morph_progress) || value.morph_progress < 0.0 || value.morph_progress > 1.0 ||
        !is_finite(value.cross_cut.gap_size) || value.cross_cut.gap_size < 0.0 || value.cross_cut.gap_size > 1e6 ||
        !is_finite(value.vanishing_point.x) || !is_finite(value.vanishing_point.y) ||
        !is_finite(value.focal_length) || value.focal_length <= 0.0 ||
        value.columns < 1 || value.columns > 256 || value.rows < 1 || value.rows > 256 ||
        !is_finite(value.grid_width) || !is_finite(value.grid_height) ||
        value.grid_width <= 0.0 || value.grid_height <= 0.0 ||
        grid_split_pattern_name(value.grid_pattern).empty() || value.grid_depth > kMaximumGridDepth ||
        grid_split_output_name(value.grid_output).empty() || grid_split_fit_name(value.grid_fit).empty() ||
        !is_finite(value.grid_min_cell_size) || value.grid_min_cell_size < 1.0 || value.grid_min_cell_size > 1e9 ||
        !is_finite(value.grid_detail) || value.grid_detail < 0.0 || value.grid_detail > 1.0 ||
        !is_finite(value.grid_split_bias) || value.grid_split_bias < 0.0 || value.grid_split_bias > 1.0 ||
        !is_finite(value.grid_split_progress) || value.grid_split_progress < 0.0 || value.grid_split_progress > 1.0 ||
        !is_finite(value.random_offset.x) || !is_finite(value.random_offset.y) ||
        !is_finite(value.random_scale) || value.random_scale < 0.0 ||
        !is_finite(value.random_scale_bias) || value.random_scale_bias < -1.0 ||
        value.random_scale_bias > 1.0 || !is_finite(value.random_rotation) ||
        resample_mode_name(value.resample_mode).empty() ||
        !is_finite(value.tolerance) || value.tolerance <= 0.0 ||
        !is_finite(value.spacing) || value.spacing <= 0.0 ||
        !is_finite(value.radius) || value.radius < 0.0 || !valid_range ||
        !is_finite(value.range_offset) || !is_finite(value.symmetry_center.x) ||
        !is_finite(value.symmetry_center.y) || value.symmetry_axes < 1 ||
        value.symmetry_axes > 16 || !is_finite(value.symmetry_angle) ||
        value.subdivisions < 2 || value.subdivisions > 256 ||
        !is_finite(value.segment_length) || value.segment_length <= 0.0 ||
        !is_finite(value.weld_distance) || value.weld_distance <= 0.0 ||
        !is_finite(value.bridge_max_distance) || value.bridge_max_distance <= 0.0 ||
        !is_finite(value.bridge_curvature) || std::abs(value.bridge_curvature) > 1.0 ||
        !is_finite(value.close_gap_distance) || value.close_gap_distance <= 0.0 ||
        extend_curve_mode_name(value.extend_mode).empty() ||
        !is_finite(value.extend_distance) || value.extend_distance < 0.0 ||
        value.target_triangles < 1 || value.target_triangles > 256 ||
        !is_finite(value.delaunay_density) || value.delaunay_density < 0.01 ||
        value.delaunay_density > 1.0 || value.trail_copies < 1 ||
        value.trail_copies > 256 || !is_finite(value.trail_strength) ||
        value.trail_strength < 0.0 || !is_finite(value.trail_normal_offset) ||
        outline_alignment_name(value.trail_alignment).empty() ||
        !valid_scalar_noise_settings(value.trail_noise) || value.trail_warp_detail < 1 ||
        value.trail_warp_detail > 32 ||
        !std::ranges::all_of(value.trail_profile, [](double profile) {
          return is_finite(profile) && profile >= 0.0 && profile <= 1.0;
        }) || !is_finite(value.connect_max_distance) ||
        value.connect_max_distance <= 0.0 ||
        value.connect_max_distance > kMaximumConnectNearestDistance ||
        value.connect_links < 1 ||
        value.connect_links > kMaximumConnectNearestLinks ||
        !is_uuid_v7(value.primary_fill.id.text()) ||
        !is_uuid_v7(value.secondary_fill.id.text()) ||
        !is_uuid_v7(value.tertiary_fill.id.text()) ||
        !identities.insert(value.primary_fill.id).second ||
        !identities.insert(value.secondary_fill.id).second ||
        !identities.insert(value.tertiary_fill.id).second) return false;
    for (const auto& resource : value.cloner_components)
      if (!identities.insert(resource.id).second) return false;
    for (const auto& assignment : value.cloner_effectors) {
      const auto has_kind = [&](const std::optional<Uuid>& id, ComponentResourceKind kind) {
        if (!id) return true;
        const auto found = std::ranges::find(value.cloner_components, *id,
                                             &ComponentResourceIntent::id);
        return found != value.cloner_components.end() && found->kind == kind;
      };
      if (!has_kind(assignment.selection_id, ComponentResourceKind::selection_set) ||
          !has_kind(assignment.weight_map_id, ComponentResourceKind::weight_map)) return false;
    }
  }
  const auto validate_profile_ids = [&](const auto& profile) {
    for (const auto& point : profile)
      if (!is_uuid_v7(point.id.text()) || !identities.insert(point.id).second) return false;
    return true;
  };
  for (const auto& value : effectors_) {
    if (!validate_common(value) || !valid_effector_intent(value) ||
        !validate_profile_ids(value.step_progress_remap) ||
        !validate_profile_ids(value.shader_noise.remap) || !validate_profile_ids(value.sampler_remap) ||
        !validate_profile_ids(value.sound_envelope) || !validate_profile_ids(value.sound_response) ||
        !validate_profile_ids(value.sound_beats)) return false;
  }
  for (const auto& value : fields_) {
    if (value.point_reference && !valid_procedural_reference(*this, value.id, kFieldPointReference, AnimationValue{value.point_reference->text()})) return false;
    if (!validate_common(value) || !valid_field_intent(value) ||
        !validate_profile_ids(value.remap) || !validate_profile_ids(value.path_along_remap) ||
        !validate_profile_ids(value.noise.remap) || !validate_profile_ids(value.sound_envelope) ||
        !validate_profile_ids(value.sound_response) || !validate_profile_ids(value.sound_beats)) return false;
  }
  for (const auto& value : generate_modifiers_) {
    std::unordered_set<Uuid> assigned;
    for (const auto& assignment : value.cloner_effectors)
      if (!find_effector(assignment.effector_id) || !is_finite(assignment.strength) ||
          assignment.member_anchor > GeneratedMemberAnchor::baseline ||
          !assigned.insert(assignment.effector_id).second) return false;
  }
  const auto valid_field_assignments = [&](const std::vector<FieldAssignment>& assignments) {
    if (!valid_field_layers(assignments)) return false;
    for (const auto& layer : assignments) {
      if (!is_uuid_v7(layer.id.text()) || !identities.insert(layer.id).second ||
          (layer.kind == FieldLayerKind::source && !find_field(layer.field_id))) return false;
      for (const auto& point : layer.remap)
        if (!identities.insert(point.id).second) return false;
    }
    return true;
  };
  for(const auto& tag:surface_materials.all().tags)if(!valid_field_assignments(tag.fields))return false;
  // Text Fields lists (data-sources.md 9.6) and their number printing settings.
  for (const auto& text : texts_)
    if (!valid_field_assignments(text.field_assignments) || text_field_decimals_name(text.field_decimals).empty() ||
        text.field_decimal_sign > DataDecimal::comma) return false;
  for (const auto& image : images_)
    if (!valid_field_assignments(image.field_assignments) || image_fit_name(image.fit).empty()) return false;
  for (const auto& group : groups_)
    if ((!group_owns_fields(group) && !group.layout_fields.empty()) || !valid_field_assignments(group.layout_fields) ||
        (group.recording && (!valid_recording_overlay(*group.recording) || group.layout || group.filter_layer)) ||
        (group.perspective && (!valid_perspective(*group.perspective) || group.layout || group.filter_layer || group.recording))) return false;
  for (const auto& definition : style_definitions_)
    for (const auto& effect : definition.effects)
      if (!valid_field_assignments(effect.fields) || !valid_effect_field_sources(*this, effect.type, effect.fields)) return false;
  for (const auto& value : effectors_) {
    if (!valid_field_assignments(value.fields)) return false;
    if ((value.target_node_id && !contains_node(*value.target_node_id)) ||
        (value.spline_path_id && !is_curve_reference_source(*this, *value.spline_path_id))) return false;
  }
  for (const auto& value : fields_) {
    if (!valid_field_assignments(value.fields) || !valid_time_field_reference(*this, value)) return false;
    if (value.path_reference && !is_path_field_source(*this, *value.path_reference)) return false;
  }
  for (const auto& value : physics_forces_) if (!valid_field_assignments(value.fields)) return false;
  for (const auto& value : physics_constraints_) if (!valid_field_assignments(value.fields)) return false;
  for (const auto& value : bends_) {
    if (!valid_field_assignments(value.field_assignments) || !valid_modifier_input(value.input) ||
        std::ranges::any_of(value.field_assignments, [&](const auto& assignment) {
          return std::ranges::any_of(assignment.target_properties,
              [&](const std::string& target) {
                return target != "*" && target != kModifierFieldInfluence &&
                    !additional_modifier_field_target(value, target);
              });
        })) return false;
  }
  const auto generate_target_allowed = [](std::string_view target) {
    return target == "*" || target == "circle_packing.radius" || target == "circle_packing.mask" || target == "packing.scale" || target == "packing.mask" || target == kGenerateDistance ||
        target == kGenerateStrength || target == kOverlapTrimGap || target == kOutlineWidth ||
        target == kOutlineOffset || target == kExtrudeDirection ||
        target == kGridRandomOffsetX || target == kGridRandomScale ||
        target == kGridRandomRotation || target == kResampleTolerance ||
        target == kResampleSpacing || target == kRoundingRadius || target == kVertexBevelRadius ||
        target == kBezierHandlesAnchorSize || target == kBezierHandlesHandleSize ||
        target == kBezierHandlesTangentLength ||
        target == kTrimStart || target == kTrimEnd || target == kTrimOffset ||
        target == kSymmetryAngle || target == kSubdivideDivisions ||
        target == kSegmentizeLength || target == kWeldDistance ||
        target == kBridgeMaximumDistance || target == kBridgeCurvature ||
        target == kCloseGapsDistance || target == kExtendDistance || target == kCrossCutGapSize ||
        target == kTriangulateTargetCount ||
        target == kDelaunayDensity || target == kFlowStrength ||
        target == kScalarNoiseFrequency || target == kFlowCopies ||
        target == kInterpolateStrength || target == kInterpolateTension || target == kResampleTension ||
        target == kSubdivideTension || target == kSegmentizeTension;
  };
  for (const auto& value : generate_modifiers_) {
    if (!valid_circle_packing_intent(value.circle_packing) || !valid_growth_intent(value.growth) ||
        !valid_curve_interpolation(value.interpolate) || !valid_curve_interpolation(value.interpolation) || (value.kind == GenerateModifierKind::connect_nearest &&
         !value.field_assignments.empty()) ||
        !valid_field_assignments(value.field_assignments))
      return false;
    for (const auto& ref : {value.halftone.source, value.halftone.custom_shape, value.circle_packing.target, value.maze.cutters, value.maze.solution_source,
                            value.puzzle.outline_shape, value.puzzle.cut_lines, value.puzzle.tab_profile}) {
      if (!ref) continue;
      if (!object_of(*ref)) return false;
      for (std::optional<Uuid> cursor{value.id}; cursor; cursor = parent_of(*cursor))
        if (*cursor == *ref) return false;
    }
    // Shape Set entries are vector objects outside the generator's own branch.
    for (const auto& shape : value.halftone.shapes) {
      if (!object_of(shape) || raster.find_image(shape) || point_source(shape) || find_effector(shape) ||
          find_field(shape)) return false;
      for (std::optional<Uuid> cursor{value.id}; cursor; cursor = parent_of(*cursor))
        if (*cursor == shape) return false;
    }
    if (value.maze.solution_source && (!find_generate_modifier(*value.maze.solution_source) ||
        find_generate_modifier(*value.maze.solution_source)->kind != GenerateModifierKind::maze)) return false;
    if (value.maze.cutters && (raster.find_image(*value.maze.cutters) || point_source(*value.maze.cutters) ||
        find_effector(*value.maze.cutters) || find_field(*value.maze.cutters))) return false;
    if (!valid_puzzle_intent(value.puzzle)) return false;
    for (const auto& ref : {value.puzzle.outline_shape, value.puzzle.cut_lines, value.puzzle.tab_profile})
      if (ref && (raster.find_image(*ref) || point_source(*ref) || find_effector(*ref) || find_field(*ref))) return false;
    for (const auto& assignment : value.field_assignments)
      if (std::ranges::any_of(assignment.target_properties,
              [&](const std::string& target) {
                return !(value.kind == GenerateModifierKind::particle_system && (target == "particle.size" || target == "particle.color" || target == "particle.opacity")) &&
                    !(value.kind == GenerateModifierKind::speed_lines && speed_lines_field_target(target)) &&
                    !generate_target_allowed(target) && !additional_modifier_field_target(value, target);
              })) return false;
  }
  for (const auto& value : primitives_) if (!validate_common(value) || !valid_field_assignments(value.field_assignments) ||
      (intrinsic(value.id) && (!valid_primitive_intent(value) || !valid_primitive_field_targets(value)))) return false;
  std::unordered_map<Uuid,std::string> image_assets;
  for (const auto& value : images_) {
    if (!validate_common(value) || !valid_image(value)) return false;
    const auto key=value.locator+'|'+image_source_key(value);
    const auto [found,inserted]=image_assets.emplace(value.asset,key);
    if (!inserted && found->second!=key) return false;
  }
  for (const auto& value : paint_layers_)
    if (!validate_common(value) || !valid_paint_layer(value)) return false;
  for (const auto& value : point_generators_) {
    if (!validate_common(value) || !valid_point_generator(value)) return false;
    for(const auto& reference : {value.cloner_area_reference,value.cloner_path_reference,value.cloner_point_cloud_reference})
      if(reference && *reference==value.id)return false;
    for (const auto& a : value.effectors) if (!find_effector(a.effector_id)) return false;
  }
  for (const auto& value : point_clouds_) {
    if (!valid_point_source(value)) return false;
    for (const auto& a : value.effectors) if (!find_effector(a.effector_id)) return false;
    if (!validate_common(value) || value.points.size() > kMaximumPointCloudPoints ||
        !is_finite(value.display_size) || value.display_size < 1.0 ||
        value.display_size > 24.0) return false;
    for (const auto& point : value.points) {
      if (!is_uuid_v7(point.id.text()) || !identities.insert(point.id).second ||
          !is_finite(point.position.x) || !is_finite(point.position.y) ||
          std::abs(point.position.x) > kMaximumPointCloudCoordinate ||
          std::abs(point.position.y) > kMaximumPointCloudCoordinate ||
          !is_finite(point.rotation) || std::abs(point.rotation) > 1000000000.0 ||
          !valid_point_attributes(point) || !is_finite(point.value) || point.value < 0.0 || point.value > 1.0)
        return false;
    }
  }
  // A Path, or the flattened curve of a 3D Spline.
  const auto validate_curve = [&](const PathIntent& value) {
    for (const auto& tag : value.point_selection_tags)
      if (!identities.insert(tag.id).second) return false;
    if (!validate_common(value) || !valid_path_intent(value)) return false;
    for (const auto& contour : value.contours) {
      if (!identities.insert(contour.id).second) return false;
      for (const auto& anchor : contour.anchors)
        if (!identities.insert(anchor.id).second ||
            (anchor.binding && !find_group(anchor.binding->controller))) return false;
      for (const auto& segment : contour.segments)
        if (!identities.insert(segment).second) return false;
    }
    return true;
  };
  for (const auto& value : paths_)
    if (!validate_curve(value)) return false;
  for (const auto& value : splines_3d_)
    if (!validate_curve(value)) return false;
  if (!splines_3d.valid()) return false;
  const auto valid_material_source = [&](const AppearanceEntry& entry) {
    const auto present = [&](const std::optional<Uuid>& id) { return !id || contains_node(*id); };
    return present(entry.material.sdf_source) && present(entry.material.pattern_source) &&
        present(entry.material.curvature_source) && present(entry.material.thickness_source) && std::ranges::all_of(entry.material.curvature_occluders, [&](const Uuid& id) { return contains_node(id); });
  };
  if (!is_finite(timeline_.fps) || timeline_.fps <= 0.0 ||
      timeline_.fps > 1000.0 || timeline_.playback_start > timeline_.playback_end ||
      !is_finite(timeline_.shutter_angle) || timeline_.shutter_angle < 0 || timeline_.shutter_angle > 360)
    return false;
  std::unordered_map<Uuid, std::vector<Uuid>> reference_targets;
  std::set<std::pair<std::string, std::string>> track_addresses;
  for (const auto& layer : animation_layers()) {
    std::set<std::pair<std::string, std::string>> layer_addresses;
    if (!is_uuid_v7(layer.id.text()) || !identities.insert(layer.id).second || layer.name.empty() ||
        !contains_node(layer.root) || !is_finite(layer.weight) || layer.weight < 0.0 || layer.weight > 1.0 ||
        layer.references.size() != layer.tracks.size())
      return false;
    for (std::size_t index = 0; index < layer.mask.size(); ++index) {
      const auto& entry = layer.mask[index];
      if (!contains_node(entry.owner) || !animation_layer_contains(*this, layer, entry.owner) || entry.families == 0 ||
          (entry.families & ~kAnimationLayerAllFamilies) != 0 ||
          std::ranges::any_of(layer.mask.begin(), layer.mask.begin() + static_cast<std::ptrdiff_t>(index),
                              [&](const AnimationLayerMaskEntry& other) { return other.owner == entry.owner; }))
        return false;
    }
    for (const auto& track : layer.tracks) {
      if (!is_uuid_v7(track.id.text()) || !identities.insert(track.id).second ||
          track.value_type != AnimationValueType::number || !valid_animation_curve_time(track) ||
          !valid_animation_track_settings(track.value_type, track.settings) ||
          !layer_addresses.emplace(track.owner.text(), track.property).second ||
          !animation_layer_holdable_refusal(*this, layer, track.owner, track.property).empty() ||
          std::ranges::none_of(layer.references, [&](const AnimationLayerReference& reference) {
            return reference.owner == track.owner && reference.property == track.property && is_finite(reference.value);
          }))
        return false;
      for (const auto& key : track.keys) {
        const auto* value = std::get_if<double>(&key.value);
        if (!value || !is_finite(*value)) return false;
      }
    }
  }
  for (const auto& source : animation_sources()) {
    std::set<std::pair<std::string, std::string>> source_addresses;
    if (!is_uuid_v7(source.id.text()) || !identities.insert(source.id).second || source.name.empty() ||
        !is_finite(source.capture_fps) || source.capture_fps <= 0.0 || !is_finite(source.range_start) ||
        !is_finite(source.range_end) || source.range_end < source.range_start)
      return false;
    for (const auto& track : source.tracks) {
      if (!is_uuid_v7(track.id.text()) || !identities.insert(track.id).second ||
          !valid_animation_curve_time(track) || color_hue_route_name(track.color_hue_route).empty() ||
          !valid_animation_track_settings(track.value_type, track.settings) ||
          !animation_clip_channel_supported(track.property) ||
          !source_addresses.emplace(track.owner.text(), track.property).second)
        return false;
      for (const auto& key : track.keys)
        if (!animation_value_matches(track.value_type, key.value) || !finite_animation_value(key.value)) return false;
    }
    for (const auto& reference : source.references)
      if (!is_finite(reference.value)) return false;
    // One sheet per Drawing Layer slot, each a valid exposure list.
    for (std::size_t index = 0; index < source.sheets.size(); ++index) {
      const auto& sheet = source.sheets[index];
      DrawingSheetIntent timing;
      timing.exposures = sheet.exposures;
      if (!is_uuid_v7(sheet.layer.text()) || !valid_drawing_sheet(timing) ||
          std::any_of(source.sheets.begin(), source.sheets.begin() + static_cast<std::ptrdiff_t>(index),
                      [&](const AnimationSourceSheet& other) { return other.layer == sheet.layer; }))
        return false;
    }
    // GAME-031: events inside the range, ordered by frame, each with its own ID.
    if (source.events.size() > kAnimationSourceEvents) return false;
    for (std::size_t index = 0; index < source.events.size(); ++index) {
      const auto& event = source.events[index];
      if (!is_uuid_v7(event.id.text()) || !identities.insert(event.id).second || !valid_animation_event(event) ||
          event.frame < source.range_start || event.frame > source.range_end ||
          (index > 0 && event.frame < source.events[index - 1].frame))
        return false;
    }
  }
  for (const auto& clip : animation_clips()) {
    if (!is_uuid_v7(clip.id.text()) || !identities.insert(clip.id).second || !find_animation_source(clip.source) ||
        (clip.layer && !find_animation_layer(*clip.layer)) || !contains_node(clip.root) ||
        !animation_clip_timing_valid(clip) || !is_finite(clip.blend_in) || !is_finite(clip.blend_out) ||
        clip.blend_in < 0.0 || clip.blend_out < 0.0)
      return false;
    // A clip on a layer holds only the layer's numeric channels; Drawing Layer exposures play on Base.
    if (clip.layer &&
        (!find_animation_source(clip.source)->sheets.empty() ||
         std::ranges::any_of(find_animation_source(clip.source)->tracks, [](const AnimationTrack& track) {
           return track.value_type != AnimationValueType::number || !animation_layer_channel_supported(track.property);
         })))
      return false;
    for (std::size_t index = 0; index < clip.bindings.size(); ++index) {
      const auto& binding = clip.bindings[index];
      const auto earlier = clip.bindings.begin() + static_cast<std::ptrdiff_t>(index);
      if (std::any_of(clip.bindings.begin(), earlier, [&](const AnimationClipBinding& other) {
            return other.slot == binding.slot || other.target == binding.target;
          }))
        return false;
    }
    // Embedded IDs map IDs inside addresses, each once, never an object the clip binds.
    for (std::size_t index = 0; index < clip.embedded.size(); ++index) {
      const auto& entry = clip.embedded[index];
      const auto earlier = clip.embedded.begin() + static_cast<std::ptrdiff_t>(index);
      if (entry.slot.text().empty() || entry.target.text().empty() || animation_clip_binding_for_slot(clip, entry.slot) ||
          std::any_of(clip.embedded.begin(), earlier, [&](const AnimationClipBinding& other) { return other.slot == entry.slot; }))
        return false;
    }
  }
  for (const auto& track : base_animation_tracks()) {
    // A control channel needs the layer that owns it.
    if (animation_layer_control_property(track.property) && !find_animation_layer(track.owner)) return false;
    if (animation_clip_control_property(track.property) && !find_animation_clip(track.owner)) return false;
    if (track.property == kAnimationLayerBlend &&
        std::ranges::any_of(track.keys, [](const AnimationKey& key) {
          const auto* text = std::get_if<std::string>(&key.value);
          return !text || !parse_animation_layer_blend(*text);
        }))
      return false;
    if (!valid_animation_curve_time(track) || color_hue_route_name(track.color_hue_route).empty() ||
        !valid_animation_track_settings(track.value_type, track.settings)) return false;
    if (!is_uuid_v7(track.id.text()) ||
        !identities.insert(track.id).second || track.property.empty() ||
        !track_addresses.emplace(track.owner.text(), track.property).second)
      return false;
    if (track.property.starts_with(kTransformPrefix) &&
        animatable_property_type(*this, track.owner, track.property) != AnimationValueType::number) return false;
    if (const auto type = animatable_property_type(*this, track.owner,
                                                   track.property);
        type && *type != track.value_type)
      return false;
    if (track.value_type == AnimationValueType::reference &&
        (track.property != kInstanceSource || !find_instance(track.owner))) return false;
    auto effect_field = std::string_view(track.property);
    const auto* layer = field_layer_for_property(*this, track.owner, track.property);
    const auto color_component = parse_color_component_property(track.property);
    const auto* effect = !layer && !color_component && animatable_property_type(*this,track.owner,track.property)
        ? effect_animation_target(*this,track.owner,effect_field) : nullptr;
    double previous{};
    bool first = true;
    for (const auto& key : track.keys) {
      if (!valid_object_blend_key(*this, track.owner, track.property, key.value)) return false;
#include "composition_key_validation.inc"
#include "video_retime_key_validation.inc"
      if (color_component) {
        const auto* number = std::get_if<double>(&key.value);
        if (!number || !valid_color_component_value(color_component->component, *number)) return false;
      }
      if (procedural_animation_base(*this, track.owner, track.property) &&
          !valid_procedural_animation_value(*this, track.owner, track.property, key.value)) return false;
      if (is_layout_property(track.property) && !valid_layout_animation_value(*this, track.owner, track.property, key.value))
        return false;
      if (track.property == "filter_layer.application") {
        const auto* group = find_group(track.owner);
        if (group && group->filter_layer) {
          const auto* text = std::get_if<std::string>(&key.value);
          if (!text || !parse_filter_layer_application(*text)) return false;
        }
      }
      if (track.property == kBlendColorSpace && find_blend(track.owner)) {
        const auto* text = std::get_if<std::string>(&key.value);
        if (!text || !parse_blend_color_space(*text)) return false;
      }
      if ((track.property == kBlendShapeSpline || track.property == kBlendColorSpline) &&
          find_blend(track.owner)) {
        const auto* text = std::get_if<std::string>(&key.value);
        if (!text || !parse_blend_spline(*text)) return false;
      }
      if (track.property == kBooleanMode && find_boolean(track.owner)) {
        const auto* text = std::get_if<std::string>(&key.value);
        if (!text || !parse_boolean_mode(*text)) return false;
      }
      if (track.property == kBooleanCompoundWindingRule && find_boolean(track.owner)) {
        const auto* text = std::get_if<std::string>(&key.value);
        if (!text || !parse_compound_winding_rule(*text)) return false;
      }
      if ((track.property == kBooleanPunchExit || track.property == kBooleanPunchOutput) && find_boolean(track.owner)) {
        const auto* text = std::get_if<std::string>(&key.value);
        if (!text || !(track.property == kBooleanPunchExit ? parse_punch_exit(*text).has_value()
                                                           : parse_punch_output(*text).has_value())) return false;
      }
      if (track.property == kBlendSpacingMode && find_blend(track.owner)) {
        const auto* text = std::get_if<std::string>(&key.value);
        if (!text || !parse_blend_spacing(*text)) return false;
      }
      if (track.property == kBlendAlign && find_blend(track.owner)) {
        const auto* text = std::get_if<std::string>(&key.value);
        // Retained Path keys remain valid when the authored spine is cleared.
        if (!text || !parse_blend_alignment(*text)) return false;
      }
      if (track.value_type == AnimationValueType::optional_reference) {
        const auto* value = std::get_if<std::string>(&key.value);
        if (!value || (!value->empty() && !is_uuid_v7(*value))) return false;
        if (path_blur_reference_target(*this, track.owner, track.property) &&
            !valid_path_blur_reference(*this, key.value)) return false;
        if (effect_source_reference_target(*this, track.owner, track.property) &&
            !valid_effect_source_reference(*this, track.property, key.value)) return false;
        if (sdf_reference_target(*this, track.owner, track.property) &&
            !valid_sdf_reference(*this, key.value)) return false;
        if (procedural_reference_target(*this, track.owner, track.property)) {
          if (!valid_procedural_reference(*this, track.owner, track.property, key.value)) return false;
          if (procedural_geometry_reference(track.property) && !value->empty())
            reference_targets[track.owner].push_back(Uuid{*value});
        }
      }
      if (track.value_type == AnimationValueType::reference) {
        const auto* value = std::get_if<std::string>(&key.value);
        if (!value || !is_uuid_v7(*value) || !contains_node(Uuid{*value})) return false;
        reference_targets[track.owner].push_back(Uuid{*value});
      }
      if (effect && !valid_effect_animation_value(*effect,effect_field,key.value)) return false;
      if (masks.find(track.owner) && !valid_mask_object_value(track.property, key.value)) return false;
      if (layer && !color_component) {
        auto probe = *layer;
        if (!set_field_layer_property(probe, track.property, key.value)) return false;
      }
      if(track.property.starts_with("scalar_noise.")) {
        const auto field=node_noise_animation_field(track.property);
        const auto* settings=node_noise_animation_target(*this,track.owner);
        if(settings && visit_noise_animation_field(*settings,field,[](const auto&,double,double){return true;}) &&
            !valid_noise_animation_value(*settings,field,key.value)) return false;
      }
      auto material_field=std::string_view(track.property);
      if(const auto* material=material_animation_target(*this,track.owner,material_field))
        if(visit_material_animation_field(*material,material_field,[](const auto&,double,double){return true;}) &&
            !valid_material_animation_value(*material,material_field,key.value)) return false;
      material_field=track.property;
      if(const auto* material=path_material_animation_target(*this,track.owner,material_field))
        if(visit_material_animation_field(*material,material_field,[](const auto&,double,double){return true;}) &&
            !valid_material_animation_value(*material,material_field,key.value)) return false;
      auto compositing_field=std::string_view(track.property);
      if(const auto* entry=appearance_compositing_target(*this,track.owner,compositing_field))
        if(visit_appearance_compositing_field(*entry,compositing_field,[](const auto&,double,double){return true;}) &&
            !valid_appearance_compositing_value(*entry,compositing_field,key.value)) return false;
      auto stroke_field=std::string_view(track.property);
      if(const auto* stroke=stroke_animation_target(*this,track.owner,stroke_field))
        if(visit_stroke_animation_field(*stroke,stroke_field,[](const auto&,double,double){return true;}) &&
            !valid_stroke_animation_value(*stroke,stroke_field,key.value)) return false;
      auto noise_field=std::string_view(track.property);
      const auto* noise=material_noise_animation_target(*this,track.owner,noise_field);
      if(noise && visit_noise_animation_field(*noise,noise_field,[](const auto&,double,double){return true;}) &&
          !valid_noise_animation_value(*noise,noise_field,key.value,true)) return false;
      if (stop.stop_requested()) return false;
      const bool type_matches =
          (track.value_type == AnimationValueType::number &&
           std::holds_alternative<double>(key.value)) ||
          (track.value_type == AnimationValueType::integer &&
           std::holds_alternative<std::int64_t>(key.value)) ||
          (track.value_type == AnimationValueType::boolean &&
           std::holds_alternative<bool>(key.value)) ||
          ((track.value_type == AnimationValueType::text || reference_animation_type(track.value_type)) &&
           std::holds_alternative<std::string>(key.value)) ||
          (track.value_type == AnimationValueType::color &&
           std::holds_alternative<Color>(key.value));
      if (!is_uuid_v7(key.id.text()) ||
          !identities.insert(key.id).second || !type_matches ||
          !finite_animation_value(key.value) ||
          !valid_animation_tangents(key.tangents) ||
          (animation_property_requires_step(track.property)&&(key.interpolation!=AnimationInterpolation::step||key.procedure||key.departure_procedure)) ||
          (key.procedure && (track.value_type != AnimationValueType::number ||
                             !valid_animation_procedure(*key.procedure))) ||
          !valid_motion_connection(key.motion_connection) ||
          (key.departure_procedure && (track.value_type != AnimationValueType::number ||
                             !valid_animation_procedure(*key.departure_procedure))) ||
          (track.value_type != AnimationValueType::number &&
           key.tangents.mode != AnimationTangentMode::automatic) ||
          (!first && key.frame <= previous) ||
          (!continuous_animation_type(track.value_type) &&
           !animation_property_tweens_integers(track.property) &&
           key.interpolation != AnimationInterpolation::step))
        return false;
      previous = key.frame;
      first = false;
    }
  }

  const auto valid_material_ids = [&](const AppearanceEntry& entry) {
    const auto stops_valid = [&](const auto& stops) {
      for (const auto& stop : stops)
        if (!is_uuid_v7(stop.id.text()) || !identities.insert(stop.id).second ||
            !valid_gradient_stop_shape(stop)) return false;
      return true;
    };
    return stops_valid(entry.material.stops) && validate_profile_ids(entry.material.freeform_points) &&
        validate_profile_ids(entry.material.noise.remap) &&
        (!entry.path_length_material || (stops_valid(entry.path_length_material->stops) &&
         validate_profile_ids(entry.path_length_material->noise.remap)));
  };
  std::unordered_set<Uuid> appearance_owners;
  for (const auto& record : appearances_) {
    const auto* appearance_generate = find_generate_modifier(record.owner);
    const auto* appearance_group = find_group(record.owner);
    const bool drawable_owner = appearance_group || raster.find_image(record.owner) || raster.find_paint_layer(record.owner) ||
        find_text(record.owner) || find_boolean(record.owner) ||
        find_primitive(record.owner) || find_path(record.owner) ||
        find_blend(record.owner) || appearance_generate || point_source(record.owner) ||
        // A 3D Spline keeps the stroke and fill of the Path it was converted from; it does not draw them.
        splines_3d.find(record.owner);
    // A Mask's Style holds only its Mask FX.
    const bool mask_owner = masks.find(record.owner) && record.base_entries.empty();
    if ((!drawable_owner && !mask_owner) || !appearance_owners.insert(record.owner).second)
      return false;
    for (const auto& entry : record.base_entries) {
      if ((intrinsic(record.owner) && !valid_appearance_entry(entry)) || !valid_material_source(entry)) return false;
      for(const auto& part:entry.dash_pattern) if(!identities.insert(part.id).second) return false;
      if (!valid_material_ids(entry)) return false;
    }
    std::unordered_set<Uuid> ordered_tags;
    for (const auto& tag : record.style_tags)
      if (!ordered_tags.insert(tag).second) return false;
  }
  const auto appearance_generate_count = std::ranges::count_if(
      generate_modifiers_, [](const GenerateModifierIntent& value) {
        return value.kind == GenerateModifierKind::path_outline ||
            value.kind == GenerateModifierKind::sdf_blend ||
            value.kind == GenerateModifierKind::maze || value.kind == GenerateModifierKind::maze_solution ||
            value.kind == GenerateModifierKind::puzzle ||
            value.kind == GenerateModifierKind::edge_highlight ||
            value.kind == GenerateModifierKind::connect_nearest ||
            clones_child_sources(value.kind) || is_growth_kind(value.kind);
      });
  if (appearance_owners.size() < texts_.size() +
      booleans_.size() + primitives_.size() + paths_.size() + blends_.size() +
      appearance_generate_count) return false;
  for (const auto& blend : blends_)
    if (!this->appearance.appearance_of(blend.id)) return false;
  for (const auto& generate : generate_modifiers_)
    if ((generate.kind == GenerateModifierKind::path_outline ||
         generate.kind == GenerateModifierKind::sdf_blend ||
         generate.kind == GenerateModifierKind::maze || generate.kind == GenerateModifierKind::maze_solution ||
         generate.kind == GenerateModifierKind::puzzle ||
         generate.kind == GenerateModifierKind::edge_highlight ||
         generate.kind == GenerateModifierKind::connect_nearest ||
         clones_child_sources(generate.kind) || is_growth_kind(generate.kind)) &&
        !this->appearance.appearance_of(generate.id)) return false;
  for (const auto& definition : style_definitions_) {
    if (!is_uuid_v7(definition.id.text()) ||
        !identities.insert(definition.id).second) return false;
    for (const auto& entry : definition.entries) {
      if (!valid_appearance_entry(entry) || !valid_material_source(entry) ||
          !identities.insert(entry.id).second) return false;
      for(const auto& part:entry.dash_pattern) if(!identities.insert(part.id).second) return false;
      if (!valid_material_ids(entry)) return false;
    }
    for (const auto& effect : definition.effects) {
      if (effect.group) {
        const auto parent = std::ranges::find(definition.effects, *effect.group, &EffectEntry::id);
        const bool graph_parent = parent != definition.effects.end() && parent->type == EffectType::fx_graph;
        // An FX Baker sits at the root of a stack or inside an FX Graph, never in an FX Group.
        if ((effect.type == EffectType::fx_baker && !graph_parent) || parent == definition.effects.end() ||
            (!effect_container(parent->type) && !graph_parent) || (parent->type == EffectType::step &&
            effect.type == EffectType::step) || effect_descends_from(definition.effects, effect.id, effect.id)) return false;
      }
      // FX Graph shape and membership (fx_graph.hpp); Merge, Repeat End and Switch exist only
      // inside a graph.
      if (!valid_fx_graph(definition.effects, effect) ||
          (fx_graph_only_effect(effect.type) && !fx_graph_container_of(definition.effects, effect)) ||
          object_graph_only_effect(effect.type)) return false;  // object graph nodes only
#include "effect_reference_validation.inc"
#include "effect_profile_identity_validation.inc"
    }
  }
  if (!valid_document_audio_fx(*this, identities)) return false;
  for (const auto& tag : style_tags_) {
    const auto* style_owner = this->appearance.appearance_of(tag.owner);
    if (!style_owner || !is_uuid_v7(tag.id.text()) ||
        !identities.insert(tag.id).second ||
        std::ranges::count(style_owner->style_tags, tag.id) != 1 ||
        (!this->appearance.find_style_definition(tag.definition) && tag.enabled)) return false;
  }
  for (const auto& record : appearances_)
    for (const auto& tag : record.style_tags)
      if (!this->appearance.find_style_tag(tag)) return false;

  if (!valid_document_hierarchy(*this, owned)) return false;
  if (owned.size() != texts_.size() + groups_.size() +
                            instances_.size() + bends_.size() + booleans_.size() +
                            blends_.size() + generate_modifiers_.size() + effectors_.size() + fields_.size() +
                            primitives_.size() + paths_.size() +
                            images_.size() + paint_layers_.size() + (point_clouds_.size() + point_generators_.size()) + physics_constraints_.size() + physics_forces_.size() +
                            masks_.size() + splines_3d_.size()) return false;
  auto dependency = [&](auto&& self, const Uuid& node,
                        std::unordered_set<Uuid>& visiting,
                        std::unordered_set<Uuid>& done) -> bool {
    if (done.contains(node)) return true;
    if (!visiting.insert(node).second) return false;
    if (const auto* branch = find_fx_branch_source(node))
      if (valid_fx_branch_source(*this, *branch) && !std::ranges::all_of(fx_branch_capture_plan(*this, *branch, true).dependencies, [&](const auto& source) { return self(self, source, visiting, done); })) return false;
#include "mask_dependency_validation.inc"
    if (const auto* group = find_group(node); group && group->composition)
      if (!self(self, group->composition->source, visiting, done)) return false;
    if (const auto* board = find_artboard(node)) for (const auto& child : board->children)
      if (!self(self, child, visiting, done)) return false;
    if (const auto* instance = find_instance(node)) {
      if (!self(self, instance->source, visiting, done)) return false;
    }
    const PointGenerationIntent* points = find_point_generator(node);
    if (const auto* generator = find_generate_modifier(node)) {
#include "particle_dependency_validation.inc"
      if (clones_child_sources(generator->kind)) points = generator;
      for (const auto& target : {generator->halftone.source, generator->halftone.custom_shape,
                                generator->circle_packing.target, generator->maze.cutters, generator->maze.solution_source,
                                generator->puzzle.outline_shape, generator->puzzle.cut_lines, generator->puzzle.tab_profile})
        if (target && !self(self, *target, visiting, done)) return false;
      for (const auto& shape : generator->halftone.shapes)
        if (!self(self, shape, visiting, done)) return false;
    }
    if (points) for (const auto& target : {points->cloner_area_reference, points->cloner_path_reference,
                                          points->cloner_point_cloud_reference})
      if (target && !self(self, *target, visiting, done)) return false;
    if (const auto* bend=find_bend(node);bend&&bend->kind==DeformerKind::fit_curve&&bend->fit_curve.boundary)
      if (!self(self,*bend->fit_curve.boundary,visiting,done)) return false;
    if (const auto targets = reference_targets.find(node); targets != reference_targets.end())
      for (const auto& target : targets->second)
        if (!self(self, target, visiting, done)) return false;
    if (const auto* children = children_of(node)) {
      for (const auto& child : *children) {
        if (!self(self, child, visiting, done)) return false;
      }
    }
    visiting.erase(node); done.insert(node); return true;
  };
  std::unordered_set<Uuid> done;
  done.reserve(owned.size());
  for (const auto& board : artboards_) {
    std::unordered_set<Uuid> visiting;
    for (const auto& root : board.children) {
      if (!dependency(dependency, root, visiting, done)) return false;
    }
  }
  return true;
}
}  // namespace vecto::core
