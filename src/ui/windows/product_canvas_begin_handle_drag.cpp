#include "vecto/core/constraint_commands.hpp"
#include "product_canvas.hpp"
#include "vecto/core/point_tag_commands.hpp"
#include <unordered_set>
#include "solved_camera_field.hpp"
#include "vecto/core/published_frame.hpp"
#include "vecto/core/hierarchy_commands.hpp"
#include "vecto/core/node_graph_commands.hpp"
#include "vecto/core/path_commands.hpp"
#include "vecto/core/perspective_commands.hpp"
#include "vecto/core/tool_commands.hpp"
#include "vecto/core/graph_field.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/timeline_commands.hpp"
#include "vecto/core/primitive_frame.hpp"

namespace vecto::ui::windows {

bool ProductCanvas::select_components(ComponentSelectionAction action) {
  if (pixel_selection_tool_active() || pixel_move_active()) {
    pixel_selection_command(action == ComponentSelectionAction::all ? "all"
        : action == ComponentSelectionAction::none ? "none" : "invert");
    return true;
  }
  if (!node_tool_active_ && !pen_tool_active_ && !pencil_tool_active_ &&
      !corner_tool_active_ && !editor_.point_tags.point_tag_editing()) return false;
  if (editor_.point_tags.point_tag_editing()) {
    std::vector<core::Uuid> anchors;
    const auto& tag = editor_.point_tags.selected_point_selection_tag();
    if (action == ComponentSelectionAction::all && tag) {
      if (const auto* path = editor_.session.document().find_path(tag->owner))
        for (const auto& contour : path->contours) for (const auto& anchor : contour.anchors)
          anchors.push_back(anchor.id);
    }
    const auto result = editor_.point_tags.edit_point_tag_members(
        action == ComponentSelectionAction::all ? core::PointMembershipAction::replace
        : action == ComponentSelectionAction::none ? core::PointMembershipAction::clear
                                                  : core::PointMembershipAction::invert, anchors);
    if (!result.ok) failed_(QString::fromStdString(result.message));
    submit_scene_and_overlays(); changed_();
    return true;
  }
  const auto* path = corner_tool_active_ ? corner_edit_path()
      : editor_.session.selection().primary
          ? editor_.session.document().find_path(*editor_.session.selection().primary) : nullptr;
  if (!path || editor_.session.selection().ordered.size() != 1) return true;
  std::unordered_set<core::Uuid> selected;
  for (const auto& component : corner_tool_active_ ? corner_selected_components()
                                                 : editor_.session.selected_path_components())
    selected.insert(component.anchor);
  std::vector<core::PathComponentRef> components;
  for (const auto& contour : path->contours) for (const auto& anchor : contour.anchors)
    if (action == ComponentSelectionAction::all ||
        (action == ComponentSelectionAction::invert && !selected.contains(anchor.id)))
      components.push_back({path->id, contour.id, anchor.id, core::PathComponent::anchor});
  if (corner_tool_active_ && primitive_corner_preview_) {
    primitive_corner_preview_->selected = components;
  } else {
    (void)editor_.paths.select_path_component(std::nullopt);
    for (const auto& component : components)
      (void)editor_.paths.select_path_component(component, core::SelectionGesture::add);
  }
  selected_path_component_ = components.empty() ? std::nullopt
      : std::optional<PathComponentHit>{{components.back().contour, components.back().anchor,
                                         core::PathComponent::anchor}};
  submit_scene_and_overlays(); changed_();
  return true;
}

void ProductCanvas::begin_handle_drag(TransformHandle handle, QPointF point) {
  if (begin_transform_box_drag(handle, point)) return;
  if (selection_transform_.begin(handle, point)) return;
  if (const auto refusal = layer_handle_refusal(handle); !refusal.isEmpty()) {
    status_changed_(refusal);
    return;
  }
  handle_last_view_ = point;
  handle_start_distribution_.reset();
  handle_rotation_radians_ = 0;
  handle_rotation_pointer_angle_.reset();
  active_snap_.reset();
  snapping_.rebuild(editor_.session.displayed_document(), editor_.frame.scene());
  if (begin_perspective_handle(handle, point)) return;
  if (begin_graph_node_handle(handle, point)) return;
  const auto graph_field = editor_.node_graphs.graph_viewport_field();
  if (!graph_field && (!editor_.session.selection().primary || editor_.session.selection().ordered.size() != 1)) return;
  auto id = graph_field ? graph_field->target : *editor_.session.selection().primary;
  if (begin_layout_handle(handle, point)) return;
  if (handle <= TransformHandle::rotate && refuse_pinned_transform()) return;
  // A Solved Camera's solved channels are read-only on the canvas as in its fields: a handle that writes one is refused
  // with the fields' explanation. Rotate writes Rotation; resize (off the origin circle) and the pivot write Position.
  // An Alt-rotate copy rotates the new copy.
  if (handle <= TransformHandle::pivot && !(handle == TransformHandle::rotate && handle_modifiers_.testFlag(Qt::AltModifier))) {
    const auto solved = handle == TransformHandle::rotate ? solved_transform_refusal(editor_, {id}, {core::kTransformRotation})
        : handle == TransformHandle::pivot || !origin_circle() ? solved_transform_refusal(editor_, {id}, {core::kTransformPositionX, core::kTransformPositionY})
        : QString();
    if (!solved.isEmpty()) { status_changed_(solved); return; }
  }
  handle_copy_drag_ = false;
  if (handle == TransformHandle::rotate &&
      handle_modifiers_.testFlag(Qt::AltModifier)) {
    const bool linked = handle_modifiers_.testFlag(Qt::ControlModifier);
    const auto copied = editor_.hierarchy.begin_drag_copy(linked);
    if (!copied.ok || !editor_.session.selection().primary) {
      failed_(QString::fromStdString(copied.message));
      return;
    }
    handle_copy_drag_ = true;
    id = *editor_.session.selection().primary;
  }
  if (is_effect_handle(handle)) {
    const auto layout = effect_handle_layout();
    // A graph-driven Corner Pin: a Surface Pin's corners move on the surface; any other is read-only.
    surface_pin_drag_ = is_corner_pin_handle(handle) ? surface_pin_corner_drag(layout) : std::nullopt;
    if (is_corner_pin_handle(handle) && layout.corner_pin_graph && !surface_pin_drag_) {
      status_changed_(QStringLiteral("A node graph drives this Corner Pin: edit its graph to change the corners"));
      return;
    }
    const auto inverse = core::inverse(layout.owner_to_world);
    if (layout.count == 0 || !inverse ||
        !editor_.session.begin_transaction("Effect Canvas Widget Drag").ok) return;
    active_handle_ = handle;
    gesture_updates_.begin_gesture();
    handle_start_view_ = point;
    handle_start_projection_ = current_projection();
    handle_start_world_inverse_ = *inverse;
    const auto start_world = handle_start_projection_.view_to_world({point.x(), point.y()});
    handle_start_pointer_local_ = core::transform_point(*inverse, start_world);
    if (is_corner_pin_handle(handle)) {
      const auto index = static_cast<unsigned>(handle) - static_cast<unsigned>(TransformHandle::corner_pin_0);
      const auto anchor = layout.world_points[index];
      corner_pin_grab_offset_world_ = {start_world.x-anchor.x, start_world.y-anchor.y};
    }
    handle_start_effect_ = layout.effect;
    capture_spectral_light(layout.effect);
    handle_start_effect_bounds_ = layout.source_bounds;
    handle_start_effect_selection_ = layout.selection;
    effect_handle_angle_delta_ = 0;
    const auto anchor = core::transform_point(*inverse,layout.world_anchor);
    effect_handle_pointer_angle_ = std::atan2(handle_start_pointer_local_.y-anchor.y,
                                             handle_start_pointer_local_.x-anchor.x);
    return;
  }
  handle_start_effect_.reset();
  handle_start_effect_selection_.reset();
  if (begin_extrude_handle_drag(handle, point)) return;
  if (begin_mask_feather_drag(handle, point)) return;
  if (begin_maze_handle_drag(handle, point)) return;
  std::optional<core::FrameDocument> keyed_frame;
  if (!graph_field) keyed_frame.emplace(core::sampled_document_at_frame(
      editor_.session.document(), editor_.timeline.current_frame(),
      editor_.session.document().mutation_revision() + 1, {}));
  const core::Document& sampled = graph_field ? *graph_field->document : **keyed_frame;
  const bool field_handle = (handle >= TransformHandle::field_position &&
      handle <= TransformHandle::field_radius) || handle == TransformHandle::field_size || handle == TransformHandle::field_depth;
  if (field_handle) {
    if (graph_field && !graph_field_handle_editable(handle)) return;
    const auto* field = sampled.find_field(id);
    const auto world = field ? sampled.world_matrix(id)
                             : std::optional<core::AffineTransform>{};
    const auto inverse = world ? core::inverse(*world) : std::nullopt;
    const auto start_world = current_projection().view_to_world({point.x(), point.y()});
    const auto input = core::transform_input_world_matrix(sampled, id);
    handle_parent_inverse_ = input ? core::inverse(*input) : std::nullopt;
    const auto start_parent = handle_parent_inverse_
        ? std::optional{core::transform_point(*handle_parent_inverse_, start_world)} : std::nullopt;
    if (!field || !world || !inverse || !start_parent ||
        (!graph_field && editor_.session.document().effective_lock(id, core::LockScope::transform)) ||
        !editor_.session.begin_transaction("Field Canvas Widget Drag").ok) return;
    active_handle_ = handle;
    gesture_updates_.begin_gesture();
    handle_start_view_ = point;
    handle_start_projection_ = current_projection();
    handle_start_world_inverse_ = *inverse;
    handle_start_pointer_local_ = core::transform_point(*inverse, start_world);
    handle_start_pointer_parent_ = *start_parent;
    handle_start_field_ = *field;
    handle_start_field_world_ = *world;
    return;
  }
  handle_start_field_.reset();
  const auto primitive_index = static_cast<unsigned>(handle) -
      static_cast<unsigned>(TransformHandle::primitive_parameter_0);
  if (primitive_index < 7) {
    const auto* primitive = sampled.find_primitive(id);
    const auto* cloner = point_distribution_intent(sampled,id);
    const auto world = primitive || cloner
        ? sampled.world_matrix(id) : std::optional<core::AffineTransform>{};
    const auto inverse = world ? core::inverse(*world) : std::nullopt;
    const auto layout = primitive ? primitive_handle_layout(*primitive) : PrimitiveHandleLayout{};
    if (!inverse || (!primitive && !cloner) ||
        editor_.session.document().effective_lock(id,core::LockScope::transform) ||
        (primitive && primitive_index >= layout.count) ||
        (cloner && primitive_index >= point_distribution_handles(*cloner).count) ||
        !editor_.session.begin_transaction(cloner ? "Point Distribution Parameter Drag"
            : "Primitive Parameter Drag").ok) return;
    active_handle_ = handle;
    gesture_updates_.begin_gesture();
    handle_start_view_ = point;
    handle_start_projection_ = current_projection();
    handle_start_world_inverse_ = *inverse;
    if (primitive)
      handle_start_pointer_local_ = layout.local_points[primitive_index];
    else handle_start_pointer_local_ = core::transform_point(*inverse,
        handle_start_projection_.view_to_world({point.x(),point.y()}));
    handle_start_primitive_ = primitive ? std::optional<core::PrimitiveIntent>{*primitive}
                                        : std::nullopt;
    handle_start_distribution_ = cloner ? std::optional<core::PointGenerationIntent>{*cloner}
                                        : std::nullopt;
    return;
  }
  handle_start_primitive_.reset();
  handle_start_generate_.reset();
  handle_start_deformer_.reset();
  if (handle == TransformHandle::bend_strength ||
      handle == TransformHandle::deformer_secondary ||
      handle == TransformHandle::deformer_tertiary ||
      handle == TransformHandle::deformer_quaternary) {
    const auto* deformer = sampled.find_bend(id);
    const auto world = deformer ? sampled.world_matrix(id)
                                : std::optional<core::AffineTransform>{};
    const auto world_inverse = world ? core::inverse(*world) : std::nullopt;
    // A graph-driven Envelope: a Surface Pin's corners move on the surface; any other is read-only.
    if (!deformer || !world_inverse || !begin_envelope_graph_drag(*deformer) ||
        !editor_.session.begin_transaction("Deformer Parameter Drag").ok) return;
    active_handle_ = handle;
    gesture_updates_.begin_gesture();
    handle_start_view_ = point;
    handle_start_projection_ = current_projection();
    handle_start_world_inverse_ = *world_inverse;
    const auto start_world = handle_start_projection_.view_to_world({point.x(), point.y()});
    handle_start_pointer_local_ = core::transform_point(*world_inverse, start_world);
    handle_start_deformer_ = *deformer;
    active_deformer_handle_part_ = -1;
    if (deformer->kind == core::DeformerKind::grid_warp) {
      if (!deformer->grid_knots.empty())
        active_deformer_handle_index_ = std::min(
            active_deformer_handle_index_, deformer->grid_knots.size() - 1);
      const auto layout = deformer_handle_layout();
      double closest = std::numeric_limits<double>::infinity();
      std::size_t closest_index{};
      for (std::size_t index = 0; index < layout.count; ++index) {
        const double distance = std::hypot(layout.points[index].x() - point.x(),
                                           layout.points[index].y() - point.y());
        if (distance < closest) { closest = distance; closest_index = index; }
      }
      if (closest_index < deformer->grid_knots.size())
        active_deformer_handle_index_ = closest_index;
      else
        active_deformer_handle_part_ = static_cast<int>(
            closest_index - deformer->grid_knots.size());
    } else {
      active_deformer_handle_index_ = 0;
    }
    return;
  }

  const auto* transform = sampled.transform_of(id);
  // A Mask, image, video or Paint Layer has no native shape and a Background's size is
  // its artboard's: their box always scales the transform.
  const auto* background = sampled.find_primitive(id);
  handle_resize_mode_ = sampled.masks.find(id) || sampled.raster.find_image(id) || sampled.raster.find_paint_layer(id) ||
          (background && core::artboard_frame_primitive(background->kind))
      ? core::CanvasResizeMode::transform : editor_.tools.canvas_resize_mode();
  handle_resize_path_ = sampled.find_path(id) != nullptr;
  const bool resizing = handle != TransformHandle::rotate && handle != TransformHandle::pivot;
  if (resizing && handle_resize_mode_ == core::CanvasResizeMode::shape) {
    if (const auto warning = shape_resize_warning(sampled); !warning.isEmpty()) {
      scale_notice_->warn_shape_resize(warning);
      return;
    }
  }
  const char* transaction_name = handle == TransformHandle::rotate
      ? "Rotate Selection" : handle == TransformHandle::pivot
          ? "Move Pivot" : "Resize Selection";
  if (!transform) {
    if (handle_copy_drag_) (void)editor_.session.cancel_transaction();
    handle_copy_drag_ = false;
    return;
  }
  if (!handle_copy_drag_ && !editor_.session.begin_transaction(transaction_name).ok)
    return;
  if (!handle_copy_drag_) editor_.tools.hold_children_for_gesture();
  const auto input = core::transform_input_world_matrix(sampled, id);
  handle_parent_inverse_ = input ? core::inverse(*input) : std::nullopt;
  if (!handle_parent_inverse_) {
    (void)editor_.session.cancel_transaction();
    handle_copy_drag_ = false;
    return;
  }
  active_handle_ = handle;
  gesture_updates_.begin_gesture();
  handle_start_view_ = point;
  handle_start_transform_ = *transform;
  handle_start_scale_ = transform->scale;
  handle_start_rotation_ = transform->rotation;
  rotate_constraint_drag_ = handle == TransformHandle::rotate && !handle_copy_drag_ &&
          editor_.session.selection().ordered.size() == 1
      ? editor_.constraints.rotation_drag(id) : std::nullopt;
  // The origin circle scales; a fully scale-constrained object scales its tag offset.
  scale_constraint_drag_ = origin_circle() && !handle_copy_drag_ && editor_.session.selection().ordered.size() == 1
      ? editor_.constraints.scale_drag(id) : std::nullopt;
  handle_plane_forward_.reset(); handle_plane_inverse_.reset();
  if (const auto plane = core::perspective_ancestor(sampled, id, core::PerspectiveRole::plane)) {
    const auto mapping = core::perspective_plane_mapping(sampled, *plane);
    if (!mapping || !editor_.perspective.perspective_plane_available(*plane)) {
      active_handle_.reset(); (void)editor_.session.cancel_transaction(); return;
    }
    handle_plane_forward_ = mapping->source_world_to_world;
    handle_plane_inverse_ = mapping->world_to_source_world;
  }
  if (origin_circle()) {
    const auto world = sampled.world_matrix(id);
    if (!world || !handle_parent_inverse_) {
      active_handle_.reset();
      (void)editor_.session.cancel_transaction();
      return;
    }
    handle_start_projection_ = current_projection();
    handle_pivot_world_ = core::transform_point(*world, transform->origin);
    handle_pivot_parent_ = core::transform_point(*handle_parent_inverse_, handle_pivot_world_);
    auto pointer = handle_start_projection_.view_to_world({point.x(), point.y()});
    if (handle_plane_inverse_) {
      const auto source = handle_plane_inverse_->map(pointer);
      if (!source) { active_handle_.reset(); (void)editor_.session.cancel_transaction(); return; }
      pointer = *source;
    }
    handle_start_pointer_parent_ = core::transform_point(*handle_parent_inverse_, pointer);
    return;
  }
  if (const auto* primitive = sampled.find_primitive(id))
    handle_start_primitive_ = *primitive;
  if (const auto* text = sampled.find_text(id);
      text && text->layout_mode == core::TextLayoutMode::area) {
    handle_start_area_text_size_ = core::Point{text->frame_width, text->frame_height};
  } else {
    handle_start_area_text_size_.reset();
  }

  const auto geometry = find_selected_geometry();
  const auto* bend = sampled.find_bend(id);
  const auto* field = sampled.find_field(id);
  if (!geometry && !bend && !field) {
    active_handle_.reset();
    (void)editor_.session.cancel_transaction();
    return;
  }
  core::AffineTransform handle_world = geometry ? geometry->world_matrix
                                                : core::AffineTransform{};
  core::Rect handle_bounds = geometry ? geometry->local_bounds : core::Rect{};
  if (bend) {
    const auto bend_world = sampled.world_matrix(id);
    if (!bend_world) {
      active_handle_.reset();
      (void)editor_.session.cancel_transaction();
      return;
    }
    handle_world = *bend_world;
    handle_bounds = {0.0, 0.0, bend->width, bend->height};
  } else if (field) {
    const auto field_world = sampled.world_matrix(id);
    if (!field_world) {
      active_handle_.reset();
      (void)editor_.session.cancel_transaction();
      return;
    }
    handle_world = *field_world;
    handle_bounds = field_handle_layout().local_bounds;
  }
  const auto world_inverse = core::inverse(handle_world);
  if (!world_inverse) {
    active_handle_.reset();
    (void)editor_.session.cancel_transaction();
    return;
  }
  handle_start_world_inverse_ = *world_inverse;
  handle_start_projection_ = current_projection();
  auto start_world = handle_start_projection_.view_to_world(
      {handle_start_view_.x(), handle_start_view_.y()});
  if (handle_plane_inverse_) {
    const auto source = handle_plane_inverse_->map(start_world);
    if (!source) { active_handle_.reset(); (void)editor_.session.cancel_transaction(); return; }
    start_world = *source;
  }
  handle_start_pointer_local_ = core::transform_point(*world_inverse, start_world);
  handle_start_bounds_ = handle_bounds;
  handle_start_world_bounds_ = core::transformed_bounds(handle_bounds, handle_world);
  handle_start_local_size_ = {handle_bounds.width, handle_bounds.height};

  const double center_x = handle_bounds.x + handle_bounds.width * 0.5;
  const double center_y = handle_bounds.y + handle_bounds.height * 0.5;
  const bool west = handle == TransformHandle::north_west ||
      handle == TransformHandle::west || handle == TransformHandle::south_west;
  const bool east = handle == TransformHandle::north_east ||
      handle == TransformHandle::east || handle == TransformHandle::south_east;
  const bool north = handle == TransformHandle::north_west ||
      handle == TransformHandle::north || handle == TransformHandle::north_east;
  const bool south = handle == TransformHandle::south_west ||
      handle == TransformHandle::south || handle == TransformHandle::south_east;
  const core::Point center_local{center_x, center_y};
  const core::Point opposite_local{
      west ? handle_bounds.x + handle_bounds.width : east ? handle_bounds.x : center_x,
      north ? handle_bounds.y + handle_bounds.height : south ? handle_bounds.y : center_y};
  // Anchors and pointer samples share the ordinary local-channel input space.
  handle_center_parent_ = core::transform_point(*handle_parent_inverse_,
      core::transform_point(handle_world, center_local));
  handle_opposite_parent_ = core::transform_point(*handle_parent_inverse_,
      core::transform_point(handle_world, opposite_local));
  handle_pivot_local_ = transform->origin;
  handle_pivot_world_ = core::transform_point(handle_world, transform->origin);
  handle_pivot_parent_ = core::transform_point(*handle_parent_inverse_, handle_pivot_world_);
  handle_start_pointer_parent_ = core::transform_point(*handle_parent_inverse_, start_world);
}

void ProductCanvas::configure_command_search_preview_timer() {
  command_search_preview_timer_.setTimerType(Qt::PreciseTimer);
  command_search_preview_timer_.setInterval(42);
  connect(&command_search_preview_timer_, &QTimer::timeout, this, [this] {
    if (!command_search_preview_) {
      command_search_preview_timer_.stop();
      return;
    }
    command_search_preview_phase_ = std::fmod(
        command_search_preview_phase_ + 1.5F, 10.0F);
    submit_scene();
  });
}

void ProductCanvas::set_command_search_preview(std::optional<core::Uuid> id) {
  if (!id) {
    if (!command_search_preview_) return;
    command_search_preview_.reset();
    command_search_preview_timer_.stop();
    command_search_preview_phase_ = 0.0F;
    submit_scene();
    return;
  }

  CommandSearchPreview preview;
  preview.owner = *id;
  if (const auto artboard = std::ranges::find(
          editor_.frame.scene().artboards, *id,
          &core::EvaluatedArtboard::id);
      artboard != editor_.frame.scene().artboards.end()) {
    preview.has_bounds = true;
    preview.world_quad = artboard->world_quad;
    preview.world_pivot = {
        artboard->world_bounds.x + artboard->world_bounds.width * 0.5,
        artboard->world_bounds.y + artboard->world_bounds.height * 0.5};
  } else {
    const auto belongs_to_preview = [this, id = *id](core::Uuid candidate) {
      if (candidate == id) return true;
      auto parent = editor_.session.document().parent_of(candidate);
      while (parent) {
        if (*parent == id) return true;
        parent = editor_.session.document().parent_of(*parent);
      }
      return false;
    };
    core::Rect bounds{};
    bool has_bounds{};
    const auto include = [&](core::Rect candidate) {
      if (candidate.empty()) return;
      bounds = has_bounds ? core::united(bounds, candidate) : candidate;
      has_bounds = true;
    };
    for (const auto& item : editor_.frame.scene().items) {
      if (!item.paint_visible) continue;
      const bool belongs = belongs_to_preview(item.owner) ||
          (!item.source.text().empty() && belongs_to_preview(item.source)) ||
          std::ranges::any_of(item.modifiers, [&](const core::Uuid& modifier) {
            return modifier == *id;
          });
      if (belongs) include(item.visual_bounds);
    }
    if (!has_bounds) {
      for (const auto& proxy : editor_.frame.scene().manipulation_proxies)
        if (belongs_to_preview(proxy.owner))
          include(core::transformed_bounds(proxy.local_bounds, proxy.world_matrix));
    }
    if (const auto world = editor_.session.document().world_matrix(*id))
      preview.world_pivot = core::transform_point(*world, {});
    else if (has_bounds)
      preview.world_pivot = {bounds.x + bounds.width * 0.5,
                             bounds.y + bounds.height * 0.5};
    if (has_bounds) {
      preview.has_bounds = true;
      preview.world_quad = {{{bounds.x, bounds.y},
                             {bounds.x + bounds.width, bounds.y},
                             {bounds.x + bounds.width, bounds.y + bounds.height},
                             {bounds.x, bounds.y + bounds.height}}};
    }
  }

  command_search_preview_ = preview;
  command_search_preview_phase_ = 0.0F;
  bool animation_within_budget = editor_.frame.scene().items.size() <= 1500;
  if (preview.has_bounds && animation_within_budget) {
    const auto projection = current_projection();
    double left = std::numeric_limits<double>::max();
    double right = std::numeric_limits<double>::lowest();
    double top = std::numeric_limits<double>::max();
    double bottom = std::numeric_limits<double>::lowest();
    for (const auto point : preview.world_quad) {
      const auto view = projection.world_to_view(point);
      left = std::min(left, view.x); right = std::max(right, view.x);
      top = std::min(top, view.y); bottom = std::max(bottom, view.y);
    }
    const double preview_area = std::max(0.0, right - left) *
                                std::max(0.0, bottom - top);
    const double viewport_area = static_cast<double>(width()) * height();
    animation_within_budget = viewport_area <= 0.0 ||
                              preview_area <= viewport_area * 0.45;
  }
  if (animation_within_budget &&
      QApplication::isEffectEnabled(Qt::UI_AnimateTooltip))
    command_search_preview_timer_.start();
  else
    command_search_preview_timer_.stop();
  submit_scene();
}

void ProductCanvas::sync_primitive_corner_preview() {
  if (!corner_tool_active_ || editor_.session.selection().ordered.size() != 1 ||
      !editor_.session.selection().primary) {
    primitive_corner_preview_.reset();
    return;
  }
  const core::Uuid owner = *editor_.session.selection().primary;
  if (editor_.session.document().find_path(owner)) {
    primitive_corner_preview_.reset();
    return;
  }
  if (primitive_corner_preview_ && primitive_corner_preview_->path.id == owner)
    return;
  core::PathIntent path;
  if (const auto* primitive = editor_.session.document().find_primitive(owner)) {
    path = core::editable_path_from_canonical(
        core::make_primitive_path(core::artboard_sized_primitive(editor_.session.document(), *primitive)), primitive->id,
        primitive->name + " Curve", primitive->transform, primitive->parent,
        primitive->children);
  } else {
    primitive_corner_preview_.reset();
    return;
  }
  primitive_corner_preview_ = PrimitiveCornerPreview{std::move(path), {}};
}

const core::PathIntent* ProductCanvas::corner_edit_path() const {
  if (!editor_.session.selection().primary) return nullptr;
  if (const auto* path = editor_.session.displayed_document().find_path(*editor_.session.selection().primary))
    return path;
  return primitive_corner_preview_ &&
          primitive_corner_preview_->path.id == *editor_.session.selection().primary
      ? &primitive_corner_preview_->path : nullptr;
}

const std::vector<core::PathComponentRef>& ProductCanvas::corner_selected_components() const {
  return primitive_corner_preview_ ? primitive_corner_preview_->selected
                                   : editor_.session.selected_path_components();
}

bool ProductCanvas::convert_corner_preview_to_path() {
  if (!primitive_corner_preview_) return true;
  std::vector<core::PathAnchorOrdinal> selected;
  for (const auto& component : primitive_corner_preview_->selected) {
    for (std::size_t contour = 0;
         contour < primitive_corner_preview_->path.contours.size(); ++contour) {
      const auto& anchors = primitive_corner_preview_->path.contours[contour].anchors;
      const auto anchor = std::ranges::find(anchors, component.anchor,
                                            &core::PathAnchorIntent::id);
      if (anchor != anchors.end())
        selected.push_back({contour, static_cast<std::size_t>(anchor - anchors.begin())});
    }
  }
  const auto result = editor_.paths.convert_primary_primitive_for_corner_edit(selected);
  if (!result.ok) {
    failed_(QString::fromStdString(result.message));
    return false;
  }
  primitive_corner_preview_backup_ = std::move(primitive_corner_preview_);
  primitive_corner_preview_.reset();
  if (const auto primary = editor_.session.primary_path_component())
    selected_path_component_ = PathComponentHit{
        primary->contour, primary->anchor, primary->component};
  return true;
}

bool ProductCanvas::begin_corner_radius_drag(QPointF view) {
  if (!corner_tool_active_ || !editor_.session.selection().primary) return false;
  const auto hit = hit_path_component(view);
  if (!hit || hit->component != core::PathComponent::anchor) return false;
  const core::Uuid owner = *editor_.session.selection().primary;
  const core::PathComponentRef clicked{
      owner, hit->contour, hit->anchor, core::PathComponent::anchor};
  const auto& selected = corner_selected_components();
  const bool already_selected = std::ranges::find(selected, clicked) != selected.end();
  if (!already_selected) {
    if (primitive_corner_preview_)
      primitive_corner_preview_->selected = {clicked};
    else
      (void)editor_.paths.select_path_component(clicked, core::SelectionGesture::replace);
  }
  selected_path_component_ = *hit;

  const auto* path = corner_edit_path();
  std::vector<core::Uuid> selected_anchors;
  for (const auto& component : corner_selected_components())
    if (component.component == core::PathComponent::anchor)
      selected_anchors.push_back(component.anchor);
  const auto selection = path ? core::analyze_live_corners(
      *path, selected_anchors, corner_shared_limit_enabled_) : std::nullopt;
  const auto world = editor_.session.displayed_document().world_matrix(owner);
  const auto inverse = world ? core::inverse(*world) : std::nullopt;
  if (!selection || !path || !inverse) {
    submit_scene_and_overlays(); changed_();
    return true;
  }
  const auto contour = std::ranges::find(path->contours, hit->contour,
                                         &core::PathContourIntent::id);
  if (contour == path->contours.end()) return true;
  const auto anchor = std::ranges::find(contour->anchors, hit->anchor,
                                        &core::PathAnchorIntent::id);
  if (anchor == contour->anchors.end()) return true;
  const std::size_t index = static_cast<std::size_t>(anchor - contour->anchors.begin());
  const std::size_t count = contour->anchors.size();
  if (count < 2 || (!contour->closed && (index == 0 || index + 1 == count)))
    return true;
  const auto normalized = [](core::Point value) -> std::optional<core::Point> {
    const double magnitude = std::hypot(value.x, value.y);
    return magnitude > 1.0e-12
        ? std::optional<core::Point>{{value.x / magnitude, value.y / magnitude}}
        : std::nullopt;
  };
  const auto& previous = contour->anchors[(index + count - 1) % count];
  const auto& next = contour->anchors[(index + 1) % count];
  const auto toward_previous = normalized(anchor->incoming.value_or(core::Point{
      previous.position.x - anchor->position.x,
      previous.position.y - anchor->position.y}));
  const auto toward_next = normalized(anchor->outgoing.value_or(core::Point{
      next.position.x - anchor->position.x,
      next.position.y - anchor->position.y}));
  if (!toward_previous || !toward_next) return true;
  const core::Point direction{toward_previous->x + toward_next->x,
                              toward_previous->y + toward_next->y};
  if (std::hypot(direction.x, direction.y) <= 1.0e-12) return true;
  if (!editor_.session.begin_transaction("Set Live Path Corners").ok) return true;
  snapping_.rebuild(editor_.session.displayed_document(), editor_.frame.scene());
  active_snap_.reset();
  corner_radius_drag_ = CornerRadiusDrag{
      owner, selection->anchors, view, *inverse, direction,
      anchor->corner_radius.value_or(0.0),
      std::max(anchor->corner_radius.value_or(0.0), selection->maximum_radius),
      corner_shared_limit_enabled_, primitive_corner_preview_.has_value(), false};
  grabMouse();
  submit_scene_and_overlays(); changed_();
  return true;
}

core::ActionResult ProductCanvas::set_point_keys() {
  const bool convert = corner_tool_active_ && primitive_corner_preview_.has_value();
  if (convert) {
    const auto started = editor_.session.begin_transaction("Key Path Corners");
    if (!started.ok) return started;
    if (!convert_corner_preview_to_path()) {
      (void)editor_.session.cancel_transaction();
      return {false, "Select eligible corners before setting keys"};
    }
  }
  const auto addresses = editor_.paths.path_point_animation_addresses(corner_tool_active_);
  const auto result = addresses.empty() ? core::ActionResult{false, "Select eligible points before setting keys"}
      : editor_.timeline.component_animation_command(addresses, core::ComponentKeyCommand::set);
  if (convert) {
    if (result.ok) {
      (void)editor_.session.commit_transaction();
      primitive_corner_preview_backup_.reset();
    } else {
      (void)editor_.session.cancel_transaction();
      primitive_corner_preview_ = std::move(primitive_corner_preview_backup_);
    }
  }
  return result;
}

void ProductCanvas::update_corner_radius_drag(QPointF view) {
  if (!corner_radius_drag_) return;
  auto& gesture = *corner_radius_drag_;
  const QPointF screen = view - gesture.press_view;
  const double distance = std::hypot(screen.x(), screen.y());
  constexpr double threshold = 3.0;
  if (!gesture.changed && distance < threshold) return;
  const auto projection = current_projection();
  const auto snapped = snap_handle_world(
      projection.view_to_world({view.x(), view.y()}),
      QGuiApplication::keyboardModifiers());
  const auto start = projection.view_to_world(
      {gesture.press_view.x(), gesture.press_view.y()});
  const auto local_start = unmap_parameter_point_from_world(gesture.owner, start);
  const auto local_end = unmap_parameter_point_from_world(gesture.owner, snapped);
  if (!local_start || !local_end) return;
  const double local_x = local_end->x - local_start->x;
  const double local_y = local_end->y - local_start->y;
  const double direction_length = std::hypot(gesture.direction.x,
                                              gesture.direction.y);
  const double signed_distance = direction_length > 0.0
      ? (local_x * gesture.direction.x + local_y * gesture.direction.y) /
            direction_length
      : 0.0;
  const double radius = std::clamp(gesture.start_radius + signed_distance,
                                   0.0, gesture.maximum_radius);
  if (gesture.converts_primitive) {
    if (radius <= 1.0e-12) return;
    if (!convert_corner_preview_to_path()) return;
    gesture.converts_primitive = false;
  }
  const auto result = editor_.paths.stream_live_corner_radius(radius,
                                                        gesture.shared_limit);
  if (!result.ok) failed_(QString::fromStdString(result.message));
  else {
    gesture.changed = true;
    notify_value_preview();
  }
}

void ProductCanvas::finish_corner_radius_drag(QPointF view) {
  update_corner_radius_drag(view);
  const bool changed = corner_radius_drag_ && corner_radius_drag_->changed;
  active_snap_.reset();
  corner_radius_drag_.reset();
  if (editor_.session.transaction_active()) {
    if (changed) {
      (void)editor_.session.commit_transaction();
      primitive_corner_preview_backup_.reset();
    } else {
      (void)editor_.session.cancel_transaction();
      primitive_corner_preview_ = std::move(primitive_corner_preview_backup_);
    }
  }
  submit_scene_and_overlays(); changed_();
}

void ProductCanvas::cancel_corner_radius_drag() {
  active_snap_.reset();
  corner_radius_drag_.reset();
  if (editor_.session.transaction_active()) (void)editor_.session.cancel_transaction();
  primitive_corner_preview_ = std::move(primitive_corner_preview_backup_);
  submit_scene_and_overlays(); changed_();
}

}  // namespace vecto::ui::windows
