#include "product_canvas.hpp"
#include "product_canvas_path_tracer.hpp"
#include "menu_button.hpp"
#include "vecto/core/gpu_memory_pressure.hpp"
#include "timeline_playback_cache.hpp"
#include "fx_bake_jobs.hpp"
#include "vecto/core/published_frame.hpp"
#include "vecto/core/perspective_commands.hpp"
#include "vecto/core/property_commands.hpp"
#include "vecto/core/tool_commands.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/timeline_commands.hpp"
#include "../../renderer/canvas_view_presentation.hpp"
#include "../../renderer/gpu_shader_cache.hpp"
#include "../tablet_input.hpp"
#ifdef VECTO_GLTF_CANVAS
#include "playback_layer_fill.hpp"
#endif

namespace vecto::ui::windows {

core::Point ProductCanvas::snap_pencil_on_plane(core::Point screen) {
  if (!editor_.perspective.drawing_plane() || !snap_preferences_.enabled ||
      QApplication::keyboardModifiers().testFlag(Qt::AltModifier)) return screen;
  core::SnapQuery query;
  query.moving_world = core::transform_point(pencil_view_to_world_, screen);
  query.world_to_view_scale = current_projection().scale;
  query.toolkit_scale = devicePixelRatioF();
  query.grid_size = snap_preferences_.grid_size;
  query.enabled_classes = core::enabled_snap_classes(snap_preferences_);
  if (pencil_sculpt_ && editor_.session.selection().primary) query.excluded_sources = {*editor_.session.selection().primary};
  active_snap_ = perspective_snap(query);
  const auto screen_from_world = core::inverse(pencil_view_to_world_);
  return active_snap_ && screen_from_world ? core::transform_point(*screen_from_world, active_snap_->snapped_world) : screen;
}

std::optional<core::SnapResult> ProductCanvas::perspective_snap(core::SnapQuery query) const {
  auto plane = editor_.perspective.drawing_plane();
  for (const auto& id : query.excluded_sources)
    if (const auto owner = core::perspective_ancestor(editor_.session.displayed_document(), id, core::PerspectiveRole::plane)) {
      plane = owner;
      break;
    }
  if (plane) {
    if (!editor_.perspective.perspective_plane_available(*plane)) return std::nullopt;
    const auto mapping = core::perspective_plane_mapping(editor_.session.displayed_document(), *plane);
    if (!mapping) return std::nullopt;
    query.plane_to_world = mapping->plane_to_world;
    query.plane = *plane;
    query.grid_size = editor_.perspective.perspective_grid_size();
  }
  return snapping_.snap(query);
}

std::optional<core::Uuid> ProductCanvas::perspective_handle_owner() const {
  if (!editor_.perspective.perspective_guides_visible() || node_tool_active_ || corner_tool_active_ ||
      pen_tool_active_ || pencil_tool_active_ || gradient_tool_active_ || stroke_width_tool_active_ ||
      shape_builder_tool_active_ || text_tool_active_ || artistic_text_tool_active_ ||
      blend_tool_active_ || point_cloud_tool_active_ || paint_field_tool_active_ || primitive_tool_kind_) return {};
  const auto& doc = editor_.session.displayed_document();
  if (const auto selected = editor_.session.selection().primary) {
    const auto owner = core::perspective_property_owner(doc, *selected, "perspective.position.x");
    const auto* group = doc.find_group(owner);
    if (editor_.session.selection().ordered.size() == 1 && group && group->perspective &&
        editor_.tools.widget_mode() == core::CanvasWidgetMode::parameter_widgets) return owner;
    if (const auto grid = core::perspective_ancestor(doc, *selected, core::PerspectiveRole::grid)) return grid;
  }
  const auto plane = editor_.perspective.drawing_plane();
  return plane ? core::perspective_ancestor(doc, *plane, core::PerspectiveRole::grid) : std::nullopt;
}

bool ProductCanvas::select_perspective_handle_owner() {
  const auto owner = perspective_handle_owner();
  if (!owner) return false;
  if (editor_.session.selection().ordered.size() == 1 && editor_.session.selection().primary &&
      core::perspective_property_owner(editor_.session.displayed_document(), *editor_.session.selection().primary,
          "perspective.position.x") == *owner) return true;
  const auto mode = editor_.tools.widget_mode();
  const auto result = editor_.session.set_selection(*owner);
  if (result.ok) editor_.tools.set_canvas_widget_mode(mode);
  if (!result.ok) failed_(QString::fromStdString(result.message));
  return result.ok;
}

std::vector<ProductCanvas::PerspectiveHandle> ProductCanvas::perspective_handles() const {
  std::vector<PerspectiveHandle> result;
  if (editor_.tools.widget_mode() != core::CanvasWidgetMode::parameter_widgets) return result;
  const auto owner = perspective_handle_owner();
  if (!owner) return result;
  const auto& doc = editor_.session.displayed_document();
  const auto id = *owner;
  const auto* group = doc.find_group(id);
  const auto world = doc.world_matrix(id);
  if (!group || !group->perspective || !world || !group->enabled ||
      !canvas_visible(doc, id) ||
      doc.effective_lock(id, core::LockScope::transform)) return result;
  const auto& p = *group->perspective;
  const auto proxy = [&](core::Point point) {
    auto view = current_projection().world_to_view(point);
    view.x = std::clamp(view.x, 24.0, std::max(24.0, width() - 24.0));
    view.y = std::clamp(view.y, 24.0, std::max(24.0, height() - 24.0));
    return current_projection().view_to_world(view);
  };
  if (p.role != core::PerspectiveRole::grid) {
    const auto add_axis = [&](unsigned axis, std::array<double, 3> offset,
                              std::string property, double value, std::string label) {
      const auto mapping = core::perspective_spatial_axis(doc, id, axis, offset);
      const auto point = mapping ? mapping->map({}) : std::nullopt;
      if (point) result.push_back({{}, proxy(*point), {std::move(property)}, {value}, mapping, 1.0, std::move(label)});
    };
    add_axis(0, {60, 0, 0}, "perspective.position.x", p.position_x, "X");
    add_axis(1, {0, 60, 0}, "perspective.position.y", p.position_y, "Y");
    add_axis(2, {0, 0, 60}, "perspective.position.z", p.position_z, "Z");
    if (p.role == core::PerspectiveRole::assembly) {
      add_axis(0, {p.width, p.height * .5, p.depth}, "perspective.width", p.width, "Width");
      add_axis(1, {p.width * .5, p.height, p.depth}, "perspective.height", p.height, "Height");
      add_axis(2, {0, p.height * .5, p.depth}, "perspective.depth", p.depth, "Depth");
    }
    return result;
  }
  const auto add = [&](core::Point local, std::vector<std::string> properties,
                       std::vector<double> values, std::string label, bool diamond = false) {
    result.push_back({local, proxy(core::transform_point(*world, local)),
        std::move(properties), std::move(values), {}, 1.0, std::move(label), diamond});
  };
  add({p.origin_x, p.origin_y}, {"perspective.origin.x", "perspective.origin.y"}, {p.origin_x, p.origin_y}, "Grid Origin");
  if (p.mode != core::PerspectiveMode::one_point)
    add({p.vanishing_x, p.horizon}, {"perspective.vanishing.x", "perspective.horizon"}, {p.vanishing_x, p.horizon}, "X Vanishing Point");
  add({p.vanishing_z, p.horizon}, {"perspective.vanishing.z", "perspective.horizon"}, {p.vanishing_z, p.horizon}, "Z Vanishing Point");
  if (p.mode == core::PerspectiveMode::three_point)
    add({p.vanishing_y_x, p.vanishing_y_y}, {"perspective.vanishing.y.x", "perspective.vanishing.y.y"}, {p.vanishing_y_x, p.vanishing_y_y}, "Vertical Vanishing Point");

  // Horizon diamonds sit at the viewport edges, outside the vanishing circles.
  const auto horizon = current_projection().world_to_view(core::transform_point(*world, {p.origin_x, p.horizon}));
  const auto along = current_projection().world_to_view(core::transform_point(*world, {p.origin_x + 1, p.horizon}));
  const double dx = along.x - horizon.x, dy = along.y - horizon.y;
  for (const bool end : {false, true}) {
    auto view = horizon;
    if (std::abs(dx) >= std::abs(dy) && std::abs(dx) > 1e-9) {
      view.x = end ? std::max(10.0, width() - 10.0) : 10.0;
      view.y += (view.x - horizon.x) * dy / dx;
    } else if (std::abs(dy) > 1e-9) {
      view.y = end ? std::max(10.0, height() - 10.0) : 10.0;
      view.x += (view.y - horizon.y) * dx / dy;
    }
    view.x = std::clamp(view.x, 10.0, std::max(10.0, width() - 10.0));
    view.y = std::clamp(view.y, 10.0, std::max(10.0, height() - 10.0));
    result.push_back({{}, current_projection().view_to_world(view), {"perspective.horizon"},
        {p.horizon}, {}, 1.0, "Horizon", true});
  }
  const double extent = editor_.perspective.perspective_guide_extent();
  const auto add_axis = [&](unsigned axis, double value, std::string label,
                            PerspectiveGuideParameter parameter) {
    std::array<double, 3> offset{}; offset[axis] = value;
    const auto mapping = core::perspective_spatial_axis(doc, id, axis, offset);
    const auto point = mapping ? mapping->map({}) : std::nullopt;
    if (!point) return;
    result.push_back({{}, proxy(*point), {}, {value}, mapping, 1.0, std::move(label), true, parameter});
  };
  add_axis(1, editor_.perspective.perspective_guide_height(), "Guide Height", PerspectiveGuideParameter::height);
  add_axis(0, extent, "Guide Extent · drag along the X plane", PerspectiveGuideParameter::extent);
  add_axis(2, extent, "Guide Extent · drag along the Z plane", PerspectiveGuideParameter::extent);
  return result;
}

void ProductCanvas::append_perspective_overlay(renderer::CanvasOverlay& overlay) const {
  if (!editor_.perspective.perspective_guides_visible()) return;
  const auto& doc = editor_.session.displayed_document();
  auto source = editor_.perspective.drawing_plane();
  if (editor_.session.selection().primary && core::perspective_ancestor(doc, *editor_.session.selection().primary, core::PerspectiveRole::grid))
    source = editor_.session.selection().primary;
  const auto grid = source ? core::perspective_ancestor(doc, *source, core::PerspectiveRole::grid) : std::nullopt;
  if (!grid) return;
  const double spacing = editor_.perspective.perspective_grid_size();
  const double extent = editor_.perspective.perspective_guide_extent();
  const double guide_height = editor_.perspective.perspective_guide_height();
  // Equal RGB axis blends, tinted with 70% white: XY yellow, YZ teal, XZ purple.
  const auto plane_color = [](core::PerspectiveOrientation orientation, int alpha = 90) {
    return orientation == core::PerspectiveOrientation::xy ? core::Color{217, 217, 179, alpha}
        : orientation == core::PerspectiveOrientation::zy ? core::Color{179, 217, 217, alpha}
        : core::Color{217, 179, 217, alpha};
  };
  std::vector<const core::GroupIntent*> planes;
  bool left_wall_visible = false, right_wall_visible = false;
  if (const auto active = editor_.perspective.drawing_plane(); active && doc.find_group(*active)) planes.push_back(doc.find_group(*active));
  for (const auto& plane : doc.groups()) if (editor_.perspective.drawing_plane() != plane.id) planes.push_back(&plane);
  for (const auto* value : planes) {
    const auto& plane = *value;
    if (!plane.perspective || plane.perspective->role != core::PerspectiveRole::plane ||
        !canvas_visible(doc, plane.id) || core::perspective_ancestor(doc, plane.id, core::PerspectiveRole::grid) != grid) continue;
    const auto& accepted = editor_.frame.scene().perspective_planes;
    const auto mapping = std::ranges::find(accepted, plane.id, &core::PerspectivePlaneMapping::plane);
    if (mapping == accepted.end()) continue;
    const auto orientation = plane.perspective->orientation;
    left_wall_visible |= orientation == core::PerspectiveOrientation::xy;
    right_wall_visible |= orientation == core::PerspectiveOrientation::zy;
    auto color = plane_color(orientation);
    if (editor_.perspective.drawing_plane() == plane.id) color.alpha = 170.0 / 255.0;
    const auto bounds = mapping->face_bounds.value_or(core::Rect{mapping->front_u_reversed ? -extent : 0,
        orientation == core::PerspectiveOrientation::xz ? 0 : -guide_height,
        extent, orientation == core::PerspectiveOrientation::xz ? extent : guide_height});
    const auto line = [&](core::Point a, core::Point b) {
      if (!mapping->plane_to_world.in_front(a) || !mapping->plane_to_world.in_front(b)) return;
      const auto first = mapping->plane_to_world.map(a), second = mapping->plane_to_world.map(b);
      if (first && second) overlay.perspective_guides.push_back({*first, *second, color});
    };
    const bool reverse_x = bounds.x + bounds.width <= 0;
    const auto first_x = reverse_x ? std::floor((bounds.x + bounds.width) / spacing) * spacing
        : std::ceil(bounds.x / spacing) * spacing;
    const auto first_y = std::ceil(bounds.y / spacing) * spacing;
    // Keep the guide footprint fixed even when its dimensions are not whole cells.
    for (const double x : {bounds.x, bounds.x + bounds.width})
      line({x, bounds.y}, {x, bounds.y + bounds.height});
    for (const double y : {bounds.y, bounds.y + bounds.height})
      line({bounds.x, y}, {bounds.x + bounds.width, y});
    for (unsigned i = 0; i < 128; ++i) {
      const double x = first_x + (reverse_x ? -spacing : spacing) * i;
      if (x < bounds.x || x > bounds.x + bounds.width) break;
      if (x > bounds.x && x < bounds.x + bounds.width)
        line({x, bounds.y}, {x, bounds.y + bounds.height});
    }
    for (unsigned i = 0; i < 128 && first_y + i * spacing < bounds.y + bounds.height; ++i)
      if (first_y + i * spacing > bounds.y)
        line({bounds.x, first_y + i * spacing}, {bounds.x + bounds.width, first_y + i * spacing});
    if (overlay.perspective_guides.size() >= 4096) break;
  }
  const auto handles = perspective_handles();
  const auto* rig = doc.find_group(*grid);
  if (!handles.empty() && rig && rig->perspective && perspective_handle_owner() == grid) {
    const auto world = doc.world_matrix(*grid);
    const auto& p = *rig->perspective;
    const auto line = [&](core::Point a, core::Point b, core::Color color) {
      overlay.perspective_guides.push_back({a, b, color});
    };
    const auto origin = core::transform_point(*world, {p.origin_x, p.origin_y});
    const auto vertical = core::perspective_spatial_axis(doc, *grid, 1);
    const auto top = vertical ? vertical->map({guide_height, 0}) : std::nullopt;
    if (top) {
      line(origin, *top, {155, 161, 166, 170});
      if (left_wall_visible && p.mode != core::PerspectiveMode::one_point)
        line(*top, core::transform_point(*world, {p.vanishing_x, p.horizon}), plane_color(core::PerspectiveOrientation::xy, 110));
      if (right_wall_visible)
        line(*top, core::transform_point(*world, {p.vanishing_z, p.horizon}), plane_color(core::PerspectiveOrientation::zy, 110));
    }
    std::optional<core::Point> horizon_start;
    for (const auto& handle : handles) {
      if (handle.properties == std::vector<std::string>{"perspective.horizon"}) {
        if (horizon_start) line(*horizon_start, handle.world, plane_color(core::PerspectiveOrientation::xz, 150));
        else horizon_start = handle.world;
      }
    }
  }
  for (std::size_t i = 0; i < handles.size(); ++i) {
    const auto handle_id = static_cast<TransformHandle>(static_cast<unsigned>(TransformHandle::perspective_0) + i);
    overlay.perspective_handles.push_back({handles[i].world, handles[i].diamond,
        hovered_handle_ == handle_id || active_handle_ == handle_id});
  }
}

std::optional<TransformHandle> ProductCanvas::hit_perspective_handle(QPointF point) const {
  if (!editor_.perspective.perspective_guides_visible()) return {};
  const auto handles = perspective_handles();
  for (unsigned i = 0; i < handles.size(); ++i) {
    const auto view = current_projection().world_to_view(handles[i].world);
    if (std::hypot(view.x - point.x(), view.y - point.y()) <= 9)
      return static_cast<TransformHandle>(static_cast<unsigned>(TransformHandle::perspective_0) + i);
  }
  return {};
}

bool ProductCanvas::begin_perspective_handle(TransformHandle handle, QPointF point) {
  if (handle < TransformHandle::perspective_0 || handle > TransformHandle::perspective_8) return false;
  const auto handles = perspective_handles();
  const auto index = static_cast<unsigned>(handle) - static_cast<unsigned>(TransformHandle::perspective_0);
  const auto owner = perspective_handle_owner();
  if (!owner || index >= handles.size()) return true;
  const auto world = editor_.session.displayed_document().world_matrix(*owner);
  const auto inverse = world ? core::inverse(*world) : std::nullopt;
  if (!inverse || (handles[index].guide_parameter == PerspectiveGuideParameter::none && !select_perspective_handle_owner()) ||
      !editor_.session.begin_transaction("Perspective Handle").ok) return true;
  perspective_drag_ = handles[index]; active_handle_ = handle;
  gesture_updates_.begin_gesture(); handle_start_projection_ = current_projection();
  handle_start_world_inverse_ = *inverse;
  handle_start_pointer_local_ = core::transform_point(*inverse, handle_start_projection_.view_to_world({point.x(), point.y()}));
  return true;
}

bool ProductCanvas::apply_perspective_handle(QPointF point) {
  if (*active_handle_ < TransformHandle::perspective_0 || *active_handle_ > TransformHandle::perspective_8) return false;
  const auto local = core::transform_point(handle_start_world_inverse_, handle_start_projection_.view_to_world({point.x(), point.y()}));
  const auto dx = local.x - handle_start_pointer_local_.x, dy = local.y - handle_start_pointer_local_.y;
  double axis_delta{};
  if (perspective_drag_.axis_mapping) {
    const auto inverse = perspective_drag_.axis_mapping->inverted();
    const auto start = core::transform_point(*core::inverse(handle_start_world_inverse_), handle_start_pointer_local_);
    const auto current = handle_start_projection_.view_to_world({point.x(), point.y()});
    const auto anchor = perspective_drag_.axis_mapping->map({});
    const auto value = inverse && anchor ? inverse->map({anchor->x + current.x - start.x,
                                                       anchor->y + current.y - start.y}) : std::nullopt;
    if (!value) return true;
    axis_delta = value->x * perspective_drag_.drag_scale;
  }
  if (perspective_drag_.guide_parameter != PerspectiveGuideParameter::none) {
    if (handle_modifiers_.testFlag(Qt::ShiftModifier)) axis_delta *= .1;
    const double value = std::clamp(perspective_drag_.values.front() + axis_delta, 24.0, 100000.0);
    if (perspective_drag_.guide_parameter == PerspectiveGuideParameter::height) editor_.perspective.set_perspective_guide_height(value);
    else editor_.perspective.set_perspective_guide_extent(value);
    submit_scene(); return true;
  }
  std::vector<core::PropertyEdit> edits;
  for (std::size_t i = 0; i < perspective_drag_.properties.size(); ++i) {
    const auto& property = perspective_drag_.properties[i];
    const auto* spec = core::perspective_number(property);
    auto delta = perspective_drag_.axis_mapping ? axis_delta :
        (perspective_drag_.properties.size() == 1 || i == 1 ? dy : dx) * perspective_drag_.drag_scale;
    if (handle_modifiers_.testFlag(Qt::ShiftModifier)) delta *= .1;
    edits.push_back({property, std::clamp(perspective_drag_.values[i] + delta, spec->low, spec->high)});
  }
  const auto result = editor_.properties.stream_properties(edits);
  if (!result.ok) failed_(QString::fromStdString(result.message));
  else { submit_scene_and_overlays(); }
  return true;
}

void ProductCanvas::finish_perspective_handle(bool cancel) {
  if (!active_handle_ || *active_handle_ < TransformHandle::perspective_0 ||
      *active_handle_ > TransformHandle::perspective_8 || perspective_drag_.guide_parameter == PerspectiveGuideParameter::none) return;
  const bool height = perspective_drag_.guide_parameter == PerspectiveGuideParameter::height;
  if (cancel) {
    if (height) editor_.perspective.set_perspective_guide_height(perspective_drag_.values.front());
    else editor_.perspective.set_perspective_guide_extent(perspective_drag_.values.front());
  } else QSettings().setValue(height ? QStringLiteral("view/perspectiveHeight") : QStringLiteral("view/perspectiveExtent"),
      height ? editor_.perspective.perspective_guide_height() : editor_.perspective.perspective_guide_extent());
}

void ProductCanvas::initialize_perspective_plane_control() {
#ifdef __linux__
  perspective_plane_control_ = new QToolButton(parentWidget() ? parentWidget() : this);
#else
  perspective_plane_control_ = new QToolButton(this);
#endif
  perspective_plane_control_->setObjectName(QStringLiteral("PerspectivePlaneButton"));
  perspective_plane_control_->setAccessibleName(QStringLiteral("Drawing plane"));
  perspective_plane_control_->setToolTip(QStringLiteral("Choose the drawing plane · Ctrl+Alt+P cycles planes"));
  perspective_plane_control_->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
  perspective_plane_control_->setLayoutDirection(Qt::RightToLeft);
  perspective_plane_control_->setIcon(ui_icon(QStringLiteral("chevron-down"), {14, 14}));
  perspective_plane_control_->setIconSize({14, 14});
  perspective_plane_control_->hide();
  connect(perspective_plane_control_, &QToolButton::clicked, this, [this] {
    choose_perspective_plane(*perspective_plane_control_);
  });
}

void ProductCanvas::refresh_perspective_plane_control() {
  const auto& doc = editor_.session.displayed_document();
  const auto active = editor_.perspective.drawing_plane();
  const auto* plane = active ? doc.find_group(*active) : nullptr;
  const bool available = editor_.session.document_open() && std::ranges::any_of(doc.groups(), [](const auto& group) {
    return group.perspective && group.perspective->role == core::PerspectiveRole::plane;
  });
  perspective_plane_control_->setVisible(available);
  perspective_plane_control_->setText(plane ? QStringLiteral("Draw on: ") + QString::fromStdString(plane->name)
                                          : QStringLiteral("Draw on: Artboard"));
  perspective_plane_control_->setAccessibleDescription(perspective_plane_control_->text());
  fit_dropdown_button(*perspective_plane_control_);
  perspective_plane_control_->setEnabled(!editor_.session.transaction_active() && !pencil_gesture_active_ && !pen_gesture_active_);
}

void ProductCanvas::choose_perspective_plane(const QWidget& anchor) {
  if (editor_.session.transaction_active() || pencil_gesture_active_ || pen_gesture_active_) return;
  QMenu menu(this);
  menu.setObjectName(QStringLiteral("PerspectivePlanePicker"));
  auto* root = menu.addAction(QStringLiteral("Draw on Artboard"));
  root->setCheckable(true); root->setChecked(!editor_.perspective.drawing_plane());
  connect(root, &QAction::triggered, this, [this] {
    const auto result = editor_.perspective.set_drawing_plane(std::nullopt);
    if (!result.ok) failed_(QString::fromStdString(result.message));
    submit_scene(); changed_();
  });
  menu.addSeparator();
  for (const auto& group : editor_.session.displayed_document().groups()) {
    if (!group.perspective || group.perspective->role != core::PerspectiveRole::plane) continue;
    const auto mapping = core::perspective_plane_mapping(editor_.session.displayed_document(), group.id);
    const auto* rig = mapping ? editor_.session.displayed_document().find_group(mapping->grid) : nullptr;
    auto* action = menu.addAction(QString::fromStdString(
        (rig ? rig->name + " / " : std::string{}) + group.name));
    action->setCheckable(true); action->setChecked(editor_.perspective.drawing_plane() == group.id);
    action->setEnabled(mapping.has_value() && !editor_.session.document().effective_lock(group.id, core::LockScope::hierarchy));
    connect(action, &QAction::triggered, this, [this, id = group.id] {
      const auto result = editor_.perspective.set_drawing_plane(id);
      if (!result.ok) failed_(QString::fromStdString(result.message));
      submit_scene(); changed_();
    });
  }
  menu.ensurePolished();
  menu.exec(left_aligned_popup_position(anchor, menu.sizeHint()));
}

void ProductCanvas::cycle_perspective_plane(bool backwards) {
  std::vector<core::Uuid> planes;
  for (const auto& group : editor_.session.displayed_document().groups())
    if (group.perspective && group.perspective->role == core::PerspectiveRole::plane &&
        core::perspective_plane_mapping(editor_.session.displayed_document(), group.id) &&
        !editor_.session.document().effective_lock(group.id, core::LockScope::hierarchy)) planes.push_back(group.id);
  if (planes.empty()) return;
  const auto current = editor_.perspective.drawing_plane();
  auto found = current ? std::ranges::find(planes, *current) : planes.end();
  const auto index = found == planes.end() ? (backwards ? planes.size() - 1 : 0) :
      (static_cast<std::size_t>(found - planes.begin()) + (backwards ? planes.size() - 1 : 1)) % planes.size();
  const auto result = editor_.perspective.set_drawing_plane(planes[index]);
  if (!result.ok) failed_(QString::fromStdString(result.message));
  submit_scene(); changed_();
}

void ProductCanvas::resume_playback_cache_after_stroke() {
  // The final redraw/commit has finished. Hover must not postpone this wake-up.
  playback_cache_settle_.setRemainingTime(0);
  core::PlaybackCache::instance().note_interaction(std::chrono::milliseconds{0});
  if (playback_cache_idle_timer_ && isVisible()) playback_cache_idle_timer_->start(0);
}

void ProductCanvas::follow_gpu_memory_pressure(const renderer::PresenterResources& resources) {
  // Unified memory is the RAM allowance's concern; only a dedicated GPU's budget is followed.
  const bool dedicated = resources.video_memory_available && !resources.video_memory_shared;
  const auto pressure = core::GpuMemoryPressure::instance().update(
      {dedicated ? resources.local_video_budget : 0, resources.local_video_bytes});
  if (pressure.waiting && pressure.episode != gpu_memory_relieved_episode_) {
    // First evict cached frames farthest from the playhead until free memory is
    // back above resume_free; the coverage around the playhead stays.
    gpu_memory_relieved_episode_ = pressure.episode;
    gpu_memory_relief_.start(); gpu_memory_released_ = false;
#ifdef VECTO_GLTF_CANVAS
    // The cache fill's own 3D Layer renderer goes at once; filling waits meanwhile.
    if (playback_layer_fill_) {
      playback_layer_fill_->release_for_memory();
    }
#endif
    core::PlaybackCache::instance().relieve_gpu(pressure.resume_free - pressure.free);
    submit_scene(nullptr, false);
  } else if (pressure.waiting && !gpu_memory_released_ && gpu_memory_relief_.isValid() &&
             gpu_memory_relief_.elapsed() >= 3000) {
    // Still waiting: drop everything rebuildable once (a project switch's release).
    gpu_memory_released_ = true;
    presenter_.document_changed();
    scale_notice_->warn_memory_full(QStringLiteral(
        "GPU memory is almost full. Vecto released its caches and is waiting: cache filling and 3D rendering "
        "resume by themselves when other applications or Vecto windows free GPU memory."), false, false);
    submit_scene(nullptr, false);
  }
  if (gpu_memory_waiting_ && !pressure.waiting) {
    if (path_tracer_) path_tracer_->memory_freed();
    submit_scene(nullptr, false);
  }
  gpu_memory_waiting_ = pressure.waiting;
}

void ProductCanvas::configure_playback_cache_idle_timer() {
  auto* cache_idle = playback_cache_idle_timer_ = new QTimer(this); cache_idle->setInterval(100);
  // A hidden canvas stops the idle poll entirely; its next Show event resumes it.
  struct CacheIdleResume final : QObject { using QObject::QObject; QTimer* timer{}; bool eventFilter(QObject*, QEvent* event) override {
    if (event->type() == QEvent::Show && !timer->isActive()) timer->start(); return false; } };
  auto* resume = new CacheIdleResume(this); resume->timer = cache_idle; installEventFilter(resume);
  auto budget_refresh = std::make_shared<QElapsedTimer>();
  auto ram_full = std::make_shared<bool>(false);  // shows the memory notice once per full episode
  connect(cache_idle, &QTimer::timeout, this, [this, cache_idle, budget_refresh, ram_full] {
    if (!isVisible()) {
      // A hidden canvas fills nothing: its fill releases the 3D Layer renderer it holds.
      playback_layer_fill_.reset();
      cache_idle->stop(); cache_idle->setInterval(100); return;
    }
#ifdef VECTO_GLTF_CANVAS
    // Layer bodies in work pause until this tick's fill asks for them again (it yields to
    // interaction and playback below); the renderer is released once the fill stopped asking.
    if (playback_layer_fill_) {
      playback_layer_fill_->suspend();
    }
#endif
    // With the path tracer on, the Filament renderer draws no cache frames.
    if (path_tracer_user_enabled_) {
      playback_layer_fill_.reset();
    }
    if (!editor_.session.document_open() || !presenter_.healthy() || resize_settle_timer_.isActive()) {
      cache_idle->setInterval(100); return;
    }
    // Also while the fill waits below for input to settle: a frame's temporary GPU images go
    // as soon as the frame has finished, not when the fill next runs.
    presenter_.release_finished_gpu_work();
    auto& playback_cache = core::PlaybackCache::instance();
    // Refresh even during continuous scrubbing: other device memory still grows
    // while idle filling is suspended, and retained playback images must yield.
    if (!budget_refresh->isValid() || budget_refresh->elapsed() >= 1000) {
      budget_refresh->start();
      // Also re-reads available RAM; a driver without a budget keeps the GPU fallback.
      const auto resources = presenter_.resources();
      playback_cache.set_gpu_memory_budget(resources.video_memory_available ? resources.local_video_budget : 0,
          resources.local_video_bytes, resources.video_memory_shared, resources.local_video_peak_bytes);
      follow_gpu_memory_pressure(resources);
      const bool full = playback_cache_ram_full(editor_);
      if (full && !*ram_full) {
        const bool vectors = playback_cache.preferences().mode == core::PlaybackCacheMode::vectors_effects;
        scale_notice_->warn_memory_full(vectors
            ? QStringLiteral("RAM is full: the playback cache can't hold this range with every effect stage. Full Frames stores one image per frame.")
            : QStringLiteral("RAM is full: the playback cache can't hold the whole range."),
            vectors, can_trim_preview_range_to_cache(editor_));
      }
      *ram_full = full;
    }
    // Input begins with a press (a canvas drag, a ruler scrub): background fill jobs pause from the press on and
    // while it is held, not only after the first interactive frame, so that frame finds the cores free.
    const bool held = paint_field_gesture_.has_value() || vecto::ui::TabletInput::buttons() != Qt::NoButton;
    if (held) {
      playback_cache.note_interaction();
      cache_idle->setInterval(50); return;
    }
    // Cache During Playback keeps filling between played frames. Playback frames
    // submit like interaction, so they must not hold the settle below.
    const bool playing = editor_.timeline.playing();
    const bool fill_playing = playing && playback_cache.preferences().fill_during_playback;
    // Idle filling yields to interaction. Keyboard scrubs, selection changes and
    // other non-drag edits present foreground frames without a held mouse button;
    // a fill tick landing between them would delay the next input by a whole
    // synchronous render. Foreground submits already present the latest sample.
    if (const auto settle = playback_cache_settle_.remainingTime(); settle > 0 && !fill_playing) {
      // Keep ticking meanwhile, for the release above.
      cache_idle->setInterval(std::min(int(settle) + 1, 100)); return;
    }
    output_frames_.set_path_tracing(path_tracer_user_enabled_);
    auto output_target = output_frames_.target();
    // Display-only output frames are rendered from the range's scenes: evaluate them at the output scale.
    editor_.timeline.set_playback_range_scale(output_target && output_target->display_only ?
        std::optional{output_target->scale} : std::nullopt);
    // A changed target changes the playback view: submit so the session keys frames by it.
    const bool retarget = output_target != playback_output_target_;
    presenter_.set_playback_output_target(output_target);
    playback_output_target_ = std::move(output_target);
    MotionPathUiStageScope stage("cache_idle.submit"); const auto key = editor_.timeline.playback_context();
    if (auto session = key.session.lock(); session && (retarget || key.publication != session->publication)) {
      submit_scene(nullptr, false);
    }
    bool filling{}, backlog{};
    // While GPU memory is too full, cache filling waits (follow_gpu_memory_pressure).
    if ((!playing || fill_playing) && !editor_.session.transaction_active() && !gpu_memory_waiting_) {
      const auto range = editor_.timeline.preview_playback() ? editor_.timeline.preview_timeline() : editor_.timeline.active_timeline();
      stage.next("cache_idle.evaluate"); editor_.timeline.service_playback_cache(range.playback_start, range.playback_end);
      if (auto session = editor_.timeline.playback_session()) filling = session->building || session->rendering;
      stage.next("cache_idle.render");
#ifdef VECTO_GLTF_CANVAS
      // While the path tracer is off, the Filament viewport renderer also draws the 3D Layer
      // bodies of the cache frames, for the working view the presented frames use.
      if (!path_tracer_user_enabled_) {
        if (!playback_layer_fill_) {
          playback_layer_fill_ = std::make_shared<PlaybackLayerFill>();
        }
        const auto extent = physical_extent();
        const auto working = renderer::working_canvas_view(view_rotation_, camera_, width(), height(),
            devicePixelRatioF(), extent.width, extent.height);
        playback_layer_fill_->set_canvas_view(working_projection(), working.pixel_width, working.pixel_height);
      }
      backlog = presenter_.service_playback_cache(playback_layer_fill_.get());
#else
      backlog = presenter_.service_playback_cache();
#endif
      output_frames_.service();
    }
    FxBakeJobs::instance().watch(editor_, *this);  // Auto Re-bake; idempotent
    // glibc keeps memory freed after heavy interaction phases (hundreds of MB)
    // instead of returning it to the OS. Once input has settled and no fill is
    // running, trim it off the UI thread.
    constexpr qint64 heap_trim_settle_ms = 2000;
    if (heap_trim_pending_ && !filling && !editor_.timeline.playing() && !editor_.session.transaction_active() &&
        vecto::ui::TabletInput::buttons() == Qt::NoButton && foreground_submit_.elapsed() >= heap_trim_settle_ms) {
      heap_trim_pending_ = false;
#if defined(__GLIBC__)
      QThreadPool::globalInstance()->start([] { malloc_trim(0); });
#endif
      // Persist shaders compiled during the interaction without blocking the UI.
      presenter_.store_pipeline_cache();
      if (renderer::gpu_shader_cache().dirty())
        QThreadPool::globalInstance()->start([] { (void)renderer::gpu_shader_cache().save(); });
    }
    // Keep a running fill moving between bounded renderer batches, including
    // the next evaluator batch after this one finishes. Back off when idle.
    // While playing, at most one bounded renderer batch per display frame.
    // A batch that ran out of its budget with frames ready continues on the
    // next event-loop pass (input is handled in between) instead of a 4 ms wait.
    cache_idle->setInterval(filling ? (playing ? 16 : backlog ? 0 : 4) : 100);
  }); cache_idle->start();
}

}  // namespace vecto::ui::windows
