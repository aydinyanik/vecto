#include "vecto/core/document.hpp"
#include "vecto/core/deformer_target_animation.hpp"
#include "vecto/core/mobius_deformer.hpp"
#include "vecto/core/julia_deformer.hpp"
#include "vecto/core/grid_snap_deformer.hpp"
#include "vecto/core/grid_warp_animation.hpp"
#include "vecto/core/inflate_deformer.hpp"
#include "vecto/core/angle_snap_deformer.hpp"
#include "vecto/core/transform_prefix.hpp"
#include "vecto/core/profile_animation.hpp"
#include "vecto/core/spirograph_deformer.hpp"
#include "vecto/core/physics_constraint.hpp"
#include "replacement_validation.hpp"
#include "transform_validation.hpp"

#include <algorithm>
#include <cctype>
#include <utility>

namespace vecto::core {
namespace {

using detail::finite_invertible_transform;

bool finite_point(Point point) noexcept {
  return is_finite(point.x) && is_finite(point.y);
}

bool valid_radial_profile(const std::vector<SplineProfilePoint>& points) {
  if (points.size() < 2 || points.size() > 64) return false;
  auto bounded = points;
  for (const auto& point : points)
    if (!is_uuid_v7(point.id.text()) ||
        std::ranges::count(points, point.id, &SplineProfilePoint::id) != 1 ||
        !is_finite(point.position) || !is_finite(point.value) ||
        !finite_point(point.in_handle) || !finite_point(point.out_handle)) return false;
  bound_sampled_profile(bounded, 0.0, 1.0, false, 0.0);
  return bounded == points;
}

} // namespace

bool valid_deformer_intent(const BendIntent &value) noexcept {
  if (value.kind == DeformerKind::fit_curve) {
    const auto& fit = value.fit_curve;
    if ((fit.boundary && !is_uuid_v7(fit.boundary->text())) ||
        !is_finite(fit.strength) || fit.strength < 0 || fit.strength > 100 ||
        !is_finite(fit.preservation) || fit.preservation < 0 || fit.preservation > 100 ||
        !is_finite(fit.smoothing) || fit.smoothing < 0 || fit.smoothing > 1'000'000 ||
        !is_finite(fit.offset) || fit.offset < 0 || fit.offset > 1) return false;
  }
  if (value.kind == DeformerKind::slice_extend && !valid_slice_extend(value.slice_extend)) return false;
  if (value.kind == DeformerKind::rig_binding && !valid_rig_binding(value.rig_binding)) return false;
  if (value.kind == DeformerKind::angle_snap)
    for (const auto property : kAngleSnapProperties)
      if (!visit_angle_snap_parameter(value, property, [](double number, double low, double high) {
            return is_finite(number) && number >= low && number <= high;
          })) return false;
  if (value.kind == DeformerKind::inflate)
    for (const auto property : kInflateProperties)
      if (!visit_inflate_parameter(value, property, [](double number, double low, double high) {
            return is_finite(number) && number >= low && number <= high;
          })) return false;
  if (value.kind == DeformerKind::grid_snap)
    for (const auto property : kGridSnapProperties)
      if (!visit_grid_snap_parameter(value, property, [](double number, double low, double high) {
            return is_finite(number) && number >= low && number <= high;
          })) return false;
  if (value.kind == DeformerKind::stroke_width &&
      (!is_finite(value.stroke_width_scale) || value.stroke_width_scale < 0.0 ||
       value.stroke_width_scale > 1000.0)) return false;
  if (value.kind == DeformerKind::spirograph) {
    if (!valid_radial_profile(value.spirograph.radius_profile) ||
        spirograph_alignment_name(value.spirograph.alignment).empty()) return false;
    for (const auto property : kSpirographProperties)
      if (!visit_spirograph_parameter(value, property, [](double number, double low, double high) {
            return is_finite(number) && number >= low && number <= high;
          })) return false;
  }
  // Wave profile settings are retained across kinds, so they are always checked.
  const auto& wave = value.wave;
  if (!is_finite(wave.skew) || std::abs(wave.skew) > 100.0 || !is_finite(wave.roundness) ||
      wave.roundness < 0.0 || wave.roundness > 100.0 || !is_finite(wave.fullness) ||
      wave.fullness < 0.0 || wave.fullness > 100.0 || wave.waveform > WaveWaveform::loop ||
      wave.bias > WaveBias::alternating || value.space_mode > DeformerSpaceMode::angular) return false;
  if (value.kind == DeformerKind::julia)
    for (const auto property : kJuliaProperties)
      if (!visit_julia_parameter(value, property, [](double number, double low, double high) {
            return is_finite(number) && number >= low && number <= high;
          })) return false;
  if (value.kind == DeformerKind::mobius)
    for (const auto property : kMobiusProperties)
      if (!visit_mobius_parameter(value, property, [](double number, double low, double high) {
            return is_finite(number) && number >= low && number <= high;
          })) return false;
  const bool finite_corners =
      std::ranges::all_of(value.envelope_corners, finite_point) &&
      value.envelope_coordinate_mode <= EnvelopeCoordinateMode::destinations &&
      value.envelope_interpolation <= EnvelopeInterpolation::perspective;
  const bool grid_shape = value.grid_columns >= 2 && value.grid_columns <= 16 &&
                          value.grid_rows >= 2 && value.grid_rows <= 16;
  const bool grid_content =
      value.kind != DeformerKind::grid_warp ||
      (value.grid_knots.size() ==
           static_cast<std::size_t>(value.grid_columns) * value.grid_rows &&
       std::ranges::all_of(value.grid_knots, [](const GridWarpKnot &knot) {
         return is_uuid_v7(knot.id.text()) && finite_point(knot.position) &&
                finite_point(knot.handle_u) && finite_point(knot.handle_v);
       }));
  bool valid_remap =
      value.noise.remap.size() >= 2 && value.noise.remap.size() <= 64;
  double previous = -1.0;
  for (const auto &point : value.noise.remap) {
    const Point in{point.position + point.in_handle.x,
                   point.value + point.in_handle.y};
    const Point out{point.position + point.out_handle.x,
                    point.value + point.out_handle.y};
    valid_remap = valid_remap && is_uuid_v7(point.id.text()) &&
                  std::ranges::count(value.noise.remap,point.id,&SplineProfilePoint::id)==1 && is_finite(point.position) &&
                  is_finite(point.value) && finite_point(point.in_handle) &&
                  finite_point(point.out_handle) && point.position >= 0.0 &&
                  point.position <= 1.0 && point.position > previous &&
                  point.value >= -1.0 && point.value <= 1.0 && in.x >= 0.0 &&
                  in.x <= 1.0 && out.x >= 0.0 && out.x <= 1.0 && in.y >= -1.0 &&
                  in.y <= 1.0 && out.y >= -1.0 && out.y <= 1.0;
    previous = point.position;
  }
  valid_remap = valid_remap && value.noise.remap.front().position == 0.0 &&
                value.noise.remap.back().position == 1.0;
  const bool valid_targets =
      !deformer_targets_material(value.targets) ||
      deformer_has_material_point_map(value);
  return valid_targets && valid_radial_profile(value.radial_scale_profile) &&
         valid_radial_profile(value.radial_rotation_profile) &&
         valid_radial_profile(value.spline_scale_profile) &&
         valid_radial_profile(value.spline_rotation_profile) &&
         is_finite(value.inversion_strength) && value.inversion_strength >= 0.0 &&
         value.inversion_strength <= 1.0 && is_finite(value.inversion_center_limit) &&
         value.inversion_center_limit >= 0.001 && value.inversion_center_limit <= 1.0 &&
         is_finite(value.radial_scale) && value.radial_scale >= 0.0 && value.radial_scale <= 100.0 &&
         is_finite(value.radial_rotation) && std::abs(value.radial_rotation) <= 360000.0 &&
         finite_invertible_transform(value.transform) && is_finite(value.strength) &&
         is_finite(value.amplitude) && is_finite(value.frequency) &&
         value.frequency >= 0.0 && is_finite(value.phase) &&
         is_finite(value.amount) && is_finite(value.width) &&
         is_finite(value.height) && value.width > 0.0 && value.height > 0.0 &&
         is_finite(value.start) && is_finite(value.end) && value.start >= 0.0 &&
         value.start <= 1.0 && value.end >= 0.0 && value.end <= 1.0 &&
         value.start <= value.end && finite_corners &&
         is_finite(value.perspective_horizontal) &&
         is_finite(value.perspective_vertical) && grid_shape && grid_content &&
         is_finite(value.noise_strength) &&
         std::abs(value.noise_strength) <= 1000000.0 &&
         is_finite(value.noise_offset) && value.noise_offset >= -0.5 &&
         value.noise_offset <= 0.5 && is_finite(value.noise_direction) &&
          valid_scalar_noise_settings(value.noise) &&
          value.noise_iterations >= 1 && value.noise_iterations <= 128 &&
          valid_remap &&
          is_finite(value.spline_offset) &&
          (value.spline_fit == SplineFitMode::stretch || value.spline_fit == SplineFitMode::keep_size) &&
          (value.spline_boundary == SplineBoundaryMode::extend || value.spline_boundary == SplineBoundaryMode::clamp) &&
          is_finite(value.spline_scale) && std::abs(value.spline_scale) <= 1e6 &&
          is_finite(value.spline_rotation) && std::abs(value.spline_rotation) <= 360000.0 &&
          is_finite(value.spline_normal_offset) && std::abs(value.spline_normal_offset) <= 1e6 &&
          is_finite(value.curl_offset) &&
         is_finite(value.curl_coil) && std::abs(value.curl_offset) <= 256.0 &&
         value.curl_coil >= 0.0 && value.curl_coil <= 1.0 &&
         is_finite(value.curl_amount) && std::abs(value.curl_amount) <= 1.0 &&
         finite_point(value.radial_center) && is_finite(value.radial_radius) &&
         value.radial_radius > 0.0 &&
         (!value.spline || is_uuid_v7(value.spline->text())) &&
         (!value.rail || is_uuid_v7(value.rail->text()));
}

const std::vector<BendIntent> &Document::bends() const noexcept {
  return bends_;
}

const BendIntent *Document::find_bend(const Uuid &id) const noexcept {
  return indexed(bends_, id);
}

std::optional<bool> Document::enabled_of(const Uuid &node) const noexcept {
  const auto *object = object_of(node);
  return object ? std::optional{object->enabled} : std::nullopt;
}

Uuid Document::create_bend(const HierarchyTarget &target,
                           TransformIntent transform, Point size) {
  return create_deformer(DeformerKind::bend, target, std::move(transform),
                         size);
}

Uuid Document::create_deformer(DeformerKind kind, const HierarchyTarget &target,
                               TransformIntent transform, Point size) {
  const auto *board = find_artboard(target.artboard);
  const bool eligible_parent =
      !target.parent ||
      find_text(*target.parent) || find_group(*target.parent) ||
      find_bend(*target.parent) || find_boolean(*target.parent) ||
      find_primitive(*target.parent) || find_path(*target.parent) ||
      point_source(*target.parent) || find_generate_modifier(*target.parent) ||
      find_instance(*target.parent) ||
      // A Rig Binding also warps images and paint cels.
      (kind == DeformerKind::rig_binding &&
       (raster.find_image(*target.parent) || raster.find_paint_layer(*target.parent)));
  if (!board || !eligible_parent ||
      board->locks.contains(LockScope::hierarchy) ||
      (target.parent && effective_lock(*target.parent, LockScope::hierarchy, true))) {
    return {};
  }
  BendIntent value;
  value.id = make_uuid_v7();
  value.kind = kind;
  value.targets = default_deformer_targets(kind);
  value.name = std::string(deformer_kind_name(kind));
  if (!value.name.empty())
    value.name.front() = static_cast<char>(std::toupper(value.name.front()));
  if (kind == DeformerKind::circle_inversion) value.name = "Circle Inversion";
  if (kind == DeformerKind::mobius) value.name = "Möbius Transformation";
  if (kind == DeformerKind::julia) value.name = "Julia Distance Warp";
  if (kind == DeformerKind::stroke_width) value.name = "Stroke Width";
  if (kind == DeformerKind::grid_snap) value.name = "Grid Snap";
  if (kind == DeformerKind::inflate) value.name = "Inflate / Deflate";
  if (kind == DeformerKind::angle_snap) value.name = "Angle Snap";
  if (kind == DeformerKind::slice_extend) value.name = "Slice Extend";
  if (kind == DeformerKind::fit_curve) value.name = "Fit to Curve";
  if (kind == DeformerKind::rig_binding) value.name = "Rig Binding";
  if (kind == DeformerKind::spirograph)
    value.spirograph.radius_profile = default_spirograph_profile();
  value.transform = std::move(transform);
  value.width = size.x;
  value.height = size.y;
  if (kind == DeformerKind::grid_warp)
    value.grid_knots =
        make_identity_grid_warp(value.grid_columns, value.grid_rows);
  if (!valid_deformer_intent(value))
    return {};
  append(bends_, value);
  if (!attach(value.id, target)) {
    pop_back(bends_);
    return {};
  }
  mark_changed({value.id}, true);
  return value.id;
}

bool Document::replace_bend(const Uuid &id, BendIntent replacement) noexcept {
  auto *found = mutable_find<BendIntent>(id);
  if (replacement.id != id || !detail::valid_bend_replacement(*this, replacement, found))
    return false;
  const bool geometry_changed = detail::bend_geometry_changed(*found, replacement);
  *found = std::move(replacement);
  if (geometry_changed) mark_changed({id}, false);
  else mark_paint_changed({id});
  return true;
}

bool Document::replace_bends(std::vector<BendIntent> replacements) noexcept {
  if (replacements.empty())
    return false;
  std::vector<Uuid> changed;
  changed.reserve(replacements.size());
  bool geometry_changed = false;
  for (const auto &replacement : replacements) {
    const auto *found = find_bend(replacement.id);
    if (!detail::valid_bend_replacement(*this, replacement, found)) return false;
    geometry_changed |= detail::bend_geometry_changed(*found, replacement);
    changed.push_back(replacement.id);
  }
  for (auto &replacement : replacements) {
    *mutable_find<BendIntent>(replacement.id) =
        std::move(replacement);
  }
  if (geometry_changed) mark_changed(std::move(changed), false);
  else mark_paint_changed(std::move(changed));
  return true;
}

bool Document::set_node_enabled(const std::vector<Uuid> &ids, bool enabled) {
  if (ids.empty() || std::ranges::any_of(ids, [&](const Uuid &id) {
        return object_of(id) == nullptr;
      })) {
    return false;
  }
  if(enabled) for(const auto& id:ids) if(const auto* hinge=physics.find_physics_constraint(id)) {
    if(hinge->version!=1&&hinge->version!=2&&hinge->version!=3)return false;
    const auto* board=owning_artboard(id);
    for(const auto* endpoint:{&hinge->a,&hinge->b})if(endpoint->owner) {
      const auto* other=owning_artboard(*endpoint->owner);
      if(board&&other&&board->id!=other->id)return false;
    }
  }
  bool changed = false;
  for (const auto &id : ids) {
    auto *object = mutable_object_of(id);
    changed |= object->enabled != enabled;
    object->enabled = enabled;
  }
  if (changed)
    mark_object_changed(ids);
  return changed;
}

} // namespace vecto::core
