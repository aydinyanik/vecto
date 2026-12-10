#include "vecto/core/constraint_commands.hpp"
#include "product_canvas.hpp"
#include "vecto/core/artboard_commands.hpp"
#include "vecto/core/evaluation_commands.hpp"
#include "vecto/core/hierarchy_commands.hpp"
#include "vecto/core/path_commands.hpp"
#include "vecto/core/perspective_commands.hpp"
#include "vecto/core/point_tag_commands.hpp"
#include "vecto/core/property_commands.hpp"
#include "vecto/core/tool_commands.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/published_frame.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/splat_point_commands.hpp"
#include "vecto/core/timeline_commands.hpp"

#include <cmath>

namespace vecto::ui::windows {

bool ProductCanvas::begin_selection_move(
    QPointF view, Qt::KeyboardModifiers modifiers, bool origin_move) {
  const auto primary = editor_.session.selection().primary;
  if (!primary || editor_.session.document().effective_lock(*primary, core::LockScope::transform))
    return false;
  if (spatial_move_context(true)) return begin_spatial_move(view,7,modifiers);
  const auto plane = core::perspective_ancestor(editor_.session.displayed_document(), *primary, core::PerspectiveRole::plane);
  if (plane && !editor_.perspective.perspective_plane_available(*plane)) return false;
  for (const auto& root : editor_.session.document().hierarchy_roots(editor_.session.selection().ordered))
    if (core::perspective_ancestor(editor_.session.displayed_document(), root, core::PerspectiveRole::plane) != plane) {
      status_changed_(QStringLiteral("Move faces together with their Linked Face Group; direct moves require one plane"));
      return false;
    }
  // Arm the gesture without changing evaluation quality until the drag starts.
  move_copy_drag_ = modifiers.testFlag(Qt::AltModifier);
  handle_modifiers_ = move_press_modifiers_ = modifiers;
  move_press_view_ = view;
  move_origin_drag_ = origin_move;
  move_drag_started_ = move_start_valid_ = false;
  dragging_ = true;
  gesture_updates_.begin_gesture();
  grabMouse();
  return true;
}

bool ProductCanvas::start_selection_move() {
  if (refuse_pinned_transform()) { cancel_selection_move(); return false; }
  if (const auto refusal = layer_refusal({core::kTransformPositionX, core::kTransformPositionY});
      !refusal.isEmpty() && !move_copy_drag_) {
    cancel_selection_move();
    status_changed_(refusal);
    return false;
  }
  // A Solved Camera's solved position stays the solve's: the move skips it and moves the rest (solved_channel_edits.hpp,
  // in stream_move). A camera reaches this 2-D move only together with other objects (alone, or with other cameras of
  // the shown artboard, it takes the 3-D move, which refuses when nothing is left to edit).
  const auto plane = core::perspective_ancestor(editor_.session.displayed_document(),
      *editor_.session.selection().primary, core::PerspectiveRole::plane);
  const bool linked_drag = move_copy_drag_ && move_press_modifiers_.testFlag(Qt::ControlModifier);
  const auto begun = move_copy_drag_ ? editor_.hierarchy.begin_drag_copy(linked_drag)
                                    : editor_.session.begin_transaction("Move Selection");
  if (!begun.ok) {
    cancel_selection_move();
    failed_(QString::fromStdString(begun.message));
    return false;
  }
  move_drag_started_ = true;
  // Keep Children in Place: the moved objects' children stay put (a drag copy brings its own).
  if (!move_copy_drag_) editor_.tools.hold_children_for_gesture();
  const auto view = move_press_view_;
  const auto world = current_projection().view_to_world({view.x(), view.y()});
  const auto sampled = core::sampled_document_at_frame(
      editor_.session.document(), editor_.timeline.current_frame(), editor_.session.document().mutation_revision() + 1, {});
  const auto* transform = editor_.session.selection().primary
      ? sampled->transform_of(*editor_.session.selection().primary) : nullptr;
  move_start_parent_inverse_.reset();
  move_start_plane_inverse_.reset(); move_start_plane_mapping_.reset();
  if (plane) if (const auto mapping = core::perspective_plane_mapping(sampled, *plane)) {
    move_start_plane_inverse_ = mapping->world_to_source_world;
    move_start_plane_mapping_ = mapping->plane_to_world;
  }
  if (editor_.session.selection().primary) {
    const auto input = core::transform_input_world_matrix(sampled, *editor_.session.selection().primary);
    move_start_parent_inverse_ = input ? core::inverse(*input) : std::nullopt;
  }
  const auto source_world = move_start_plane_inverse_ ? move_start_plane_inverse_->map(world) : std::optional{world};
  const auto pointer = move_start_parent_inverse_ && source_world
      ? std::optional<core::Point>{core::transform_point(*move_start_parent_inverse_, *source_world)}
      : std::nullopt;
  if (!pointer || !transform) {
    cancel_selection_move();
    return false;
  }
  move_offset_ = {transform->position.x - pointer->x, transform->position.y - pointer->y};
  move_constraint_drag_ = !move_copy_drag_ && !plane && editor_.session.selection().ordered.size() == 1
      ? editor_.constraints.position_drag(*editor_.session.selection().primary) : std::nullopt;
  move_start_pointer_world_ = world;
  move_start_primary_position_ = transform->position;
  move_start_world_matrix_ = sampled->world_matrix(*editor_.session.selection().primary)
      .value_or(core::AffineTransform{});
  move_start_baselines_world_.clear();
  bool has_bounds = false;
  const auto selected_roots = editor_.session.document().hierarchy_roots(editor_.session.selection().ordered);
  for (const auto& draw : editor_.frame.scene().items) {
    bool selected = std::ranges::find(selected_roots, draw.owner) != selected_roots.end();
    auto parent = editor_.session.document().parent_of(draw.owner);
    while (!selected && parent) {
      selected = std::ranges::find(selected_roots, *parent) != selected_roots.end();
      parent = editor_.session.document().parent_of(*parent);
    }
    if (!selected) continue;
    if (draw.text_layout) {
      for (const auto& line : draw.text_layout->lines) {
        const double left = draw.text_layout->layout_bounds.x;
        for (double x : {left, left + line.width * 0.5, left + line.width})
          move_start_baselines_world_.push_back(core::transform_point(
              draw.world_matrix, {x, line.baseline}));
      }
    }
    move_start_bounds_world_ = has_bounds
        ? core::united(move_start_bounds_world_, draw.transformed_bounds) : draw.transformed_bounds;
    has_bounds = true;
  }
  // Procedural parents may replace every source DrawItem (or emit nothing).
  // Include each selected root's manipulation geometry for mixed selections too.
  for (const auto& root : selected_roots) {
    if (const auto geometry = find_selected_geometry(root)) {
      const auto bounds = core::transformed_bounds(geometry->local_bounds, geometry->world_matrix);
      move_start_bounds_world_ = has_bounds ? core::united(move_start_bounds_world_, bounds) : bounds;
      has_bounds = true;
    }
  }
  if (!has_bounds) include_point_cloud_move_bounds(selected_roots, move_start_bounds_world_, has_bounds);
  // Origin handles and held-V drags can move non-rendering nodes such as Effectors.
  if (!has_bounds && move_origin_drag_) {
    const auto origin = core::transform_point(move_start_world_matrix_, transform->origin);
    move_start_bounds_world_ = {origin.x, origin.y, 0.0, 0.0};
    has_bounds = true;
  }
  move_start_valid_ = has_bounds;
  snapping_.rebuild(editor_.session.displayed_document(), editor_.frame.scene());
  return true;
}

void ProductCanvas::finish_selection_move(QPointF view) {
  gesture_updates_.flush(view);
  const bool moved = move_drag_started_;
  move_drag_started_ = false;
  dragging_ = false;
  move_copy_drag_ = false;
  move_start_valid_ = false;
  active_snap_.reset();
  std::optional<core::Uuid> destination;
  const auto world = current_projection().view_to_world({view.x(), view.y()});
  // The held-V pointer can be far from the selection; it is not an artboard drop target.
  if (moved && !move_shortcut_drag_ && !move_start_plane_inverse_) {
    for (auto board = editor_.frame.scene().artboards.rbegin();
         board != editor_.frame.scene().artboards.rend(); ++board) {
      const auto local = core::inverse_transformed_point(world, board->transform);
      if (local && local->x >= 0 && local->y >= 0 && local->x <= board->width &&
          local->y <= board->height) { destination = board->id; break; }
    }
  }
  move_shortcut_drag_ = false;
  if (!move_shortcut_held_) restore_move_shortcut_cursor();
  releaseMouse();
  if (!moved) { update_overlays(); return; }
  const auto committed = destination
      ? editor_.hierarchy.finish_move_to_artboard(*destination) : editor_.session.commit_transaction();
  if (!committed.ok && editor_.session.transaction_active()) (void)editor_.session.cancel_transaction();
  if (!committed.ok) failed_(QString::fromStdString(committed.message));
  submit_settled_gesture();
}

void ProductCanvas::cancel_selection_move() {
  gesture_updates_.discard();
  const bool moved = move_drag_started_;
  move_drag_started_ = false;
  dragging_ = false;
  move_start_valid_ = false;
  move_copy_drag_ = false;
  move_shortcut_drag_ = false;
  if (!move_shortcut_held_) restore_move_shortcut_cursor();
  active_snap_.reset();
  releaseMouse();
  if (!moved) { update_overlays(); return; }
  (void)editor_.session.cancel_transaction();
  submit_scene();
  changed_();
}

void ProductCanvas::move_to(QPointF view) {
  if (!dragging_ || !editor_.session.selection().primary) return;
  // Release also flushes this path. A selection click must not stream sampled
  // transforms into authored intent or snap the object without an actual drag.
  if (!move_drag_started_) {
    if ((view - move_press_view_).manhattanLength() < QApplication::startDragDistance()) return;
    if (!start_selection_move()) return;
  }
  if (!move_start_valid_) return;
  const auto projection = current_projection();
  const core::Point pointer_world = projection.view_to_world({view.x(), view.y()});
  core::Point world_delta{pointer_world.x - move_start_pointer_world_.x,
                          pointer_world.y - move_start_pointer_world_.y};
  const bool shift = handle_modifiers_.testFlag(Qt::ShiftModifier);
  const bool orthogonal = shift &&
      (!snap_preferences_.enabled || snap_preferences_.orthogonal);
  active_snap_.reset();
  if (move_start_plane_mapping_) {
    core::SnapQuery query;
    query.moving_world = pointer_world;
    query.gesture_origin_world = move_start_pointer_world_;
    query.plane_to_world = move_start_plane_mapping_;
    query.plane = core::perspective_ancestor(editor_.session.displayed_document(), *editor_.session.selection().primary,
        core::PerspectiveRole::plane);
    query.world_to_view_scale = projection.scale;
    query.toolkit_scale = devicePixelRatioF();
    query.grid_size = editor_.perspective.perspective_grid_size();
    query.excluded_sources = editor_.session.document().hierarchy_roots(editor_.session.selection().ordered);
    query.enabled_classes = snap_preferences_.enabled && (!handle_modifiers_.testFlag(Qt::AltModifier) || move_copy_drag_)
        ? core::enabled_snap_classes(snap_preferences_) : 0;
    if (orthogonal) query.angle_constraint = core::AngleConstraint::degrees_90;
    active_snap_ = snapping_.snap(query);
    if (active_snap_) world_delta = {active_snap_->snapped_world.x - move_start_pointer_world_.x,
                                    active_snap_->snapped_world.y - move_start_pointer_world_.y};
  } else if (orthogonal) {
    world_delta = core::orthogonal_delta_in_local_axes(
        world_delta, move_start_world_matrix_);
    active_snap_ = core::SnapResult{};
    active_snap_->target_class = core::SnapClass::orthogonal_constraint;
    const auto* transform = editor_.session.document().transform_of(*editor_.session.selection().primary);
    const auto pivot = core::transform_point(move_start_world_matrix_,
        transform ? transform->origin : core::Point{});
    active_snap_->input_world = pivot;
    active_snap_->snapped_world = {pivot.x + world_delta.x, pivot.y + world_delta.y};
    active_snap_->overlays.push_back({core::SnapOverlayPrimitive::Kind::line,
        pivot, active_snap_->snapped_world, "ORT"});
  } else if (snap_preferences_.enabled &&
             (!handle_modifiers_.testFlag(Qt::AltModifier) || move_copy_drag_)) {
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
    std::array<double, 2> spacing_corrections{};
    if (snap_preferences_.object_spacing) {
      const auto* transform = editor_.session.document().transform_of(*editor_.session.selection().primary);
      const core::Point pivot_start = transform
          ? core::transform_point(move_start_world_matrix_, transform->origin)
          : core::Point{move_start_world_matrix_.tx, move_start_world_matrix_.ty};
      core::SnapQuery spacing;
      spacing.moving_world = {pivot_start.x + world_delta.x,
                              pivot_start.y + world_delta.y};
      spacing.moving_bounds_world = core::Rect{
          move_start_bounds_world_.x + world_delta.x,
          move_start_bounds_world_.y + world_delta.y,
          move_start_bounds_world_.width, move_start_bounds_world_.height};
      spacing.excluded_sources = selected_roots;
      for (const auto& item : editor_.frame.scene().items) {
        if (selected_branch(item.owner) &&
            std::ranges::find(spacing.excluded_sources, item.owner) ==
                spacing.excluded_sources.end()) {
          spacing.excluded_sources.push_back(item.owner);
        }
      }
      spacing.enabled_classes = core::snap_equal_spacing;
      spacing.world_to_view_scale = projection.scale;
      spacing.toolkit_scale = devicePixelRatioF();
      for (std::size_t axis = 0; axis < spacing_snaps.size(); ++axis) {
        spacing.equal_spacing_axis = axis == 0
            ? core::SnapAxis::horizontal : core::SnapAxis::vertical;
        if (const auto snapped = perspective_snap(spacing)) {
          spacing_snaps[axis] = snapped;
          spacing_corrections[axis] = axis == 0
              ? snapped->snapped_world.x - spacing.moving_world.x
              : snapped->snapped_world.y - spacing.moving_world.y;
        }
      }
    }
    struct AxisChoice final {
      double correction{};
      double target{};
      double pixels{};
      int priority{};
      core::SnapClass kind{core::SnapClass::object_bound};
    };
    std::array<std::optional<AxisChoice>, 2> choices;
    const auto features = [&](const core::Rect& bounds, int axis) {
      std::vector<std::pair<double, core::SnapClass>> result;
      const double minimum = axis == 0 ? bounds.x : bounds.y;
      const double size = axis == 0 ? bounds.width : bounds.height;
      if (snap_preferences_.object_bounds) {
        result.emplace_back(minimum, core::SnapClass::object_bound);
        result.emplace_back(minimum + size, core::SnapClass::object_bound);
      }
      if (snap_preferences_.object_centers)
        result.emplace_back(minimum + size * 0.5, core::SnapClass::object_center);
      return result;
    };
    const core::Rect moved{move_start_bounds_world_.x + world_delta.x,
                           move_start_bounds_world_.y + world_delta.y,
                           move_start_bounds_world_.width,
                           move_start_bounds_world_.height};
    const auto consider = [&](int axis, double source, double target,
                              core::SnapClass kind, int priority) {
      const double correction = target - source;
      const double pixels = std::abs(correction) * projection.scale;
      if (pixels > core::kSnapToleranceLogicalPixels) return;
      auto& best = choices[static_cast<std::size_t>(axis)];
      if (!best || pixels < best->pixels - 1.0e-9 ||
          (std::abs(pixels - best->pixels) <= 1.0e-9 && priority < best->priority))
        best = AxisChoice{correction, target, pixels, priority, kind};
    };
    for (int axis = 0; axis < 2; ++axis) {
      const auto moving_features = features(moved, axis);
      for (const auto& item : editor_.frame.scene().items) {
        if (selected_branch(item.owner)) continue;
        for (const auto [source, source_kind] : moving_features)
          for (const auto [target, target_kind] : features(item.transformed_bounds, axis))
            consider(axis, source, target, target_kind,
                     target_kind == core::SnapClass::object_center ? 0 : 1);
      }
      for (const auto& board : editor_.frame.scene().artboards)
        for (const auto [source, source_kind] : moving_features) {
          const double minimum = axis == 0 ? board.world_bounds.x : board.world_bounds.y;
          const double size = axis == 0 ? board.world_bounds.width : board.world_bounds.height;
          for (double target : {minimum, minimum + size * 0.5, minimum + size})
            consider(axis, source, target, core::SnapClass::artboard, 2);
        }
      if (snap_preferences_.grid) {
        for (const auto [source, source_kind] : moving_features) {
          const double target = std::round(source / snap_preferences_.grid_size) *
              snap_preferences_.grid_size;
          consider(axis, source, target, core::SnapClass::grid, 3);
        }
      }
    }
    // Bounds alignment is axis-based; guide/curve capture must query actual 2D
    // moving features against the same service used by node and handle drags.
    std::optional<core::SnapResult> positional_snap;
    const core::Point unsnapped_delta = world_delta;
    {
      core::SnapQuery query;
      query.enabled_classes = core::enabled_snap_classes(snap_preferences_) &
          (core::snap_guides | core::snap_layout_guides | core::snap_curves);
      query.world_to_view_scale = projection.scale;
      query.toolkit_scale = devicePixelRatioF();
      query.excluded_sources = selected_roots;
      for (const auto& item : editor_.frame.scene().items)
        if (selected_branch(item.owner)) query.excluded_sources.push_back(item.owner);
      const auto* transform = editor_.session.document().transform_of(*editor_.session.selection().primary);
      const auto pivot = core::transform_point(move_start_world_matrix_,
          transform ? transform->origin : core::Point{});
      const auto consider_position = [&](core::Point point) {
        query.moving_world = point;
        const auto candidate = perspective_snap(query);
        if (!candidate) return;
        const bool corner = candidate->target_class == core::SnapClass::layout_guide_intersection;
        const bool captured_corner = positional_snap &&
            positional_snap->target_class == core::SnapClass::layout_guide_intersection;
        if (!positional_snap || (corner && !captured_corner) ||
            (corner == captured_corner && candidate->distance_view_pixels <
                positional_snap->distance_view_pixels)) positional_snap = candidate;
      };
      consider_position({pivot.x + world_delta.x, pivot.y + world_delta.y});
      for (double x : {moved.x, moved.x + moved.width * 0.5, moved.x + moved.width})
        for (double y : {moved.y, moved.y + moved.height * 0.5, moved.y + moved.height})
          consider_position({x, y});
    }
    const auto visible = visible_world_bounds();
    const core::Point world_top_left{visible.x, visible.y};
    const core::Point world_bottom_right{visible.x + visible.width, visible.y + visible.height};
    for (std::size_t axis = 0; axis < choices.size(); ++axis) {
      const double spacing_pixels =
          std::abs(spacing_corrections[axis]) * projection.scale;
      const bool use_spacing = spacing_snaps[axis] &&
          (!choices[axis] || spacing_pixels < choices[axis]->pixels - 1.0e-9);
      if (use_spacing) {
        if (axis == 0) world_delta.x += spacing_corrections[axis];
        else world_delta.y += spacing_corrections[axis];
        if (!active_snap_) active_snap_ = *spacing_snaps[axis];
        else {
          active_snap_->target_class = core::SnapClass::equal_spacing;
          active_snap_->equal_spacing_sources.insert(
              active_snap_->equal_spacing_sources.end(),
              spacing_snaps[axis]->equal_spacing_sources.begin(),
              spacing_snaps[axis]->equal_spacing_sources.end());
          active_snap_->overlays.insert(active_snap_->overlays.end(),
                                        spacing_snaps[axis]->overlays.begin(),
                                        spacing_snaps[axis]->overlays.end());
        }
        continue;
      }
      if (!choices[axis]) continue;
      if (!active_snap_) {
        active_snap_ = core::SnapResult{};
        active_snap_->target_class = choices[axis]->kind;
      }
      const std::string label(core::snap_class_label(choices[axis]->kind));
      if (axis == 0) {
        world_delta.x += choices[axis]->correction;
        active_snap_->overlays.push_back({core::SnapOverlayPrimitive::Kind::line,
            {choices[axis]->target, world_top_left.y},
            {choices[axis]->target, world_bottom_right.y}, label});
      } else {
        world_delta.y += choices[axis]->correction;
        active_snap_->overlays.push_back({core::SnapOverlayPrimitive::Kind::line,
            {world_top_left.x, choices[axis]->target},
            {world_bottom_right.x, choices[axis]->target}, label});
      }
    }
    // Baselines are moving features, not just stationary snap targets. Query
    // their gesture-start positions so repeated samples never accumulate drift.
    if (snap_preferences_.text_baselines) {
      std::optional<core::SnapResult> baseline_snap;
      core::SnapQuery query;
      query.enabled_classes = core::enabled_snap_classes(snap_preferences_);
      query.grid_size = snap_preferences_.grid_size;
      query.world_to_view_scale = projection.scale;
      query.toolkit_scale = devicePixelRatioF();
      query.excluded_sources = selected_roots;
      for (const auto& item : editor_.frame.scene().items)
        if (selected_branch(item.owner)) query.excluded_sources.push_back(item.owner);
      for (const auto& baseline : move_start_baselines_world_) {
        query.moving_world = {baseline.x + world_delta.x, baseline.y + world_delta.y};
        const auto candidate = perspective_snap(query);
        if (candidate && (!baseline_snap || candidate->distance_view_pixels <
                            baseline_snap->distance_view_pixels))
          baseline_snap = candidate;
      }
      if (baseline_snap) {
        world_delta.x += baseline_snap->snapped_world.x - baseline_snap->input_world.x;
        world_delta.y += baseline_snap->snapped_world.y - baseline_snap->input_world.y;
        active_snap_ = baseline_snap;
      }
    }
    const double alignment_distance = std::hypot(
        world_delta.x - unsnapped_delta.x, world_delta.y - unsnapped_delta.y) *
        projection.scale;
    if (positional_snap && (!active_snap_ ||
        positional_snap->target_class == core::SnapClass::layout_guide_intersection ||
        positional_snap->distance_view_pixels <= alignment_distance + 1.0e-9)) {
      world_delta = {
          unsnapped_delta.x + positional_snap->snapped_world.x - positional_snap->input_world.x,
          unsnapped_delta.y + positional_snap->snapped_world.y - positional_snap->input_world.y};
      active_snap_ = positional_snap;
    } else if (active_snap_) {
      active_snap_->snapped_world = {
          move_start_pointer_world_.x + world_delta.x,
          move_start_pointer_world_.y + world_delta.y};
    }
  }
  if (move_constraint_drag_) {
    const auto dragged = editor_.constraints.drag_position(*move_constraint_drag_, world_delta);
    if (dragged.ok) submit_scene_and_overlays();
    else failed_(QString::fromStdString(dragged.message));
    return;
  }
  const core::Point constrained_pointer{move_start_pointer_world_.x + world_delta.x,
                                        move_start_pointer_world_.y + world_delta.y};
  const auto source_pointer = move_start_plane_inverse_ ? move_start_plane_inverse_->map(constrained_pointer) : std::optional{constrained_pointer};
  const auto local = move_start_parent_inverse_ && source_pointer
      ? std::optional<core::Point>{core::transform_point(
            *move_start_parent_inverse_, *source_pointer)}
      : std::nullopt;
  if (!local) {
    failed_(QStringLiteral("Owning artboard transform cannot be inverted"));
    return;
  }
  const core::Point destination{local->x + move_offset_.x,
                                local->y + move_offset_.y};
  const auto* transform = editor_.session.document().transform_of(*editor_.session.selection().primary);
  // A single decomposed transform uses the in-place streaming fast path. Collective
  // and affine moves restore the transaction snapshot to preserve exact deltas.
  const auto result = editor_.session.selection().ordered.size() == 1 && transform && !transform->affine
      ? editor_.properties.stream_properties({
            {std::string(core::kTransformPositionX), destination.x},
            {std::string(core::kTransformPositionY), destination.y}})
      : editor_.properties.stream_move(destination);
  if (result.ok) {
    submit_scene_and_overlays();
  } else if (editor_.session.document().animation_layer_view().record) {
    // A layer that cannot take this move (muted, or a copy outside its root) says why.
    status_changed_(QString::fromStdString(result.message));
  }
}

std::optional<core::Uuid> ProductCanvas::active_nested_edit_target_at(
    QPointF point) const {
  if (!selection_overlay_->overlay_visible() ||
      editor_.session.selection().ordered.size() != 1 || !editor_.session.selection().primary) {
    return std::nullopt;
  }
  const auto selected = *editor_.session.selection().primary;
  if (!editor_.session.document().parent_of(selected)) {
    // Compositions retain their frame even while their timed output is empty.
    // Other populated root parents own their frame, not their children's hits.
    const auto* group = editor_.session.document().find_group(selected);
    const bool composition = group && group->composition;
    const auto* children = editor_.session.document().children_of(selected);
    const bool empty_parent = std::ranges::any_of(
        editor_.frame.scene().manipulation_proxies,
        [&](const auto& proxy) { return proxy.owner == selected && proxy.empty_parent; });
    if ((!composition && !empty_parent && (!children || children->empty())) ||
        !find_selected_geometry(selected))
      return std::nullopt;
  }
  if (editor_.session.document().effective_lock(selected, core::LockScope::selection))
    return std::nullopt;
  const auto& quad = selection_overlay_->selection_quad();
  int winding{};
  for (std::size_t index = 0; index < quad.size(); ++index) {
    const QPointF edge = quad[(index + 1) % quad.size()] - quad[index];
    const QPointF relative = point - quad[index];
    const double cross = edge.x() * relative.y() - edge.y() * relative.x();
    if (std::abs(cross) <= 1.0e-6) continue;
    const int next = cross > 0.0 ? 1 : -1;
    if (winding != 0 && winding != next) return std::nullopt;
    winding = next;
  }
  return winding == 0 ? std::nullopt : editor_.session.selection().primary;
}

void ProductCanvas::finish_pending_path_marquee_click() {
  if (!path_marquee_press_) return;
  const auto press = std::move(*path_marquee_press_);
  path_marquee_press_.reset();
  if (editor_.point_tags.point_tag_editing()) {
    if (press.modifiers == Qt::NoModifier)
      (void)editor_.point_tags.edit_point_tag_members(core::PointMembershipAction::clear);
    submit_scene_and_overlays(); changed_(); return;
  }
  const auto before = editor_.session.selection().ordered;
  if (press.hit) {
    const bool selected_hit = std::ranges::find(before, *press.hit) != before.end();
    const auto gesture = press.modifiers.testFlag(Qt::ShiftModifier)
        ? core::SelectionGesture::add
        : press.modifiers.testFlag(Qt::ControlModifier)
            ? core::SelectionGesture::toggle
            : selected_hit && before.size() > 1
                ? core::SelectionGesture::add : core::SelectionGesture::replace;
    (void)editor_.session.select(*press.hit, gesture);
    const auto* owner = editor_.session.document().owning_artboard(*press.hit);
    if (owner && owner->id != editor_.session.active_artboard_id())
      (void)editor_.artboards.activate_artboard(owner->id);
  } else if (press.modifiers.testFlag(Qt::ControlModifier) && !press.modifiers.testFlag(Qt::ShiftModifier)) {
    // Ctrl-click on empty canvas drops the point selection and keeps the object selected.
    (void)editor_.paths.select_path_component(std::nullopt);
    selected_path_component_.reset();
    editor_.splat_points.clear_selection();
  } else if (!press.modifiers.testFlag(Qt::ShiftModifier) &&
             !press.modifiers.testFlag(Qt::ControlModifier)) {
    if (press.artboard_hit) (void)editor_.artboards.activate_artboard(*press.artboard_hit);
    (void)editor_.session.clear_selection();
    selected_path_component_.reset();
    editor_.splat_points.clear_selection();
    if (press.artboard_hit) artboard_selected_();
  }
  submit_scene_and_overlays();
  if (editor_.session.selection().ordered != before) changed_();
}

void ProductCanvas::finish_marquee(QPointF end) {
  marquee_active_ = false;
  const auto projection = current_projection();
  if (path_marquee_press_ && editor_.session.selection().primary) {
    const auto press = std::move(*path_marquee_press_);
    path_marquee_press_.reset();
    const auto* path = corner_tool_active_ ? corner_edit_path()
                                           : editor_.session.displayed_document().find_path(
                                                 *editor_.session.selection().primary);
    const auto world = path ? editor_.session.displayed_document().world_matrix(path->id)
                            : std::optional<core::AffineTransform>{};
    if (path && world) {
      const double left = std::min(marquee_start_.x(), end.x());
      const double right = std::max(marquee_start_.x(), end.x());
      const double top = std::min(marquee_start_.y(), end.y());
      const double bottom = std::max(marquee_start_.y(), end.y());
      if (editor_.point_tags.point_tag_editing()) {
        std::vector<core::Uuid> anchors;
        for (const auto& contour : path->contours) for (const auto& anchor : contour.anchors) {
          const auto view = projection.world_to_view(core::transform_point(*world, anchor.position));
          if (view.x >= left && view.x <= right && view.y >= top && view.y <= bottom)
            anchors.push_back(anchor.id);
        }
        const auto result = editor_.point_tags.edit_point_tag_members(
            press.modifiers.testFlag(Qt::ControlModifier) ? core::PointMembershipAction::subtract
            : press.modifiers.testFlag(Qt::ShiftModifier) ? core::PointMembershipAction::add
                                                        : core::PointMembershipAction::replace, anchors);
        if (!result.ok) failed_(QString::fromStdString(result.message));
        submit_scene_and_overlays(); changed_(); return;
      }
      const bool toggle = press.modifiers.testFlag(Qt::ControlModifier);
      if (!toggle && !press.modifiers.testFlag(Qt::ShiftModifier)) {
        if (primitive_corner_preview_) primitive_corner_preview_->selected.clear();
        else (void)editor_.paths.select_path_component(std::nullopt);
      }
      std::vector<core::PathComponentRef> inside;
      for (const auto& contour : path->contours) {
        for (const auto& anchor : contour.anchors) {
          const auto view = projection.world_to_view(
              core::transform_point(*world, anchor.position));
          if (view.x < left || view.x > right || view.y < top || view.y > bottom)
            continue;
          inside.push_back({path->id, contour.id, anchor.id, core::PathComponent::anchor});
        }
      }
      // Ctrl adds the enclosed anchors, or removes them when every one is already selected.
      const auto& current = primitive_corner_preview_ ? primitive_corner_preview_->selected
                                                      : editor_.session.selected_path_components();
      const bool subtract = toggle && !inside.empty() && std::ranges::all_of(inside, [&](const auto& component) {
        return std::ranges::find(current, component) != current.end();
      });
      for (const auto& component : inside) {
        if (primitive_corner_preview_) {
          auto& selected = primitive_corner_preview_->selected;
          const auto found = std::ranges::find(selected, component);
          if (subtract) selected.erase(found);
          else if (found == selected.end()) selected.push_back(component);
        } else {
          (void)editor_.paths.select_path_component(component,
              subtract ? core::SelectionGesture::toggle : core::SelectionGesture::add);
        }
      }
      if (primitive_corner_preview_ && !primitive_corner_preview_->selected.empty()) {
        const auto& primary = primitive_corner_preview_->selected.back();
        selected_path_component_ = PathComponentHit{
            primary.contour, primary.anchor, primary.component};
      } else if (!primitive_corner_preview_) {
        if (const auto primary = editor_.session.primary_path_component())
          selected_path_component_ = PathComponentHit{
              primary->contour, primary->anchor, primary->component};
        else selected_path_component_.reset();
      } else selected_path_component_.reset();
    }
    submit_scene(); changed_(); update_overlays();
    return;
  }
  // Test in screen space: in a turned view the marquee is not a world rectangle.
  const core::Rect selection{std::min(marquee_start_.x(), end.x()), std::min(marquee_start_.y(), end.y()),
      std::abs(marquee_start_.x() - end.x()), std::abs(marquee_start_.y() - end.y())};
  const auto on_screen = [&projection](core::Rect world) {
    double left = INFINITY, top = INFINITY, right = -INFINITY, bottom = -INFINITY;
    for (const core::Point corner : {core::Point{world.x, world.y}, core::Point{world.x + world.width, world.y},
             core::Point{world.x + world.width, world.y + world.height}, core::Point{world.x, world.y + world.height}}) {
      const auto view = projection.world_to_view(corner);
      left = std::min(left, view.x); right = std::max(right, view.x);
      top = std::min(top, view.y); bottom = std::max(bottom, view.y);
    }
    return core::Rect{left, top, right - left, bottom - top};
  };
  const bool containment = end.x() >= marquee_start_.x();
  // Aggregate a group's complete visible branch before testing containment.
  std::vector<std::pair<core::Uuid, core::Rect>> candidates;
  std::unordered_map<std::string, std::size_t> candidate_indices;
  const auto include_bounds = [&](const std::optional<core::Uuid>& target, core::Rect bounds) {
    if (!target || editor_.session.document().effective_lock(*target, core::LockScope::selection)) return;
    // Only the part its artboard shows counts; an object entirely outside it is not selectable.
    const auto shown = bounds_shown_on_artboard(*target, bounds);
    if (!shown) return;
    const auto [found, inserted] = candidate_indices.emplace(target->text(), candidates.size());
    if (inserted) candidates.emplace_back(*target, *shown);
    else candidates[found->second].second = core::united(candidates[found->second].second, *shown);
  };
  for (const auto& item : editor_.frame.scene().items) {
    include_bounds(canvas_pick_owner(editor_.evaluation.canvas_selection_owner(item)), item.transformed_bounds);
  }
  // Null rig shapes marquee-select their Null by the shape's bounds.
  for (const auto& [owner, shape] : null_shape_items()) {
    double left = INFINITY, top = INFINITY, right = -INFINITY, bottom = -INFINITY;
    for (const auto& contour : shape.contours)
      for (const auto& point : contour.points) {
        left = std::min(left, point.x); right = std::max(right, point.x);
        top = std::min(top, point.y); bottom = std::max(bottom, point.y);
      }
    if (left <= right) include_bounds(owner, {left, top, right - left, bottom - top});
  }
  const double marker_half = 7.0 / projection.scale;
  for (const auto& marker : empty_parent_markers()) {
    if (marker.pickable) include_bounds(marker.owner,
        {marker.world.x - marker_half, marker.world.y - marker_half, 2 * marker_half, 2 * marker_half});
  }
  const bool toggle = marquee_modifiers_.testFlag(Qt::ControlModifier);
  auto ids = toggle || marquee_modifiers_.testFlag(Qt::ShiftModifier)
      ? marquee_selection_ : std::vector<core::Uuid>{};
  for (const auto& [target, world_bounds] : candidates) {
    const auto bounds = on_screen(world_bounds);
    const bool include = containment
        ? bounds.x >= selection.x && bounds.y >= selection.y &&
            bounds.x + bounds.width <= selection.x + selection.width &&
            bounds.y + bounds.height <= selection.y + selection.height
        : !(bounds.x + bounds.width < selection.x || bounds.y + bounds.height < selection.y ||
            bounds.x > selection.x + selection.width || bounds.y > selection.y + selection.height);
    if (!include) continue;
    const auto found = std::ranges::find(ids, target);
    if (toggle && found != ids.end()) ids.erase(found);
    else if (found == ids.end()) ids.push_back(target);
  }
  marquee_selection_.clear();
  (void)editor_.session.set_selection(std::move(ids));
  submit_scene(); changed_(); update_overlays();
}

void ProductCanvas::show_overlap_menu(QPointF view, QPoint global) {
  QMenu menu(this);
  populate_background_menu(menu, view);
  for (const auto& target : canvas_pick_candidates(view)) {
    auto* action = menu.addAction(QString::fromStdString(
        std::string(editor_.session.document().name_of(target))));
    connect(action, &QAction::triggered, this, [this, target] {
      (void)editor_.session.select(target, core::SelectionGesture::replace);
      changed_(); update_overlays();
    });
  }
  if (!menu.actions().empty()) menu.exec(global);
}

}  // namespace vecto::ui::windows
