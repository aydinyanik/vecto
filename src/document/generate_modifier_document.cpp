#include "vecto/core/document.hpp"
#include "vecto/core/reference_animation.hpp"
#include "vecto/core/particle_references.hpp"
#include "vecto/core/transform_prefix.hpp"
#include "vecto/core/physics.hpp"
#include "transform_validation.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <utility>

namespace vecto::core {
namespace {

using detail::finite_invertible_transform;

bool prepare_particle_replacement(const Document& document, const GenerateModifierIntent& before,
                                  GenerateModifierIntent& replacement) {
  if (replacement.kind != GenerateModifierKind::particle_system) return true;
  if ((before.kind != replacement.kind || !same_procedural_geometry_references(before, replacement)) &&
      !valid_particle_references(document, replacement, &before)) return false;
  if (!std::ranges::equal(before.particles.bursts, replacement.particles.bursts, {}, &ParticleBurst::id, &ParticleBurst::id))
    for (const auto& track : document.base_animation_tracks()) {
      if (track.owner != replacement.id || !track.property.starts_with("particle.burst.")) continue;
      const auto burst = particle_component_identity(track.property, "particle.burst.");
      if (burst && std::ranges::find(replacement.particles.bursts, *burst, &ParticleBurst::id) == replacement.particles.bursts.end()) return false;
    }
  if (const auto* group = replacement.particles.prototypes != before.particles.prototypes && replacement.particles.prototypes
          ? document.find_group(*replacement.particles.prototypes) : nullptr)
    for (const auto& child : group->children)
      if (particle_vector_source(document, child) && std::ranges::find(replacement.particles.prototype_bindings, child, &ParticlePrototypeBinding::prototype) == replacement.particles.prototype_bindings.end())
        replacement.particles.prototype_bindings.push_back({child, 1, {}});
  return true;
}

}  // namespace

bool valid_generate_modifier(const GenerateModifierIntent& value) noexcept {
  if (!valid_automata(value.automata)) return false;
  const auto& bevel = value.vertex_bevel;
  if (!is_finite(bevel.radius) || bevel.radius < 0 || bevel.radius > 1e6 ||
      !is_finite(bevel.minimum_angle) || bevel.minimum_angle < 0 || bevel.minimum_angle > 180 ||
      !is_finite(bevel.maximum_angle) || bevel.maximum_angle < 0 || bevel.maximum_angle > 180 ||
      !is_finite(bevel.patch_bias) || bevel.patch_bias < -1 || bevel.patch_bias > 1 ||
      vertex_bevel_style_name(bevel.style).empty()) return false;
  const auto& handles = value.bezier_handles;
  const auto valid_size = [](double size) { return is_finite(size) && size >= 0 && size <= kBezierHandlesMaximumSize; };
  if (marker_shape_name(handles.anchor_shape).empty() || marker_shape_name(handles.handle_shape).empty() ||
      !valid_size(handles.anchor_size) || !valid_size(handles.handle_size) || !is_finite(handles.rotation) ||
      !is_finite(handles.tangent_length) || handles.tangent_length < 0 ||
      handles.tangent_length > kBezierHandlesMaximumLength) return false;
  if (!valid_particle_intent(value.particles)) return false;
  if (!valid_edge_highlight(value.highlight)) return false;
  if (!valid_maze_intent(value.maze)) return false;
  if (!valid_puzzle_intent(value.puzzle)) return false;
  if (value.kind == GenerateModifierKind::trail && !valid_trail_intent(value.trail)) return false;
  if (!valid_repeat_intent(value.repeat)) return false;
  if (!valid_transform_modifier(value.transform_modifier)) return false;
  if (!valid_image_trace_intent(value.image_trace)) return false;
  if (value.kind == GenerateModifierKind::overlap_trim && value.distance < 0.0) return false;
  const bool valid_cloner = valid_cloner_intent(value);
  const bool kind_distance =
      (value.kind != GenerateModifierKind::sdf_blend &&
       value.kind != GenerateModifierKind::extrude) || value.distance > 0.0;
  return is_uuid_v7(value.id.text()) && finite_invertible_transform(value.transform) && valid_trim_intent(value.trim) &&
      is_finite(value.cross_cut.gap_size) && value.cross_cut.gap_size >= 0.0 && value.cross_cut.gap_size <= 1e6 &&
      !resample_mode_name(value.resample_mode).empty() &&
      valid_curve_interpolation(value.interpolate) && valid_curve_interpolation(value.interpolation) &&
      !loom_connection_name(value.loom_connection).empty() &&
      !blend_spline_name(value.loom_spline).empty() &&
      !extend_curve_mode_name(value.extend_mode).empty() &&
      is_finite(value.extend_distance) && value.extend_distance >= 0.0 &&
      value.extend_frames_back <= kMaximumExtendStabilizationFrames &&
      value.extend_frames_forward <= kMaximumExtendStabilizationFrames &&
      (!value.packing.scale_field || is_uuid_v7(value.packing.scale_field->text())) &&
      (!value.packing.mask_field || is_uuid_v7(value.packing.mask_field->text())) &&
      (value.kind != GenerateModifierKind::halftone || valid_halftone_intent(value.halftone)) &&
      valid_speed_lines_intent(value.speed_lines) &&
      valid_circle_packing_intent(value.circle_packing) &&
      valid_cloner && valid_growth_intent(value.growth) && valid_packing_intent(value.packing) && is_finite(value.distance) && kind_distance &&
      is_finite(value.outline_offset) && is_finite(value.outline_width) &&
      value.outline_width >= 0.0 && is_finite(value.strength) &&
      value.strength >= 0.0 && value.strength <= 100.0 &&
      is_finite(value.morph_progress) && value.morph_progress >= 0.0 && value.morph_progress <= 1.0 &&
      is_finite(value.direction) && is_finite(value.vanishing_point.x) &&
      is_finite(value.vanishing_point.y) && is_finite(value.focal_length) &&
      value.focal_length > 0.0 && value.columns >= 1 && value.columns <= 256 &&
      value.rows >= 1 && value.rows <= 256 && is_finite(value.grid_width) &&
      is_finite(value.grid_height) && value.grid_width > 0.0 &&
      value.grid_height > 0.0 && is_finite(value.random_offset.x) &&
      is_finite(value.random_offset.y) && is_finite(value.random_scale) &&
      value.random_scale >= 0.0 && is_finite(value.random_scale_bias) &&
      value.random_scale_bias >= -1.0 && value.random_scale_bias <= 1.0 &&
      is_finite(value.random_rotation) && is_finite(value.tolerance) &&
      value.tolerance > 0.0 && is_finite(value.spacing) && value.spacing > 0.0 &&
      is_finite(value.radius) && value.radius >= 0.0 && is_finite(value.start) &&
      is_finite(value.end) && value.start >= 0.0 && value.start <= 1.0 &&
      value.end >= 0.0 && value.end <= 1.0 && is_finite(value.range_offset) &&
      is_finite(value.symmetry_center.x) && is_finite(value.symmetry_center.y) &&
      value.symmetry_axes >= 1 && value.symmetry_axes <= 16 &&
      is_finite(value.symmetry_angle) && value.subdivisions >= 2 &&
      value.subdivisions <= 256 && is_finite(value.segment_length) &&
      value.segment_length > 0.0 && is_finite(value.weld_distance) &&
      value.weld_distance > 0.0 && is_finite(value.bridge_max_distance) &&
      value.bridge_max_distance > 0.0 && is_finite(value.bridge_curvature) &&
      std::abs(value.bridge_curvature) <= 1.0 && is_finite(value.close_gap_distance) &&
      value.close_gap_distance > 0.0 && value.target_triangles >= 1 &&
      value.target_triangles <= 256 && is_finite(value.delaunay_density) &&
      value.delaunay_density >= 0.01 && value.delaunay_density <= 1.0 &&
      value.trail_copies >= 1 && value.trail_copies <= 256 &&
      is_finite(value.trail_strength) && value.trail_strength >= 0.0 &&
      is_finite(value.trail_normal_offset) && !outline_alignment_name(value.trail_alignment).empty() &&
      valid_scalar_noise_settings(value.trail_noise) &&
      value.trail_warp_detail >= 1 && value.trail_warp_detail <= 32 &&
      std::ranges::all_of(value.trail_profile, [](double profile) {
        return is_finite(profile) && profile >= 0.0 && profile <= 1.0;
      }) && ((value.kind != GenerateModifierKind::connect_nearest &&
              value.kind != GenerateModifierKind::point_loom) ||
             value.field_assignments.empty()) &&
      is_finite(value.connect_max_distance) &&
      value.connect_max_distance > 0.0 &&
      value.connect_max_distance <= kMaximumConnectNearestDistance &&
      value.connect_links >= 1 &&
      value.connect_links <= kMaximumConnectNearestLinks &&
      is_uuid_v7(value.primary_fill.id.text()) &&
      is_uuid_v7(value.secondary_fill.id.text()) &&
      is_uuid_v7(value.tertiary_fill.id.text());
}

namespace {

// Bezier Handles' part defaults: grey Lines, white Handles with a dark outline, violet Anchors,
// listed bottom to top in their paint order.
ObjectAppearanceIntent bezier_handles_appearance(const Uuid& owner) {
  const auto entry = [](AppearanceEntryKind kind, AppearancePart part, Color color) {
    AppearanceEntry result;
    result.id = make_uuid_v7();
    result.kind = kind;
    result.part = part;
    result.color = color;
    if (kind == AppearanceEntryKind::stroke) result.stroke_width = 1.0;
    return result;
  };
  return {owner, {entry(AppearanceEntryKind::stroke, AppearancePart::lines, {122, 122, 122, 255}),
                  entry(AppearanceEntryKind::fill, AppearancePart::handles, {255, 255, 255, 255}),
                  entry(AppearanceEntryKind::stroke, AppearancePart::handles, {58, 58, 58, 255}),
                  entry(AppearanceEntryKind::fill, AppearancePart::anchors, {143, 125, 255, 255})}, {}};
}

ObjectAppearanceIntent generated_appearance(const GenerateModifierIntent& value) {
  if (value.kind == GenerateModifierKind::bezier_handles) return bezier_handles_appearance(value.id);
  AppearanceEntry fill;
  fill.id = make_uuid_v7();
  fill.kind = AppearanceEntryKind::fill;
  fill.color = value.kind == GenerateModifierKind::extrude
      ? value.tertiary_fill.color : value.primary_fill.color;
  if (value.kind == GenerateModifierKind::edge_highlight) fill.color = {255, 255, 255, 255};
  AppearanceEntry stroke;
  stroke.id = make_uuid_v7();
  stroke.kind = AppearanceEntryKind::stroke;
  const bool connects_points =
      value.kind == GenerateModifierKind::connect_nearest ||
      value.kind == GenerateModifierKind::point_loom || value.kind == GenerateModifierKind::maze || is_growth_kind(value.kind);
  fill.enabled = !connects_points;
  stroke.enabled = connects_points;
  stroke.color = connects_points ? value.primary_fill.color
                                  : StrokeIntent{}.color;
  if (value.kind == GenerateModifierKind::maze) { stroke.color = StrokeIntent{}.color; stroke.stroke_width = 1.5; }
  if (value.kind == GenerateModifierKind::maze_solution) {
    stroke.enabled = true; stroke.color = {220, 45, 55, 255}; stroke.stroke_width = 1.5;
    return {value.id, {stroke}, {}};
  }
  if (value.kind == GenerateModifierKind::trail) {
    stroke.enabled = true;
    stroke.stroke_width = 6;
    return {value.id, {stroke}, {}};
  }
  // Puzzle pieces keep their sources' appearance; this Stroke draws the Cut Lines output.
  if (value.kind == GenerateModifierKind::puzzle) {
    stroke.enabled = true;
    stroke.color = StrokeIntent{}.color;
    stroke.stroke_width = 1.0;
    return {value.id, {stroke}, {}};
  }
  return {value.id, {fill, stroke}, {}};
}

std::string display_name(GenerateModifierKind kind) {
  std::string result{generate_modifier_kind_name(kind)};
  bool capitalize = true;
  for (char& character : result) {
    if (character == '-') {
      character = ' ';
      capitalize = true;
    } else if (capitalize) {
      character = static_cast<char>(std::toupper(static_cast<unsigned char>(character)));
      capitalize = false;
    }
  }
  if (kind == GenerateModifierKind::sdf_blend) result = "SDF Blend";
  if (kind == GenerateModifierKind::circle_packing) result = "Circle Packer";
  if (kind == GenerateModifierKind::connect_nearest)
    result = "Connect Nearest Points";
  if (kind == GenerateModifierKind::repeat_step) result = "Step";
  return result;
}

}  // namespace

void migrate_packing_field_references(GenerateModifierIntent& value) {
  if(value.kind!=GenerateModifierKind::packing)return;
  const auto migrate=[&](std::optional<Uuid>& reference,std::string_view target) {
    if(!reference)return;
    const bool present=std::ranges::any_of(value.field_assignments,[&](const auto& assignment) {
      return assignment.field_id==*reference && (std::ranges::find(assignment.target_properties,"*")!=assignment.target_properties.end() ||
          std::ranges::find(assignment.target_properties,target)!=assignment.target_properties.end());
    });
    if(!present) {
      const auto compatible=std::ranges::find_if(value.field_assignments,[&](const auto& assignment) {
        return assignment.field_id==*reference && assignment.blend_mode==FieldBlendMode::multiply && assignment.strength==1.0;
      });
      if(compatible!=value.field_assignments.end())compatible->target_properties.push_back(std::string(target));
      else value.field_assignments.push_back({*reference,FieldBlendMode::multiply,1.0,{std::string(target)}});
    }
    reference.reset();
  };
  migrate(value.packing.scale_field,"packing.scale");
  migrate(value.packing.mask_field,"packing.mask");
}

const std::vector<GenerateModifierIntent>& Document::generate_modifiers() const noexcept {
  return generate_modifiers_;
}

const GenerateModifierIntent* Document::find_generate_modifier(
    const Uuid& id) const noexcept {
  return indexed(generate_modifiers_, id);
}

Uuid Document::create_generate_modifier(
    GenerateModifierKind kind, const HierarchyTarget& target,
    TransformIntent transform, Point size) {
  const auto* board = find_artboard(target.artboard);
  const bool eligible_parent = !target.parent || children_of(*target.parent) != nullptr;
  if (!board || !eligible_parent || board->locks.contains(LockScope::hierarchy) ||
      (target.parent && effective_lock(*target.parent, LockScope::hierarchy, true))) return {};

  GenerateModifierIntent value;
  value.id = make_uuid_v7();
  value.primary_fill.id = make_uuid_v7();
  value.secondary_fill.id = make_uuid_v7();
  value.tertiary_fill.id = make_uuid_v7();
  value.kind = kind;
  value.name = display_name(kind);
  value.transform = std::move(transform);
  value.grid_width = size.x;
  value.grid_height = size.y;
  if (kind == GenerateModifierKind::flow_trails) value.trail_noise.remap = default_noise_remap();
  if (kind == GenerateModifierKind::trail) {
    value.trail.thickness_remap = default_trail_remap();
    value.trail.speed_remap = default_trail_remap();
  }
  if (kind == GenerateModifierKind::halftone) {
    value.halftone = HalftoneIntent{};
    value.halftone.width = std::clamp(size.x, 1.0, 100000.0);
    value.halftone.height = std::clamp(size.y, 1.0, 100000.0);
    auto& h = value.halftone;
    // Fit the initial density to the creation frame. Later extent edits retain
    // the authored spacing; ceil counts also bound the staggered lattice.
    h.spacing = std::max(h.spacing, std::ceil(std::sqrt(h.width*h.height/65536.0)*10)/10);
    while (std::ceil(h.width/h.spacing)*std::ceil(h.height/h.spacing) > 65536)
      h.spacing = std::round(h.spacing*10+1)/10;
  }
  if (kind == GenerateModifierKind::speed_lines) {
    // The frame fits the creation size; the clear zone and line reach scale with it.
    auto& s = value.speed_lines;
    s = SpeedLinesIntent{};
    s.frame_width = std::clamp(size.x, 1.0, kSpeedLinesMaximumFrame);
    s.frame_height = std::clamp(size.y, 1.0, kSpeedLinesMaximumFrame);
    s.lines.clear_width = std::round(s.frame_width * .1875);
    s.lines.clear_height = std::round(s.frame_height * .2222);
    s.lines.length = std::round(std::min(std::hypot(s.frame_width, s.frame_height) * .64, 100000.0));
  }
  // Role colors come from GenerateModifierIntent, also used by field resets.
  if (!valid_generate_modifier(value)) return {};
  append(generate_modifiers_, value);
  if (!attach(value.id, target)) {
    pop_back(generate_modifiers_);
    return {};
  }
  if (kind == GenerateModifierKind::path_outline ||
      kind == GenerateModifierKind::sdf_blend ||
      kind == GenerateModifierKind::trail ||
      kind == GenerateModifierKind::edge_highlight ||
      kind == GenerateModifierKind::extrude ||
       kind == GenerateModifierKind::connect_nearest ||
       kind == GenerateModifierKind::point_loom || kind == GenerateModifierKind::maze || kind == GenerateModifierKind::maze_solution || kind == GenerateModifierKind::puzzle ||
       kind == GenerateModifierKind::bezier_handles || is_growth_kind(kind)) {
    append(appearances_, generated_appearance(value));
  } else if (clones_child_sources(kind)) {
    append(appearances_, ObjectAppearanceIntent{value.id, {}, {}});
  }
  if (kind == GenerateModifierKind::particle_system) {
    append(appearances_, generated_appearance(value));
    if (!physics.physics_world(target.artboard)) {
      PhysicsWorldIntent clock;
      clock.artboard = target.artboard;
      clock.origin = {board->width * .5, board->height * .5};
      clock.start_frame = timeline(target.artboard).playback_start;
      if (!physics.set_physics_world(clock)) return {};
    }
  }
  mark_changed({value.id}, true);
  return value.id;
}

bool Document::replace_generate_modifier(
    const Uuid& id, GenerateModifierIntent replacement) noexcept {
  auto* found = mutable_find<GenerateModifierIntent>(id);
  if (found && !prepare_particle_replacement(*this, *found, replacement)) return false;
  if (!found || replacement.id != id || replacement.parent != found->parent ||
      replacement.children != found->children ||
      replacement.primary_fill.id != found->primary_fill.id ||
      replacement.secondary_fill.id != found->secondary_fill.id ||
      replacement.tertiary_fill.id != found->tertiary_fill.id ||
      !valid_generate_modifier(replacement)) return false;
  if (!same_procedural_geometry_references(*found, replacement)) {
    Document validation = *this;
    *validation.mutable_find<GenerateModifierIntent>(id) = replacement;
    if (!validation.finite()) return false;
  }
  migrate_packing_field_references(replacement);
  *found = std::move(replacement);
  if ((found->kind == GenerateModifierKind::path_outline ||
       found->kind == GenerateModifierKind::sdf_blend ||
       found->kind == GenerateModifierKind::trail ||
       found->kind == GenerateModifierKind::edge_highlight ||
       found->kind == GenerateModifierKind::extrude ||
        found->kind == GenerateModifierKind::connect_nearest ||
        found->kind == GenerateModifierKind::point_loom || found->kind == GenerateModifierKind::maze || found->kind == GenerateModifierKind::maze_solution || found->kind == GenerateModifierKind::puzzle ||
        found->kind == GenerateModifierKind::bezier_handles || is_growth_kind(found->kind)) &&
      !appearance.appearance_of(id))
    append(appearances_, generated_appearance(*found));
  mark_changed({id}, false);
  return true;
}

bool Document::replace_generate_modifiers(
    std::vector<GenerateModifierIntent> replacements) noexcept {
  if (replacements.empty()) return false;
  std::vector<Uuid> changed;
  changed.reserve(replacements.size());
  for (auto& replacement : replacements) {
    const auto* found = find_generate_modifier(replacement.id);
    if (found && !prepare_particle_replacement(*this, *found, replacement)) return false;
    if (!found || replacement.parent != found->parent ||
        replacement.children != found->children ||
        replacement.primary_fill.id != found->primary_fill.id ||
        replacement.secondary_fill.id != found->secondary_fill.id ||
        replacement.tertiary_fill.id != found->tertiary_fill.id ||
        !valid_generate_modifier(replacement)) return false;
    changed.push_back(replacement.id);
  }
  if (std::ranges::any_of(replacements, [&](const auto& value) {
        return !same_procedural_geometry_references(*find_generate_modifier(value.id), value);
      })) {
    Document validation = *this;
    for (const auto& value : replacements)
      *validation.mutable_find<GenerateModifierIntent>(value.id) = value;
    if (!validation.finite()) return false;
  }
  for (auto& replacement : replacements) {
    migrate_packing_field_references(replacement);
    auto* stored = mutable_find<GenerateModifierIntent>(replacement.id);
    *stored = std::move(replacement);
    if ((stored->kind == GenerateModifierKind::path_outline ||
         stored->kind == GenerateModifierKind::sdf_blend ||
         stored->kind == GenerateModifierKind::trail ||
          stored->kind == GenerateModifierKind::maze || stored->kind == GenerateModifierKind::maze_solution || stored->kind == GenerateModifierKind::puzzle ||
         stored->kind == GenerateModifierKind::edge_highlight ||
         stored->kind == GenerateModifierKind::extrude ||
          stored->kind == GenerateModifierKind::connect_nearest ||
          stored->kind == GenerateModifierKind::point_loom || stored->kind == GenerateModifierKind::bezier_handles ||
          is_growth_kind(stored->kind)) &&
        !appearance.appearance_of(stored->id))
      append(appearances_, generated_appearance(*stored));
  }
  mark_changed(std::move(changed), false);
  return true;
}

}  // namespace vecto::core
