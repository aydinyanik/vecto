#include "product_canvas.hpp"
#include "vecto/core/published_frame.hpp"
#include "vecto/core/path_commands.hpp"
#include "vecto/core/perspective_commands.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"

namespace vecto::ui::windows {

const core::ShapeBuilderRegion* ProductCanvas::shape_builder_hovered_region() const {
  if (!shape_builder_plan_ || !shape_builder_hovered_) return nullptr;
  const auto found = std::ranges::find(shape_builder_plan_->regions,
                                       *shape_builder_hovered_,
                                       &core::ShapeBuilderRegion::key);
  return found == shape_builder_plan_->regions.end() ? nullptr : &*found;
}

bool ProductCanvas::ensure_shape_builder_plan(
    std::optional<core::Point> world) {
  if (!shape_builder_tool_active_) return false;
  if (shape_builder_plan_ &&
      shape_builder_plan_->document_revision == editor_.session.document().mutation_revision() &&
      shape_builder_plan_->selection == editor_.session.selection().ordered) return true;
  shape_builder_plan_.reset();
  shape_builder_selected_.clear();
  shape_builder_hovered_.reset();
  auto result = core::prepare_shape_builder(
      editor_.session.document(), editor_.frame.scene(), editor_.session.selection().ordered);
  if (!result.plan && world)
    result = core::discover_shape_builder(editor_.session.document(),
                                          editor_.frame.scene(), *world);
  if (!result.plan) {
    shape_builder_status_ = editor_.session.selection().ordered.empty()
        ? QStringLiteral("Paint over a filled shape or stroked curve to begin · Shift-click adds sources")
        : QString::fromStdString(result.message);
    return false;
  }
  shape_builder_plan_ = std::move(*result.plan);
  if (editor_.session.selection().ordered != shape_builder_plan_->selection) {
    (void)editor_.session.set_selection(shape_builder_plan_->selection,
                                shape_builder_plan_->primary);
  }
  shape_builder_status_ = QStringLiteral(
      "Shape Builder ready · paint regions · Alt removes paint · click empty or right-click to confirm");
  return true;
}

bool ProductCanvas::add_shape_builder_source(core::Point world) {
  const bool had_plan = shape_builder_plan_.has_value();
  if (!ensure_shape_builder_plan(world)) {
    changed_(); return false;
  }
  if (!had_plan) {
    shape_builder_status_ = QStringLiteral("%1 Shape Builder source curve%2 selected")
        .arg(shape_builder_plan_->source_ids.size())
        .arg(shape_builder_plan_->source_ids.size() == 1 ? QString{} : QStringLiteral("s"));
    submit_scene(); changed_(); return true;
  }
  if (shape_builder_plan_->selection.size() >= core::kMaxShapeBuilderOperands) {
    shape_builder_status_ = QStringLiteral("Shape Builder supports at most 8 source curves");
    changed_(); return false;
  }
  const auto id = core::shape_builder_source_at_point(
      editor_.session.document(), editor_.frame.scene(),
      shape_builder_plan_->selection, world);
  if (!id) {
    shape_builder_status_ = QStringLiteral(
        "Shift-click a new visible, unlocked, filled sibling curve");
    changed_(); return false;
  }
  auto selection = shape_builder_plan_->selection;
  selection.push_back(*id);
  auto result = core::prepare_shape_builder(
      editor_.session.document(), editor_.frame.scene(), selection);
  if (!result.plan) {
    shape_builder_status_ = QString::fromStdString(result.message);
    changed_(); return false;
  }
  shape_builder_plan_ = std::move(*result.plan);
  shape_builder_selected_.clear();
  shape_builder_hovered_.reset();
  (void)editor_.session.set_selection(shape_builder_plan_->selection,
                              shape_builder_plan_->primary);
  shape_builder_status_ = QStringLiteral(
      "%1 Shape Builder source curves · paint regions to continue")
      .arg(shape_builder_plan_->source_ids.size());
  submit_scene_and_overlays(); changed_();
  return true;
}

void ProductCanvas::update_shape_builder_hover(core::Point world,
                                                       bool subtract) {
  const bool had_plan = shape_builder_plan_.has_value();
  if (!ensure_shape_builder_plan(world)) return;
  if (!had_plan) changed_();
  const auto* region = core::shape_builder_region_at_point(*shape_builder_plan_, world);
  const auto next_hover = region ? std::optional<std::size_t>{region->key} : std::nullopt;
  const bool hover_changed = shape_builder_hovered_ != next_hover;
  const bool action_changed = shape_builder_subtracting_ != subtract;
  shape_builder_hovered_ = next_hover;
  shape_builder_subtracting_ = subtract;
  bool selection_changed{};
  if (shape_builder_gesture_active_ && region) {
    const auto selected = std::ranges::find(shape_builder_selected_, region->key);
    if (subtract) {
      if (selected != shape_builder_selected_.end()) {
        shape_builder_selected_.erase(selected); selection_changed = true;
      }
    } else if (selected == shape_builder_selected_.end()) {
      if (shape_builder_selected_.size() >= core::kMaxShapeBuilderGestureRegions) {
        shape_builder_gesture_active_ = false;
        shape_builder_status_ = QStringLiteral(
            "Shape Builder gestures are limited to 64 regions");
      } else {
        shape_builder_selected_.push_back(region->key); selection_changed = true;
      }
    }
  }
  if (hover_changed || action_changed || selection_changed) {
    submit_scene();
    if (selection_changed && shape_builder_previewed) shape_builder_previewed();
  }
}

bool ProductCanvas::begin_shape_builder_gesture(core::Point world,
                                                        bool subtract) {
  if (!ensure_shape_builder_plan(world)) { changed_(); return false; }
  const auto* region = core::shape_builder_region_at_point(*shape_builder_plan_, world);
  if (!region) return false;
  shape_builder_gesture_active_ = true;
  shape_builder_subtracting_ = subtract;
  shape_builder_stroke_start_ = shape_builder_selected_;
  update_shape_builder_hover(world, subtract);
  shape_builder_status_ = subtract ? QStringLiteral("Removing painted regions...")
      : QStringLiteral("Painting Shape Builder regions...");
  grabMouse(); submit_scene(); changed_();
  return true;
}

void ProductCanvas::complete_shape_builder_gesture(bool canceled) {
  if (!shape_builder_gesture_active_) return;
  shape_builder_gesture_active_ = false;
  if (canceled) {
    shape_builder_selected_ = shape_builder_stroke_start_;
    shape_builder_status_ = QStringLiteral("Shape Builder stroke canceled");
  } else {
    shape_builder_status_ = QStringLiteral(
        "%1 region%2 painted · paint more · click empty or right-click to confirm")
        .arg(shape_builder_selected_.size())
        .arg(shape_builder_selected_.size() == 1 ? QString{} : QStringLiteral("s"));
  }
  shape_builder_stroke_start_.clear();
  submit_scene(); changed_();
}

void ProductCanvas::clear_shape_builder_hover() {
  if (shape_builder_gesture_active_ || !shape_builder_hovered_) return;
  shape_builder_hovered_.reset();
  submit_scene();
}

void ProductCanvas::cancel_shape_builder_session() {
  shape_builder_plan_.reset();
  shape_builder_selected_.clear();
  shape_builder_hovered_.reset();
  shape_builder_stroke_start_.clear();
  shape_builder_gesture_active_ = false;
  (void)ensure_shape_builder_plan();
  shape_builder_status_ = QStringLiteral("Shape Builder session canceled");
  submit_scene_and_overlays(); changed_();
}

void ProductCanvas::confirm_shape_builder_session() {
  if (!shape_builder_plan_) return;
  if (shape_builder_gesture_active_) complete_shape_builder_gesture(false);
  if (shape_builder_selected_.empty()) {
    shape_builder_status_ = QStringLiteral(
        "Paint at least one Shape Builder region before confirming");
    changed_(); return;
  }
  std::vector<core::ShapeBuilderRegion> selected;
  selected.reserve(shape_builder_selected_.size());
  for (const auto key : shape_builder_selected_) {
    const auto found = std::ranges::find(shape_builder_plan_->regions, key,
                                         &core::ShapeBuilderRegion::key);
    if (found != shape_builder_plan_->regions.end()) selected.push_back(*found);
  }
  const auto result = editor_.paths.commit_shape_builder(
      shape_builder_mode_, selected, shape_builder_plan_->document_revision);
  if (!result.ok) {
    shape_builder_status_ = QString::fromStdString(result.message);
    failed_(shape_builder_status_); changed_(); return;
  }
  shape_builder_plan_.reset();
  shape_builder_selected_.clear();
  shape_builder_hovered_.reset();
  shape_builder_status_ = QString::fromStdString(result.message);
  submit_scene_and_overlays(); changed_();
}

void ProductCanvas::set_shape_builder_mode(core::ShapeBuilderMode mode) {
  if (shape_builder_mode_ == mode) return;
  shape_builder_mode_ = mode;
  const QString label = mode == core::ShapeBuilderMode::intersect
      ? QStringLiteral("Intersect") : mode == core::ShapeBuilderMode::create
      ? QStringLiteral("Create") : QStringLiteral("Erase");
  shape_builder_status_ = label +
      QStringLiteral(" mode · paint regions · click empty or right-click to confirm");
  submit_scene(); changed_();
}

core::Point ProductCanvas::snap_handle_world(
    core::Point world, Qt::KeyboardModifiers modifiers,
    std::optional<core::Uuid> excluded, std::optional<core::Point> origin,
    std::optional<core::Point> guide_direction) {
  core::SnapQuery query;
  query.moving_world = world;
  query.guide_direction_world = guide_direction;
  query.world_to_view_scale = current_projection().scale;
  query.toolkit_scale = devicePixelRatioF();
  query.grid_size = snap_preferences_.grid_size;
  query.enabled_classes = snap_preferences_.enabled &&
      !modifiers.testFlag(Qt::AltModifier)
      ? core::enabled_snap_classes(snap_preferences_) : 0;
  if (excluded) query.excluded_sources = {*excluded};
  const bool orthogonal = origin && modifiers.testFlag(Qt::ShiftModifier);
  const bool plane_constraint = orthogonal && (excluded
      ? core::perspective_ancestor(editor_.session.displayed_document(), *excluded, core::PerspectiveRole::plane).has_value()
      : editor_.perspective.drawing_plane().has_value());
  if (plane_constraint) {
    query.gesture_origin_world = origin;
    query.angle_constraint = core::AngleConstraint::degrees_90;
  }
  bool horizontal{};
  if (orthogonal && !plane_constraint) {
    horizontal = std::abs(world.x - origin->x) >= std::abs(world.y - origin->y);
    if (horizontal) world.y = origin->y;
    else world.x = origin->x;
    query.moving_world = world;
    query.guide_direction_world = horizontal ? core::Point{1.0, 0.0} : core::Point{0.0, 1.0};
  }
  active_snap_ = perspective_snap(query);
  if (orthogonal && !plane_constraint) {
    if (active_snap_ && (horizontal
        ? std::abs(active_snap_->snapped_world.y - world.y)
        : std::abs(active_snap_->snapped_world.x - world.x)) > 1.0e-9)
      active_snap_.reset();
    if (!active_snap_) {
      active_snap_ = core::SnapResult{};
      active_snap_->input_world = query.moving_world;
      active_snap_->snapped_world = world;
      active_snap_->target_class = core::SnapClass::orthogonal_constraint;
      active_snap_->overlays.push_back({core::SnapOverlayPrimitive::Kind::line,
          *origin, world, "ORT"});
    }
  }
  return active_snap_ ? active_snap_->snapped_world : world;
}

std::optional<core::SnapResult> ProductCanvas::snap_resize_world_point(
    core::Point sample_world, TransformHandle handle) const {
  if (!snap_preferences_.enabled || handle_modifiers_.testFlag(Qt::AltModifier))
    return std::nullopt;
#include "product_canvas_perspective_resize.inc"
  const bool snap_x = handle != TransformHandle::north &&
      handle != TransformHandle::south;
  const bool snap_y = handle != TransformHandle::east &&
      handle != TransformHandle::west;
  struct Choice final {
    double value{};
    double pixels{};
    int priority{};
    core::SnapClass kind{core::SnapClass::object_bound};
  };
  std::array<std::optional<Choice>, 2> choices;
  const auto projection = handle_start_projection_;
  const auto selected_roots = editor_.session.document().hierarchy_roots(
      editor_.session.selection().ordered);
  const auto selected_branch = [&](const core::Uuid& owner) {
    if (std::ranges::find(selected_roots, owner) != selected_roots.end()) return true;
    auto parent = editor_.session.document().parent_of(owner);
    while (parent) {
      if (std::ranges::find(selected_roots, *parent) != selected_roots.end()) return true;
      parent = editor_.session.document().parent_of(*parent);
    }
    return false;
  };
  std::array<std::optional<core::SnapResult>, 2> spacing_snaps;
  const auto handle_world = core::inverse(handle_start_world_inverse_);
  const bool world_axis_aligned = handle_world &&
      std::abs(handle_world->b) <= 1.0e-9 && std::abs(handle_world->c) <= 1.0e-9;
  if ((snap_preferences_.object_spacing || snap_preferences_.padding) &&
      world_axis_aligned) {
    const bool west = handle == TransformHandle::north_west ||
        handle == TransformHandle::west || handle == TransformHandle::south_west;
    const bool east = handle == TransformHandle::north_east ||
        handle == TransformHandle::east || handle == TransformHandle::south_east;
    const bool north = handle == TransformHandle::north_west ||
        handle == TransformHandle::north || handle == TransformHandle::north_east;
    const bool south = handle == TransformHandle::south_west ||
        handle == TransformHandle::south || handle == TransformHandle::south_east;
    const bool minimum_x = (west && handle_world->a >= 0.0) ||
                           (east && handle_world->a < 0.0);
    const bool minimum_y = (north && handle_world->d >= 0.0) ||
                           (south && handle_world->d < 0.0);
    core::Rect resized = handle_start_world_bounds_;
    const double right = resized.x + resized.width;
    const double bottom = resized.y + resized.height;
    bool valid_x = snap_x;
    bool valid_y = snap_y;
    if (snap_x && minimum_x && sample_world.x < right) {
      resized.x = sample_world.x;
      resized.width = right - sample_world.x;
    } else if (snap_x && !minimum_x && sample_world.x > resized.x) {
      resized.width = sample_world.x - resized.x;
    } else if (snap_x) {
      valid_x = false;
    }
    if (snap_y && minimum_y && sample_world.y < bottom) {
      resized.y = sample_world.y;
      resized.height = bottom - sample_world.y;
    } else if (snap_y && !minimum_y && sample_world.y > resized.y) {
      resized.height = sample_world.y - resized.y;
    } else if (snap_y) {
      valid_y = false;
    }

    core::SnapQuery spacing;
    spacing.moving_world = sample_world;
    spacing.moving_bounds_world = resized;
    spacing.world_to_view_scale = projection.scale;
    spacing.toolkit_scale = devicePixelRatioF();
    for (std::size_t axis = 0; axis < spacing_snaps.size(); ++axis) {
      if ((axis == 0 && !valid_x) || (axis == 1 && !valid_y)) continue;
      spacing.equal_spacing_axis = axis == 0
          ? core::SnapAxis::horizontal : core::SnapAxis::vertical;
      spacing.equal_spacing_resize_edge = axis == 0
          ? (minimum_x ? core::SnapResizeEdge::minimum : core::SnapResizeEdge::maximum)
          : (minimum_y ? core::SnapResizeEdge::minimum : core::SnapResizeEdge::maximum);
      const auto consider_mode = [&](std::uint32_t enabled,
                                     bool exclude_selected_descendants) {
        spacing.enabled_classes = enabled;
        spacing.excluded_sources = selected_roots;
        if (exclude_selected_descendants) {
          for (const auto& item : editor_.frame.scene().items) {
            if (selected_branch(item.owner) &&
                std::ranges::find(spacing.excluded_sources, item.owner) ==
                    spacing.excluded_sources.end())
              spacing.excluded_sources.push_back(item.owner);
          }
        }
        const auto candidate = perspective_snap(spacing);
        if (candidate && (!spacing_snaps[axis] ||
            candidate->distance_view_pixels <
                spacing_snaps[axis]->distance_view_pixels - 1.0e-9))
          spacing_snaps[axis] = candidate;
      };
      if (snap_preferences_.object_spacing)
        consider_mode(core::snap_equal_spacing, true);
      if (snap_preferences_.padding)
        consider_mode(core::snap_padding, false);
    }
  }
  const auto consider = [&](int axis, double value, core::SnapClass kind, int priority) {
    if ((axis == 0 && !snap_x) || (axis == 1 && !snap_y)) return;
    const double source = axis == 0 ? sample_world.x : sample_world.y;
    const double pixels = std::abs(value - source) * projection.scale;
    if (pixels > core::kSnapToleranceLogicalPixels) return;
    auto& best = choices[static_cast<std::size_t>(axis)];
    if (!best || pixels < best->pixels - 1.0e-9 ||
        (std::abs(pixels - best->pixels) <= 1.0e-9 && priority < best->priority))
      best = Choice{value, pixels, priority, kind};
  };
  const auto add_bounds = [&](const core::Rect& bounds, int priority_offset) {
    if (snap_preferences_.object_bounds) {
      consider(0, bounds.x, core::SnapClass::object_bound, priority_offset + 1);
      consider(0, bounds.x + bounds.width, core::SnapClass::object_bound,
               priority_offset + 1);
      consider(1, bounds.y, core::SnapClass::object_bound, priority_offset + 1);
      consider(1, bounds.y + bounds.height, core::SnapClass::object_bound,
               priority_offset + 1);
    }
    if (snap_preferences_.object_centers) {
      consider(0, bounds.x + bounds.width * 0.5, core::SnapClass::object_center,
               priority_offset);
      consider(1, bounds.y + bounds.height * 0.5, core::SnapClass::object_center,
               priority_offset);
    }
  };
  for (const auto& item : editor_.frame.scene().items) {
    if (!selected_branch(item.owner)) add_bounds(item.transformed_bounds, 0);
  }
  for (const auto& board : editor_.frame.scene().artboards) {
    const auto& bounds = board.world_bounds;
    for (double value : {bounds.x, bounds.x + bounds.width * 0.5,
                         bounds.x + bounds.width})
      consider(0, value, core::SnapClass::artboard, 2);
    for (double value : {bounds.y, bounds.y + bounds.height * 0.5,
                         bounds.y + bounds.height})
      consider(1, value, core::SnapClass::artboard, 2);
  }
  if (snap_preferences_.grid) {
    consider(0, std::round(sample_world.x / snap_preferences_.grid_size) *
                    snap_preferences_.grid_size,
             core::SnapClass::grid, 3);
    consider(1, std::round(sample_world.y / snap_preferences_.grid_size) *
                    snap_preferences_.grid_size,
             core::SnapClass::grid, 3);
  }
  if (!choices[0] && !choices[1] && !spacing_snaps[0] && !spacing_snaps[1])
    return std::nullopt;
  core::SnapResult result;
  result.input_world = sample_world;
  result.snapped_world = sample_world;
  const auto visible = visible_world_bounds();
  const core::Point top_left{visible.x, visible.y};
  const core::Point bottom_right{visible.x + visible.width, visible.y + visible.height};
  int result_priority = std::numeric_limits<int>::max();
  bool specialized_snap_used{};
  for (std::size_t axis = 0; axis < 2; ++axis) {
    const bool use_spacing = spacing_snaps[axis] &&
        (!choices[axis] || spacing_snaps[axis]->distance_view_pixels <
                              choices[axis]->pixels - 1.0e-9);
    if (use_spacing) {
      if (axis == 0) result.snapped_world.x = spacing_snaps[axis]->snapped_world.x;
      else result.snapped_world.y = spacing_snaps[axis]->snapped_world.y;
      result.target_class = spacing_snaps[axis]->target_class;
      specialized_snap_used = true;
      result.equal_spacing_sources.insert(
          result.equal_spacing_sources.end(),
          spacing_snaps[axis]->equal_spacing_sources.begin(),
          spacing_snaps[axis]->equal_spacing_sources.end());
      result.overlays.insert(result.overlays.end(),
                             spacing_snaps[axis]->overlays.begin(),
                             spacing_snaps[axis]->overlays.end());
      continue;
    }
    if (!choices[axis]) continue;
    const std::string label(core::snap_class_label(choices[axis]->kind));
    if (axis == 0) {
      result.snapped_world.x = choices[axis]->value;
      result.overlays.push_back({core::SnapOverlayPrimitive::Kind::line,
          {choices[axis]->value, top_left.y},
          {choices[axis]->value, bottom_right.y}, label});
    } else {
      result.snapped_world.y = choices[axis]->value;
      result.overlays.push_back({core::SnapOverlayPrimitive::Kind::line,
          {top_left.x, choices[axis]->value},
          {bottom_right.x, choices[axis]->value}, label});
    }
    if (!specialized_snap_used && choices[axis]->priority < result_priority) {
      result.target_class = choices[axis]->kind;
      result_priority = choices[axis]->priority;
    }
  }
  result.snapped_local = core::transform_point(handle_start_world_inverse_,
                                                result.snapped_world);
  result.distance_view_pixels = std::hypot(
      result.snapped_world.x - sample_world.x,
      result.snapped_world.y - sample_world.y) * projection.scale;
  return result;
}

}  // namespace vecto::ui::windows
