#include "vecto/core/constraint_commands.hpp"
#include "lens_flare_canvas.hpp"
#include "product_canvas.hpp"
#include "effect_handle_properties.hpp"
#include "vecto/core/deformer_commands.hpp"
#include "vecto/core/effect_commands.hpp"
#include "vecto/core/node_graph_commands.hpp"
#include "vecto/core/path_commands.hpp"
#include "vecto/core/property_commands.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"

namespace vecto::ui::windows {

void ProductCanvas::apply_handle_sample(QPointF point) {
  handle_last_view_ = point;
  if (!active_handle_ || !editor_.session.transaction_active()) return;
  if (selection_transform_.sample(point)) return;
  if (apply_layout_handle(point)) return;
  if (apply_perspective_handle(point)) return;
  if (apply_graph_node_handle_sample(point)) return;
  if (apply_transform_box_sample(point)) return;
  const auto rotation_guide = [this](core::Point pivot, double radius, double angle) {
    const auto input = handle_parent_inverse_ ? core::inverse(*handle_parent_inverse_) : std::nullopt;
    if (!input) return pivot;
    const auto origin = core::transform_point(*input, {});
    const auto end = core::transform_point(*input, {std::cos(angle), std::sin(angle)});
    const double length = std::hypot(end.x - origin.x, end.y - origin.y);
    return length > 0.0 ? core::Point{pivot.x + radius * (end.x - origin.x) / length,
        pivot.y + radius * (end.y - origin.y) / length} : pivot;
  };
  // All parameter widgets share positional capture before converting to their
  // authored coordinate space. Rotation retains its angular constraint path.
  if (*active_handle_ != TransformHandle::rotate &&
       *active_handle_ != TransformHandle::effect_strength &&
       *active_handle_ != TransformHandle::transition_angle &&
       !(*active_handle_ == TransformHandle::transition_progress && handle_start_effect_ &&
         handle_start_effect_->transition.mode == core::TransitionMode::radial) &&
       *active_handle_ != TransformHandle::field_rotation && *active_handle_ != TransformHandle::spectral_direction &&
      *active_handle_ > TransformHandle::west) {
    const auto world = handle_start_projection_.view_to_world({point.x(), point.y()});
    const auto grab = is_corner_pin_handle(*active_handle_) ? corner_pin_grab_offset_world_ : core::Point{};
    core::Point target{world.x-grab.x, world.y-grab.y};
    std::optional<core::Point> direction;
    if (is_corner_pin_handle(*active_handle_) && handle_start_effect_ && handle_modifiers_.testFlag(Qt::ShiftModifier)) {
      const auto owner_to_world = core::inverse(handle_start_world_inverse_);
      if (!owner_to_world) return;
      auto quad = core::corner_pin_quad(handle_start_effect_->corner_pin, handle_start_effect_bounds_);
      for (auto& corner : quad) corner = core::transform_point(*owner_to_world, corner);
      const auto start = handle_start_projection_.view_to_world({handle_start_view_.x(), handle_start_view_.y()});
      direction = constrain_corner_pin_delta(quad, *active_handle_, {world.x-start.x, world.y-start.y});
      target = {start.x-grab.x+direction->x, start.y-grab.y+direction->y};
    }
    auto snapped = target;
    if (!direction || std::hypot(direction->x, direction->y) > 1.e-9)
      snapped = snap_handle_world(target, handle_modifiers_, {}, {}, direction);
    else active_snap_.reset();
    // Positional captures must stay on the selected cage edge's parallel line.
    if (direction && std::abs((snapped.x-target.x)*direction->y - (snapped.y-target.y)*direction->x) >
        1.e-7*std::hypot(direction->x, direction->y)) {
      snapped = target; active_snap_.reset();
    }
    const auto projected = handle_start_projection_.world_to_view({snapped.x+grab.x, snapped.y+grab.y});
    point = {projected.x, projected.y};
  }
  if (is_effect_handle(*active_handle_) &&
      handle_start_effect_ && handle_start_effect_selection_) {
    const auto sample_world = handle_start_projection_.view_to_world({point.x(), point.y()});
    const auto sample_local = core::transform_point(handle_start_world_inverse_, sample_world);
    const double dx = sample_local.x - handle_start_pointer_local_.x;
    const double dy = sample_local.y - handle_start_pointer_local_.y;
    core::EffectProperties properties;
    if (handle_start_effect_->type == core::EffectType::spectral_refraction) {
      if (!spectral_handle_sample(properties, sample_local)) return;
    } else if(handle_start_effect_->type==core::EffectType::light_rays) {
      if(std::abs(dx)>1e-9) properties.projected_light_x=std::clamp(handle_start_effect_->projected_light_x+dx,-100000.,100000.);
      if(std::abs(dy)>1e-9) properties.projected_light_y=std::clamp(handle_start_effect_->projected_light_y+dy,-100000.,100000.);
    } else if (handle_start_effect_->type == core::EffectType::projected_shadow) {
#include "product_canvas_projected_shadow_drag.inc"
    } else if (handle_start_effect_->type == core::EffectType::transition) {
      const auto role = static_cast<core::TransitionHandleRole>(static_cast<unsigned>(*active_handle_) -
          static_cast<unsigned>(TransformHandle::transition_progress));
      const auto anchor = core::transition_handle_layout(handle_start_effect_->transition,handle_start_effect_bounds_).anchor;
      const double angle = std::atan2(sample_local.y-anchor.y,sample_local.x-anchor.x);
      effect_handle_angle_delta_ += std::remainder(angle-effect_handle_pointer_angle_,2*std::numbers::pi);
      effect_handle_pointer_angle_ = angle;
      const double snapped = core::snapped_rotation_delta_degrees(effect_handle_angle_delta_*180/std::numbers::pi,
          snap_preferences_,handle_modifiers_.testFlag(Qt::ControlModifier),handle_modifiers_.testFlag(Qt::ShiftModifier));
      properties.transition = core::transition_handle_patch(handle_start_effect_->transition,handle_start_effect_bounds_,
          role,{dx,dy},snapped*std::numbers::pi/180);
    } else if (handle_start_effect_->type == core::EffectType::corner_pin) {
      if (!corner_pin_handle_sample(properties, {dx, dy})) return;  // base patch, or a Surface Pin's placements
    } else if (handle_start_effect_->type == core::EffectType::lens_distortion) {
      const auto* entries=editor_.session.displayed_document().effects.effect_entries(handle_start_effect_selection_->definition, handle_start_effect_selection_->effect);
      if (!entries) return;
      const auto current=std::ranges::find(*entries,handle_start_effect_selection_->effect,&core::EffectEntry::id);
      if (current==entries->end()) return;
      auto& patch=properties.lens_distortion.emplace();
      const double x=std::clamp(handle_start_effect_->lens_distortion.center_x+dx,-1.e6,1.e6);
      const double y=std::clamp(handle_start_effect_->lens_distortion.center_y+dy,-1.e6,1.e6);
      if (std::abs(x-current->lens_distortion.center_x)>1.e-9) patch.center_x=x;
      if (std::abs(y-current->lens_distortion.center_y)>1.e-9) patch.center_y=y;
      if (!patch.center_x && !patch.center_y) return;
    } else if (handle_start_effect_->type == core::EffectType::lens_flare) {
      // Artboard-unit drag: Light, outer ring (Size; Shift: Intensity) and Lens Center.
      const auto start_world = handle_start_projection_.view_to_world({handle_start_view_.x(), handle_start_view_.y()});
      const auto* flare = selected_lens_flare(handle_start_effect_->id);
      const auto to_artboard = core::inverse(flare ? flare->artboard_to_world : core::AffineTransform{});
      if (!to_artboard) return;
      const auto artboard = [&](core::Point world) { return core::transform_point(*to_artboard, world); };
      auto patch = lens_flare_handle_patch(*active_handle_, *handle_start_effect_,
          artboard(effect_handle_layout().world_points[0]), artboard(start_world), artboard(sample_world),
          handle_modifiers_.testFlag(Qt::ShiftModifier), false);
      if (!patch) return;
      properties = std::move(*patch);
    } else if (handle_start_effect_->type == core::EffectType::speed_lines) {
      const auto* entries = editor_.session.displayed_document().effects.effect_entries(handle_start_effect_selection_->definition, handle_start_effect_selection_->effect);
      if (!entries) return;
      const auto current = std::ranges::find(*entries, handle_start_effect_selection_->effect, &core::EffectEntry::id);
      if (current == entries->end()) return;
      const auto& start = handle_start_effect_->speed_lines;
      auto& patch = properties.speed_lines.emplace();
      if (*active_handle_ == TransformHandle::effect_radius) {
        // The corner handle sizes the clear zone symmetrically in its rotated frame.
        const double angle = start.clear_rotation * std::numbers::pi / 180.;
        const double along = dx * std::cos(angle) + dy * std::sin(angle), across = -dx * std::sin(angle) + dy * std::cos(angle);
        const double width = std::clamp(start.clear_width + 2 * along, 0., 100000.);
        const double height = std::clamp(start.clear_height + 2 * across, 0., 100000.);
        if (std::abs(width - current->speed_lines.clear_width) > 1.e-9) patch.clear_width = width;
        if (std::abs(height - current->speed_lines.clear_height) > 1.e-9) patch.clear_height = height;
      } else {
        const double x = std::clamp(start.center_x + dx, -100000., 100000.);
        const double y = std::clamp(start.center_y + dy, -100000., 100000.);
        if (std::abs(x - current->speed_lines.center_x) > 1.e-9) patch.center_x = x;
        if (std::abs(y - current->speed_lines.center_y) > 1.e-9) patch.center_y = y;
      }
      if (patch == core::SpeedLinesPatch{}) return;
    } else if (handle_start_effect_->type == core::EffectType::swirl) {
      const auto* entries = editor_.session.displayed_document().effects.effect_entries(handle_start_effect_selection_->definition, handle_start_effect_selection_->effect);
      if (!entries) return;
      const auto current = std::ranges::find(*entries, handle_start_effect_selection_->effect, &core::EffectEntry::id);
      if (current == entries->end()) return;
      const auto& start = handle_start_effect_->swirl;
      auto& patch = properties.swirl.emplace();
      if (*active_handle_ == TransformHandle::effect_radius) {
        const double distance = std::clamp(std::hypot(start.distance + dx, dy), .01, 1.e6);
        if (std::abs(distance-current->swirl.distance) > 1.e-9) patch.distance = distance;
      } else if (*active_handle_ == TransformHandle::effect_strength) {
        const core::Point center{handle_start_effect_bounds_.x + handle_start_effect_bounds_.width*.5 + start.center_x,
            handle_start_effect_bounds_.y + handle_start_effect_bounds_.height*.5 + start.center_y};
        if (std::hypot(sample_local.x-center.x, sample_local.y-center.y) <= 1.e-9) return;
        const double angle = std::atan2(sample_local.y-center.y, sample_local.x-center.x);
        effect_handle_angle_delta_ += std::remainder(angle-effect_handle_pointer_angle_, 2*std::numbers::pi);
        effect_handle_pointer_angle_ = angle;
        const double delta = core::snapped_rotation_delta_degrees(effect_handle_angle_delta_*180/std::numbers::pi,
            snap_preferences_, handle_modifiers_.testFlag(Qt::ControlModifier), handle_modifiers_.testFlag(Qt::ShiftModifier));
        const double strength = std::clamp(start.strength + delta, -1.e6, 1.e6);
        if (std::abs(strength-current->swirl.strength) > 1.e-9) patch.strength = strength;
      } else {
        const double x = std::clamp(start.center_x + dx, -1.e6, 1.e6);
        const double y = std::clamp(start.center_y + dy, -1.e6, 1.e6);
        if (std::abs(x-current->swirl.center_x) > 1.e-9) patch.center_x = x;
        if (std::abs(y-current->swirl.center_y) > 1.e-9) patch.center_y = y;
      }
      if (!patch.strength && !patch.distance && !patch.center_x && !patch.center_y) return;
    } else if (handle_start_effect_->type == core::EffectType::recursive_repeat) {
      const auto* entries = editor_.session.displayed_document().effects.effect_entries(handle_start_effect_selection_->definition, handle_start_effect_selection_->effect);
      if (!entries) return;
      const auto current = std::ranges::find(*entries, handle_start_effect_selection_->effect, &core::EffectEntry::id);
      if (current == entries->end()) return;
      const bool second = *active_handle_ == TransformHandle::effect_radius;
      const auto& start = handle_start_effect_->recursive_repeat;
      const auto& now = current->recursive_repeat;
      const double x = std::clamp((second ? start.pole_b_x : start.pole_a_x) + dx, -1.e6, 1.e6);
      const double y = std::clamp((second ? start.pole_b_y : start.pole_a_y) + dy, -1.e6, 1.e6);
      auto& patch = properties.recursive_repeat.emplace();
      if (std::abs(x - (second ? now.pole_b_x : now.pole_a_x)) > 1.e-9)
        (second ? patch.pole_b_x : patch.pole_a_x) = x;
      if (std::abs(y - (second ? now.pole_b_y : now.pole_a_y)) > 1.e-9)
        (second ? patch.pole_b_y : patch.pole_a_y) = y;
      if (!patch.pole_a_x && !patch.pole_a_y && !patch.pole_b_x && !patch.pole_b_y) return;
    } else if (handle_start_effect_->type == core::EffectType::kaleidoscope ||
               handle_start_effect_->type == core::EffectType::radial_blur) {
      const bool radial = handle_start_effect_->type == core::EffectType::radial_blur;
      const auto* entries = editor_.session.displayed_document().effects.effect_entries(handle_start_effect_selection_->definition, handle_start_effect_selection_->effect);
      if (!entries) return;
      const auto current = std::ranges::find(*entries, handle_start_effect_selection_->effect, &core::EffectEntry::id);
      if (current == entries->end()) return;
      const double x = std::clamp((radial ? handle_start_effect_->radial_blur_center_x :
          handle_start_effect_->kaleidoscope.center_x) + dx, -1.e6, 1.e6);
      const double y = std::clamp((radial ? handle_start_effect_->radial_blur_center_y :
          handle_start_effect_->kaleidoscope.center_y) + dy, -1.e6, 1.e6);
      auto* patch_x = &properties.radial_blur_center_x;
      auto* patch_y = &properties.radial_blur_center_y;
      if (!radial) {
        auto& patch = properties.kaleidoscope.emplace();
        patch_x = &patch.center_x; patch_y = &patch.center_y;
      }
      // Projection/snap round trips must not key an untouched companion axis.
      if (std::abs(x - (radial ? current->radial_blur_center_x : current->kaleidoscope.center_x)) > 1.e-9) *patch_x = x;
      if (std::abs(y - (radial ? current->radial_blur_center_y : current->kaleidoscope.center_y)) > 1.e-9) *patch_y = y;
      if (!*patch_x && !*patch_y) return;
    } else if (*active_handle_ == TransformHandle::effect_offset) {
      const auto* entries = editor_.session.displayed_document().effects.effect_entries(handle_start_effect_selection_->definition, handle_start_effect_selection_->effect);
      if (!entries) return;
      const auto current = std::ranges::find(*entries, handle_start_effect_selection_->effect, &core::EffectEntry::id);
      if (current == entries->end()) return;
      const auto start_world = handle_start_projection_.view_to_world({handle_start_view_.x(), handle_start_view_.y()});
      const bool canvas = handle_start_effect_->shadow_space == core::ShadowSpace::canvas;
      const double x = handle_start_effect_->shadow_offset.x + (canvas ? sample_world.x - start_world.x : dx);
      const double y = handle_start_effect_->shadow_offset.y + (canvas ? sample_world.y - start_world.y : dy);
      if (std::abs(x - current->shadow_offset.x) > 1.e-9) properties.shadow_offset_x = x;
      if (std::abs(y - current->shadow_offset.y) > 1.e-9) properties.shadow_offset_y = y;
      if (!properties.shadow_offset_x && !properties.shadow_offset_y) return;
    } else {
      properties.blur_radius = std::max(0.0, handle_start_effect_->blur_radius + dx);
    }
    const auto result = editor_.effects.set_effect_properties(
        {*handle_start_effect_selection_}, properties, "Effect Canvas Widget Drag");
    if (!result.ok) failed_(QString::fromStdString(result.message));
    else { submit_scene_and_overlays(); }
    return;
  }
  if (((*active_handle_ >= TransformHandle::field_position &&
        *active_handle_ <= TransformHandle::field_radius) ||
       *active_handle_ == TransformHandle::field_size || *active_handle_ == TransformHandle::field_depth) && handle_start_field_) {
    const auto sample_world = handle_start_projection_.view_to_world({point.x(), point.y()});
    const auto& field = *handle_start_field_;
    std::vector<core::PropertyEdit> edits;
    if (*active_handle_ == TransformHandle::field_position) {
      const auto sample_parent = handle_parent_inverse_
          ? std::optional{core::transform_point(*handle_parent_inverse_, sample_world)} : std::nullopt;
      if (!sample_parent) {
        failed_(QStringLiteral("Field parent transform unavailable"));
        return;
      }
      edits = {{std::string(core::kTransformPositionX),
                field.transform.position.x + sample_parent->x - handle_start_pointer_parent_.x},
               {std::string(core::kTransformPositionY),
                field.transform.position.y + sample_parent->y - handle_start_pointer_parent_.y}};
    } else if (*active_handle_ == TransformHandle::field_rotation) {
      if (!handle_parent_inverse_) return;
      const core::Point pivot = core::transform_point(handle_start_field_world_, field.transform.origin);
      const auto pivot_input = core::transform_point(*handle_parent_inverse_, pivot);
      const auto sample_input = core::transform_point(*handle_parent_inverse_, sample_world);
      const double before = std::atan2(
          handle_start_pointer_parent_.y - pivot_input.y,
          handle_start_pointer_parent_.x - pivot_input.x);
      const double current = std::atan2(sample_input.y - pivot_input.y, sample_input.x - pivot_input.x);
      const double raw_delta = std::remainder(current - before, 2.0 * std::numbers::pi) *
          180.0 / std::numbers::pi;
      const bool control = handle_modifiers_.testFlag(Qt::ControlModifier);
      const bool shift = handle_modifiers_.testFlag(Qt::ShiftModifier);
      const double delta = core::snapped_rotation_delta_degrees(
          raw_delta, snap_preferences_, control, shift);
      edits = {{std::string(core::kTransformRotation), field.transform.rotation + delta}};
      if (control || shift || (snap_preferences_.enabled && snap_preferences_.angles)) {
        active_snap_ = core::SnapResult{};
        active_snap_->target_class = core::SnapClass::angle_constraint;
        const double radius = std::hypot(sample_world.x - pivot.x,
                                         sample_world.y - pivot.y);
        const double snapped_angle = before + delta * std::numbers::pi / 180.0;
        active_snap_->snapped_world = rotation_guide(pivot, radius, snapped_angle);
        active_snap_->overlays.push_back({core::SnapOverlayPrimitive::Kind::line,
                                          pivot, active_snap_->snapped_world, "ANG"});
      } else active_snap_.reset();
    } else {
      const auto through_camera = field_view_local(field, sample_world);
      const core::Point local = through_camera ? core::Point{through_camera->x, through_camera->y}
          : core::transform_point(handle_start_world_inverse_, sample_world);
      const double minimum = 0.000001;
      if (*active_handle_ == TransformHandle::field_depth) {
        if (through_camera)
          edits = {{std::string(core::kFieldDepth), std::max(minimum, 2.0 * std::abs(through_camera->z))}};
      } else if (*active_handle_ == TransformHandle::field_size) {
        if (field.kind == core::FieldKind::radial)
          edits = {{std::string(core::kFieldSizeX),
                    std::max(minimum, std::hypot(local.x, local.y) * std::sqrt(2.0))}};
        else {
          const double factor = std::max(minimum / std::min(field.size.x, field.size.y),
              2.0 * std::hypot(local.x, local.y) / std::hypot(field.size.x, field.size.y));
          edits = {{std::string(core::kFieldSizeX), field.size.x * factor},
                   {std::string(core::kFieldSizeY), field.size.y * factor}};
        }
      } else if (*active_handle_ == TransformHandle::field_height) {
        edits = {{std::string(core::kFieldSizeY),
                  std::max(minimum, 2.0 * std::abs(local.y))}};
      } else {
        edits = {{std::string(core::kFieldSizeX),
                  std::max(minimum, 2.0 * std::abs(local.x))}};
      }
    }
    const auto result = editor_.node_graphs.graph_viewport_field() ? editor_.node_graphs.stream_graph_viewport_properties(edits) : editor_.properties.stream_properties(edits);
    if (!result.ok) failed_(QString::fromStdString(result.message));
    else { submit_scene_and_overlays(); }
    return;
  }
  if (apply_extrude_handle_sample(point)) return;
  if (apply_mask_feather_sample(point)) return;
  if (apply_maze_handle_sample(point)) return;
  const auto primitive_index = static_cast<unsigned>(*active_handle_) -
      static_cast<unsigned>(TransformHandle::primitive_parameter_0);
  if (primitive_index < 5 && handle_start_distribution_) {
    const auto sample_world = handle_start_projection_.view_to_world({point.x(), point.y()});
    const auto sample = core::transform_point(handle_start_world_inverse_, sample_world);
    const auto& cloner = *handle_start_distribution_;
    core::ActionResult result{false, "Cloner handle is inactive for this distribution"};
    if (cloner.cloner_distribution == core::ClonerDistribution::radial) {
      const auto radial_index = primitive_index +
          (cloner.cloner_radial_pattern == core::ClonerRadialPattern::spiral && primitive_index >= 2 ? 1u : 0u);
      if (radial_index == 0 || radial_index >= 3) {
        const double x=std::abs(sample.x), y=std::abs(sample.y);
        if (cloner.cloner_radial_linked_radii) {
          const double radius=radial_index==0 ? std::hypot(x,y)/std::sqrt(2.0)
              : radial_index==3 ? x : y;
          result=editor_.properties.stream_properties({{std::string(core::kClonerRadialRadius),radius}});
        } else if (radial_index==0) {
          const double factor = std::hypot(x,y) / std::max(1e-9,
              std::hypot(cloner.cloner_radial_radius,cloner.cloner_radial_radius_y));
          result=editor_.properties.stream_properties({
              {std::string(core::kClonerRadialRadius),cloner.cloner_radial_radius*factor},
              {std::string(core::kClonerRadialRadiusY),cloner.cloner_radial_radius_y*factor}});
        }
        else result=editor_.properties.stream_properties({{std::string(radial_index==3
            ? core::kClonerRadialRadius : core::kClonerRadialRadiusY),radial_index==3 ? x : y}});
      } else {
        const auto angle_of=[&](core::Point p) {
          return std::atan2(p.y/std::max(1e-9,cloner.cloner_radial_radius_y),
                            p.x/std::max(1e-9,cloner.cloner_radial_radius))*180.0/std::numbers::pi;
        };
        const double baseline=primitive_index==1 ? cloner.cloner_radial_start_angle : cloner.cloner_radial_end_angle;
        const double angle=baseline+std::remainder(angle_of(sample)-angle_of(handle_start_pointer_local_),360.0);
        result = editor_.properties.stream_properties({{std::string(primitive_index == 1
            ? core::kClonerRadialStartAngle : core::kClonerRadialEndAngle), angle}});
      }
    } else if (cloner.cloner_distribution == core::ClonerDistribution::grid && cloner.cloner_area_shape == core::ClonerAreaShape::none) {
      const double x_divisor = cloner.cloner_grid_spacing_mode == core::ClonerGridSpacingMode::end_point
          ? 0.5 : std::max(1u, cloner.cloner_grid_count_x > 0
              ? cloner.cloner_grid_count_x - 1 : 0u) * 0.5;
      const double y_divisor = cloner.cloner_grid_spacing_mode == core::ClonerGridSpacingMode::end_point
          ? 0.5 : std::max(1u, cloner.cloner_grid_count_y > 0
              ? cloner.cloner_grid_count_y - 1 : 0u) * 0.5;
      result = editor_.properties.stream_properties({{std::string(core::kClonerGridSpacingX), std::abs(sample.x) / x_divisor},
                                          {std::string(core::kClonerGridSpacingY), std::abs(sample.y) / y_divisor}});
    } else if (cloner.cloner_distribution == core::ClonerDistribution::grid) {
      const double width=std::abs(sample.x)*2.0, height=std::abs(sample.y)*2.0;
      if (cloner.cloner_area_linked_radii) {
        const double size=primitive_index==0 ? std::hypot(width,height)/std::sqrt(2.0)
            : primitive_index==1 ? width : height;
        result=editor_.properties.stream_properties({{std::string(core::kClonerAreaWidth),size}});
      } else if (primitive_index==0) {
        const bool ellipse = cloner.cloner_area_shape == core::ClonerAreaShape::ellipse;
        const double start_width = cloner.cloner_area_radius.x * 2.0;
        const double start_height = cloner.cloner_area_radius.y * 2.0;
        const double factor = std::hypot(width,height) / std::max(1e-9,
            std::hypot(start_width,start_height));
        result=editor_.properties.stream_properties({
            {std::string(core::kClonerAreaWidth),ellipse ? start_width*factor : width},
            {std::string(core::kClonerAreaHeight),ellipse ? start_height*factor : height}});
      }
      else result=editor_.properties.stream_properties({{std::string(primitive_index==1
          ? core::kClonerAreaWidth : core::kClonerAreaHeight),primitive_index==1 ? width : height}});
    }
    if (!result.ok) failed_(QString::fromStdString(result.message));
    else { submit_scene_and_overlays(); }
    return;
  }
#include "product_canvas_primitive_parameter_sample.inc"
  if ((*active_handle_ == TransformHandle::bend_strength ||
       *active_handle_ == TransformHandle::deformer_secondary ||
       *active_handle_ == TransformHandle::deformer_tertiary ||
       *active_handle_ == TransformHandle::deformer_quaternary) && handle_start_deformer_) {
    const auto sample_world = handle_start_projection_.view_to_world({point.x(), point.y()});
    const auto sample_local = core::transform_point(handle_start_world_inverse_, sample_world);
    const auto& deformer = *handle_start_deformer_;
    const double dx = sample_local.x - handle_start_pointer_local_.x;
    const double dy = sample_local.y - handle_start_pointer_local_.y;
    const std::size_t handle_index = *active_handle_ == TransformHandle::bend_strength ? 0 :
        *active_handle_ == TransformHandle::deformer_secondary ? 1 :
        *active_handle_ == TransformHandle::deformer_tertiary ? 2 : 3;
    if (deformer.kind == core::DeformerKind::grid_warp) {
      const core::Point normalized{
          sample_local.x / std::max(1.0, deformer.width),
          sample_local.y / std::max(1.0, deformer.height)};
      core::ActionResult result;
      if (active_deformer_handle_part_ < 0) {
        result = editor_.deformers.stream_grid_warp_knot(
            deformer.id, active_deformer_handle_index_, normalized);
      } else {
        const auto& knot = deformer.grid_knots[active_deformer_handle_index_];
        core::Point vector{normalized.x - knot.position.x,
                           normalized.y - knot.position.y};
        const bool negative = active_deformer_handle_part_ == 0 ||
                              active_deformer_handle_part_ == 2;
        if (negative) { vector.x = -vector.x; vector.y = -vector.y; }
        const bool vertical = active_deformer_handle_part_ >= 2;
        result = editor_.deformers.stream_grid_warp_handle(
            deformer.id, active_deformer_handle_index_, vertical, vector);
      }
      if (!result.ok) failed_(QString::fromStdString(result.message));
      else { submit_scene_and_overlays(); }
      return;
    }
    if (deformer.kind == core::DeformerKind::perspective) {
      const auto property = handle_index == 0 ? core::kPerspectiveHorizontal
                                               : core::kPerspectiveVertical;
      const double value = handle_index == 0
          ? (sample_local.x / std::max(1.0, deformer.width) - 1.0) * 4.0
          : (sample_local.y / std::max(1.0, deformer.height) - 1.0) * 4.0;
      const auto result = editor_.properties.stream_properties({{std::string(property), value}});
      if (!result.ok) failed_(QString::fromStdString(result.message));
      else { submit_scene_and_overlays(); }
      return;
    }
    if (deformer.kind == core::DeformerKind::noise) {
      std::vector<core::PropertyEdit> edits;
      if (handle_index == 0) {
        const core::Point center{deformer.width * 0.5, deformer.height * 0.5};
        if (deformer.noise_direction_mode == core::NoiseDirection::normal) {
          edits = {{std::string(core::kNoiseStrength), center.y - sample_local.y}};
        } else {
          edits = {{std::string(core::kNoiseStrength),
                    std::hypot(sample_local.x - center.x, sample_local.y - center.y)},
                   {std::string(core::kNoiseAngle),
                    std::atan2(sample_local.y - center.y, sample_local.x - center.x) *
                        180.0 / std::numbers::pi}};
        }
      } else {
        const double normalized = std::clamp(
            (sample_local.x - deformer.width * 0.5) /
                std::max(1.0, deformer.width * 0.4), 0.0, 0.999999);
        edits = {{std::string(core::kScalarNoiseFrequency),
                  std::clamp(0.1 * normalized / (1.0 - normalized), 0.01, 128.0)}};
      }
      const auto result = editor_.properties.stream_properties(edits);
      if (!result.ok) failed_(QString::fromStdString(result.message));
      else { submit_scene_and_overlays(); }
      return;
    }
    if (deformer.kind == core::DeformerKind::curl) {
      const auto property = handle_index == 0 ? core::kBendStart : core::kBendEnd;
      const double value = std::clamp(
          sample_local.x / std::max(1.0, deformer.width), 0.0, 1.0);
      const auto result = editor_.properties.stream_properties({{std::string(property), value}});
      if (!result.ok) failed_(QString::fromStdString(result.message));
      else { submit_scene_and_overlays(); }
      return;
    }
    if (deformer.kind == core::DeformerKind::envelope) {
      envelope_handle_sample(deformer, handle_index, sample_local);
      return;
    }
    if (deformer.kind == core::DeformerKind::mobius) {
      const double unit = std::min(deformer.width, deformer.height) * 0.5;
      const auto result = editor_.properties.stream_properties({
          {std::string(core::kMobiusProperties[2]),
           std::clamp(deformer.mobius.coefficients[1].x + dx / unit, -1000.0, 1000.0)},
          {std::string(core::kMobiusProperties[3]),
           std::clamp(deformer.mobius.coefficients[1].y + dy / unit, -1000.0, 1000.0)}});
      if (!result.ok) failed_(QString::fromStdString(result.message));
      else { submit_scene_and_overlays(); }
      return;
    }
    if (deformer.kind == core::DeformerKind::bulge_pinch ||
        deformer.kind == core::DeformerKind::circle_inversion) {
      std::vector<core::PropertyEdit> edits;
      if (handle_index == 0) {
        edits = {{std::string(core::kRadialCenterX), std::clamp(deformer.radial_center.x + dx / deformer.width, -10.0, 10.0)},
                 {std::string(core::kRadialCenterY), std::clamp(deformer.radial_center.y + dy / deformer.height, -10.0, 10.0)}};
      } else {
        const core::Point center{deformer.radial_center.x * deformer.width,
                                 deformer.radial_center.y * deformer.height};
        if (handle_index == 1) {
          const double distance = std::hypot(sample_local.x - center.x, sample_local.y - center.y);
          const double start = std::hypot(handle_start_pointer_local_.x - center.x, handle_start_pointer_local_.y - center.y);
          edits = {{std::string(core::kRadialRadius), std::clamp(deformer.radial_radius +
              (distance - start) / std::min(deformer.width, deformer.height), 0.000001, 100.0)}};
        } else {
          const double start = std::atan2(handle_start_pointer_local_.y - center.y, handle_start_pointer_local_.x - center.x);
          const double angle = std::atan2(sample_local.y - center.y, sample_local.x - center.x);
          double value = deformer.radial_rotation + std::remainder(angle - start, 2.0 * std::numbers::pi) * 180.0 / std::numbers::pi;
          if (const auto* shown = editor_.session.displayed_document().find_bend(deformer.id))
            value += 360.0 * std::round((shown->radial_rotation - value) / 360.0);
          edits = {{std::string(core::kRadialRotation), std::clamp(value, -360000.0, 360000.0)}};
        }
      }
      const auto result = editor_.properties.stream_properties(edits);
      if (!result.ok) failed_(QString::fromStdString(result.message));
      else { submit_scene_and_overlays(); }
      return;
    }
    std::string_view property;
    double value{};
    if (*active_handle_ == TransformHandle::deformer_secondary) {
      property = core::kDeformerFrequency;
      value = std::max(0.0, deformer.frequency +
          dx / std::max(1.0, deformer.width) * 10.0);
    } else if (deformer.kind == core::DeformerKind::wave) {
      property = core::kDeformerAmplitude;
      value = deformer.amplitude - dy;
    } else if (deformer.kind == core::DeformerKind::twist) {
      property = core::kBendStrength;
      const core::Point center{deformer.width * 0.5, deformer.height * 0.5};
      const double before = std::atan2(handle_start_pointer_local_.y - center.y,
                                       handle_start_pointer_local_.x - center.x);
      const double current = std::atan2(sample_local.y - center.y,
                                        sample_local.x - center.x);
      value = deformer.strength + std::remainder(current - before,
          2.0 * std::numbers::pi) * 180.0 / std::numbers::pi;
    } else if (deformer.kind == core::DeformerKind::taper) {
      property = core::kDeformerAmount;
      value = deformer.amount + (deformer.axis == core::BendAxis::horizontal
          ? -dy / std::max(1.0, deformer.height * 0.5) * 100.0
          : dx / std::max(1.0, deformer.width * 0.5) * 100.0);
    } else {
      property = core::kBendStrength;
      value = deformer.strength + (point.x() - handle_start_view_.x()) * 0.75;
    }
    const auto result = editor_.properties.stream_properties({{std::string(property), value}});
    if (!result.ok) failed_(QString::fromStdString(result.message));
    else { submit_scene_and_overlays(); }
    return;
  }

  auto sample_world = handle_start_projection_.view_to_world({point.x(), point.y()});
  if (handle_plane_inverse_) {
    const auto source = handle_plane_inverse_->map(sample_world);
    if (!source || !handle_plane_forward_->in_front(*source)) return;
    sample_world = *source;
  }
  if (*active_handle_ == TransformHandle::pivot) {
    const auto sample_local = core::transform_point(handle_start_world_inverse_, sample_world);
    const auto sample_parent = handle_parent_inverse_
        ? std::optional<core::Point>{core::transform_point(
              *handle_parent_inverse_, sample_world)}
        : std::nullopt;
    if (!sample_parent) {
      failed_(QStringLiteral("Pivot parent transform unavailable"));
      return;
    }
    const auto result = editor_.properties.stream_properties({
        {std::string(core::kTransformOriginX), sample_local.x},
        {std::string(core::kTransformOriginY), sample_local.y},
        {std::string(core::kTransformPositionX), sample_parent->x},
        {std::string(core::kTransformPositionY), sample_parent->y}});
    if (!result.ok) { failed_(QString::fromStdString(result.message)); return; }
    submit_scene_and_overlays();
    return;
  }

  std::vector<core::PropertyEdit> edits;
  bool transform_resized = false;
  if (*active_handle_ == TransformHandle::rotate) {
    const auto sample_parent = handle_parent_inverse_
        ? std::optional<core::Point>{core::transform_point(
              *handle_parent_inverse_, sample_world)}
        : std::nullopt;
    if (!sample_parent) {
      failed_(QStringLiteral("Rotation parent transform unavailable"));
      return;
    }
    const auto angle = [](core::Point value) { return std::atan2(value.y, value.x); };
    const double before = angle({handle_start_pointer_parent_.x - handle_pivot_parent_.x,
                                 handle_start_pointer_parent_.y - handle_pivot_parent_.y});
    const double current = angle({sample_parent->x - handle_pivot_parent_.x,
                                  sample_parent->y - handle_pivot_parent_.y});
    // Unwrap each step so a full circle reads 360 and 270 stays 270, rather
    // than folding to the nearest equivalent angle.
    if (!handle_rotation_pointer_angle_) handle_rotation_pointer_angle_ = before;
    handle_rotation_radians_ += std::remainder(current - *handle_rotation_pointer_angle_,
                                               2.0 * std::numbers::pi);
    handle_rotation_pointer_angle_ = current;
    const double raw_delta = handle_rotation_radians_ * 180.0 / std::numbers::pi;
    const bool control = handle_modifiers_.testFlag(Qt::ControlModifier);
    const bool shift = handle_modifiers_.testFlag(Qt::ShiftModifier);
    const double delta = core::snapped_rotation_delta_degrees(
        raw_delta, snap_preferences_, control, shift);
    edits.push_back({std::string(core::kTransformRotation),
                     handle_start_rotation_ + delta});
    if (control || shift || (snap_preferences_.enabled && snap_preferences_.angles)) {
      active_snap_ = core::SnapResult{};
      active_snap_->target_class = core::SnapClass::angle_constraint;
      const double radius = std::hypot(sample_world.x - handle_pivot_world_.x,
                                       sample_world.y - handle_pivot_world_.y);
      const double snapped_angle = before + delta * std::numbers::pi / 180.0;
      active_snap_->snapped_world = rotation_guide(handle_pivot_world_, radius, snapped_angle);
      active_snap_->overlays.push_back({core::SnapOverlayPrimitive::Kind::line,
          handle_pivot_world_, active_snap_->snapped_world, "ANG"});
    } else {
      active_snap_.reset();
    }
    if (rotate_constraint_drag_) {
      const auto rotated = editor_.constraints.drag_rotation(*rotate_constraint_drag_, delta);
      if (!rotated.ok) failed_(QString::fromStdString(rotated.message));
      submit_scene_and_overlays();
      return;
    }
  } else if (origin_circle()) {
    // The screen-space ring scales uniformly about authored origin, never a
    // distant child-bounds anchor. Position and pivot intent stay untouched.
    // Measured along the ring's east handle, which a turned view turns on screen.
    const auto drag = core::make_view_orientation(view_rotation_, {}).vector_from_screen(
        {point.x() - handle_start_view_.x(), point.y() - handle_start_view_.y()});
    const double factor = std::max(0.01, 1.0 + drag.x / renderer::kOriginCircleRadius);
    if (scale_constraint_drag_) {
      const auto scaled = editor_.constraints.drag_scale(*scale_constraint_drag_, factor);
      if (!scaled.ok) failed_(QString::fromStdString(scaled.message));
      submit_scene_and_overlays();
      return;
    }
    edits.push_back({std::string(core::kTransformScaleX), handle_start_scale_.x * factor});
    edits.push_back({std::string(core::kTransformScaleY), handle_start_scale_.y * factor});
    transform_resized = std::abs(factor - 1.0) > 1e-9;
  } else {
    const bool west = *active_handle_ == TransformHandle::north_west ||
        *active_handle_ == TransformHandle::west ||
        *active_handle_ == TransformHandle::south_west;
    const bool east = *active_handle_ == TransformHandle::north_east ||
        *active_handle_ == TransformHandle::east ||
        *active_handle_ == TransformHandle::south_east;
    const bool north = *active_handle_ == TransformHandle::north_west ||
        *active_handle_ == TransformHandle::north ||
        *active_handle_ == TransformHandle::north_east;
    const bool south = *active_handle_ == TransformHandle::south_west ||
        *active_handle_ == TransformHandle::south ||
        *active_handle_ == TransformHandle::south_east;
    core::Point resize_world = sample_world;
    std::optional<core::Point> guide_direction;
    const bool horizontal_edge = *active_handle_ == TransformHandle::east ||
        *active_handle_ == TransformHandle::west;
    const bool vertical_edge = *active_handle_ == TransformHandle::north ||
        *active_handle_ == TransformHandle::south;
    if (const auto world = core::inverse(handle_start_world_inverse_);
        world && (horizontal_edge || vertical_edge)) {
      auto local = core::transform_point(handle_start_world_inverse_, sample_world);
      if (horizontal_edge) local.y = handle_start_pointer_local_.y;
      else local.x = handle_start_pointer_local_.x;
      resize_world = core::transform_point(*world, local);
      guide_direction = horizontal_edge ? core::Point{world->a, world->b}
                                        : core::Point{world->c, world->d};
    }
    core::Point grab_offset{};
    auto snap_world = resize_world;
    if (handle_plane_forward_) {
      const auto world = core::inverse(handle_start_world_inverse_);
      if (!world) return;
      const core::Point edge_local{
          west ? handle_start_bounds_.x : east ? handle_start_bounds_.x + handle_start_bounds_.width
              : handle_start_pointer_local_.x,
          north ? handle_start_bounds_.y : south ? handle_start_bounds_.y + handle_start_bounds_.height
              : handle_start_pointer_local_.y};
      const auto edge = core::transform_point(*world, edge_local);
      const auto pointer = core::transform_point(*world, handle_start_pointer_local_);
      grab_offset = {pointer.x - edge.x, pointer.y - edge.y};
      // Snap the moving edge in the plane's source space, retaining the grab offset.
      snap_world = {resize_world.x - grab_offset.x, resize_world.y - grab_offset.y};
    }
    const auto display_resize = handle_plane_forward_
        ? handle_plane_forward_->map(snap_world) : std::optional{snap_world};
    if (!display_resize) return;
    const auto direct = snap_handle_world(*display_resize, handle_modifiers_,
        editor_.session.selection().primary, std::nullopt, guide_direction);
    const auto positional = active_snap_;
    active_snap_ = snap_resize_world_point(*display_resize, *active_handle_);
    if (positional && (!active_snap_ ||
        positional->target_class == core::SnapClass::layout_guide_intersection ||
        positional->distance_view_pixels <
                         active_snap_->distance_view_pixels))
      active_snap_ = positional;
    if (active_snap_) {
      const auto source = handle_plane_inverse_
          ? handle_plane_inverse_->map(active_snap_->snapped_world) : std::optional{active_snap_->snapped_world};
      if (!source) return;
      resize_world = {source->x + grab_offset.x, source->y + grab_offset.y};
    }
    (void)direct;
    const auto sample_local = core::transform_point(handle_start_world_inverse_, resize_world);
    const double dx = sample_local.x - handle_start_pointer_local_.x;
    const double dy = sample_local.y - handle_start_pointer_local_.y;
    const bool horizontal = *active_handle_ == TransformHandle::north_west ||
        *active_handle_ == TransformHandle::west ||
        *active_handle_ == TransformHandle::south_west ||
        *active_handle_ == TransformHandle::north_east ||
        *active_handle_ == TransformHandle::east ||
        *active_handle_ == TransformHandle::south_east;
    const bool vertical = *active_handle_ == TransformHandle::north_west ||
        *active_handle_ == TransformHandle::north ||
        *active_handle_ == TransformHandle::north_east ||
        *active_handle_ == TransformHandle::south_west ||
        *active_handle_ == TransformHandle::south ||
        *active_handle_ == TransformHandle::south_east;
    const bool from_center = handle_modifiers_.testFlag(Qt::AltModifier);
    const bool constrain = handle_modifiers_.testFlag(Qt::ShiftModifier);
    const double center_multiplier = from_center ? 2.0 : 1.0;
    double x_factor = 1.0 + (west ? -dx : dx) * center_multiplier /
        std::max(1.0e-9, handle_start_local_size_.x);
    double y_factor = 1.0 + (north ? -dy : dy) * center_multiplier /
        std::max(1.0e-9, handle_start_local_size_.y);
    x_factor = std::max(0.01, x_factor);
    y_factor = std::max(0.01, y_factor);
    if (constrain) {
      const double factor = horizontal && !vertical ? x_factor
          : vertical && !horizontal ? y_factor
          : std::abs(x_factor - 1.0) >= std::abs(y_factor - 1.0)
              ? x_factor : y_factor;
      x_factor = factor;
      y_factor = factor;
    }
    const bool resize_x = horizontal || constrain;
    const bool resize_y = vertical || constrain;
    core::Point new_scale = handle_start_scale_;
    core::Rect new_bounds = handle_start_bounds_;

    const bool shape = handle_resize_mode_ == core::CanvasResizeMode::shape;
    if (shape && handle_resize_path_) {
      const core::Point anchor{
          !from_center && horizontal ? (west ? handle_start_bounds_.x + handle_start_bounds_.width
                                              : handle_start_bounds_.x)
              : handle_start_bounds_.x + handle_start_bounds_.width * 0.5,
          !from_center && vertical ? (north ? handle_start_bounds_.y + handle_start_bounds_.height
                                             : handle_start_bounds_.y)
              : handle_start_bounds_.y + handle_start_bounds_.height * 0.5};
      const auto result = editor_.paths.stream_resize_path(
          {resize_x ? x_factor : 1.0, resize_y ? y_factor : 1.0}, anchor);
      if (!result.ok) failed_(QString::fromStdString(result.message));
      else { submit_scene_and_overlays(); }
      return;
    }
    if (shape && handle_start_primitive_) {
      const auto plan = core::primitive_shape_resize(*handle_start_primitive_,
          {resize_x ? x_factor : 1.0, resize_y ? y_factor : 1.0}, resize_x, resize_y);
      edits = plan.edits;
      new_bounds = plan.bounds;
    } else if (shape && handle_start_area_text_size_) {
      const double width = resize_x ? handle_start_area_text_size_->x * x_factor
                                    : handle_start_area_text_size_->x;
      const double height = resize_y ? handle_start_area_text_size_->y * y_factor
                                     : handle_start_area_text_size_->y;
      if (resize_x) edits.push_back({std::string(core::kTextFrameWidth), width});
      if (resize_y) edits.push_back({std::string(core::kTextFrameHeight), height});
      new_bounds.width = width;
      new_bounds.height = height;
    } else {
      if (resize_x) {
        new_scale.x = handle_start_scale_.x * x_factor;
        edits.push_back({std::string(core::kTransformScaleX), new_scale.x});
      }
      if (resize_y) {
        new_scale.y = handle_start_scale_.y * y_factor;
        edits.push_back({std::string(core::kTransformScaleY), new_scale.y});
      }
      transform_resized = std::abs(new_scale.x - handle_start_scale_.x) > 1e-9 ||
          std::abs(new_scale.y - handle_start_scale_.y) > 1e-9;
    }

    const core::Point new_center{new_bounds.x + new_bounds.width * 0.5,
                                 new_bounds.y + new_bounds.height * 0.5};
    core::Point anchor_local = new_center;
    if (!from_center) {
      if (horizontal) {
        anchor_local.x = west ? new_bounds.x + new_bounds.width
                              : east ? new_bounds.x : new_center.x;
      }
      if (vertical) {
        anchor_local.y = north ? new_bounds.y + new_bounds.height
                               : south ? new_bounds.y : new_center.y;
      }
    }
    const core::Point anchor_parent = from_center ? handle_center_parent_
                                                  : handle_opposite_parent_;
    const double radians = handle_start_rotation_ * std::numbers::pi / 180.0;
    const double cosine = std::cos(radians);
    const double sine = std::sin(radians);
    const double local_x = (anchor_local.x - handle_start_transform_.origin.x) * new_scale.x;
    const double local_y = (anchor_local.y - handle_start_transform_.origin.y) * new_scale.y;
    const core::Point new_position{
        anchor_parent.x - local_x * cosine + local_y * sine,
        anchor_parent.y - local_x * sine - local_y * cosine};
    edits.push_back({std::string(core::kTransformPositionX), new_position.x});
    edits.push_back({std::string(core::kTransformPositionY), new_position.y});
  }

  const auto result = editor_.properties.stream_properties(edits);
  if (!result.ok) { failed_(QString::fromStdString(result.message)); return; }
  submit_scene_and_overlays();
  if (transform_resized) scale_notice_->resized_transform();
}

}  // namespace vecto::ui::windows
