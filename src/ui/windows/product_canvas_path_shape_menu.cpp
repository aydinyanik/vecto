#include "product_canvas.hpp"
#include <numbers>

#include <QtCore/QDebug>
#include <QtGui/QGuiApplication>
#include "vecto/core/published_frame.hpp"
#include "vecto/core/path_commands.hpp"
#include "vecto/core/pencil_commands.hpp"
#include "vecto/core/perspective_commands.hpp"
#include "vecto/core/tool_commands.hpp"
#include "hotkey_preferences.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/timeline_commands.hpp"

namespace vecto::ui::windows {

bool ProductCanvas::show_path_shape_animation_menu(QPointF view, QPoint global) {
  if (editor_.session.selection().ordered.size() != 1 || !editor_.session.selection().primary ||
      editor_.tools.widget_mode() != core::CanvasWidgetMode::transform_box ||
      editor_.tools.canvas_resize_mode() != core::CanvasResizeMode::shape ||
      node_tool_active_ || corner_tool_active_) return false;
  const auto owner = *editor_.session.selection().primary;
  const auto* path = editor_.session.displayed_document().find_path(owner);
  if (!path || !shape_resize_warning(editor_.session.displayed_document()).isEmpty()) return false;
  const auto points = transform_handle_points();
  bool hit = false;
  for (std::size_t i = 0; i < 8; ++i) hit |= QLineF(view, points[i]).length() <= 9.0;
  if (!hit) return false;
  std::vector<core::AnimationPropertyAddress> addresses;
  for (const auto& contour : path->contours) for (const auto& anchor : contour.anchors)
    for (const auto field : core::kPathPointAnimationFields)
      if (field != "corner_radius")
        addresses.push_back({owner, core::path_point_animation_property(anchor.id, field)});
  for (const auto property : {core::kTransformOriginX, core::kTransformOriginY,
                             core::kTransformPositionX, core::kTransformPositionY})
    addresses.push_back({owner, std::string(property)});
  const bool enabled = std::ranges::all_of(addresses, [this](const auto& address) {
    return core::animation_component_editable(editor_.session.document(), address);
  });
  QMenu menu(this); menu.setObjectName(QStringLiteral("curveShapeMenu"));
  auto* status = new QLabel(QStringLiteral("Curve Shape"), &menu);
  status->setObjectName(QStringLiteral("curveShapeAnimationState"));
  auto* row = new QWidgetAction(&menu); row->setDefaultWidget(status); menu.addAction(row);
  const auto changed = [this] { submit_scene_and_overlays(); changed_(); };
  auto* binding = bind_authored_key(editor_, {.animatable = true,
      .label = status->text(), .addresses = [addresses] { return addresses; }, .compound = true},
      changed, failed_, status, &menu);
  binding->refresh();
  append_path_point_animation_menu(menu, this, enabled,
      [this, addresses] { return editor_.timeline.component_animation_command(addresses, core::ComponentKeyCommand::set); },
      changed, failed_);
  menu.findChild<QAction*>(QStringLiteral("pathPointSetKey"))->setText(QStringLiteral("Set Key on Shape"));
  const auto command = [&](QString label, core::ComponentKeyCommand kind) {
    auto* action = menu.addAction(label); action->setEnabled(enabled);
    connect(action, &QAction::triggered, this, [this, addresses, kind, changed] {
      ui::run_field_menu_command(this, this, [this, addresses, kind, changed] {
        const auto result = editor_.timeline.component_animation_command(addresses, kind);
        if (result.ok) changed(); else failed_(QString::fromStdString(result.message));
      });
    });
  };
  command(QStringLiteral("Remove Shape Key"), core::ComponentKeyCommand::clear_key);
  command(QStringLiteral("Remove Shape Animation"), core::ComponentKeyCommand::clear_track);
  auto* reset = menu.addAction(QStringLiteral("Restore Authored Shape"));
  reset->setObjectName(QStringLiteral("curveShapeReset")); reset->setEnabled(enabled);
  connect(reset, &QAction::triggered, this, [this, owner, changed] {
    ui::run_field_menu_command(this, this, [this, owner, changed] {
      if (editor_.session.selection().ordered != std::vector<core::Uuid>{owner}) return;
      const auto result = editor_.paths.restore_path_shape();
      if (result.ok) changed(); else failed_(QString::fromStdString(result.message));
    });
  });
  menu.exec(global);
  return true;
}

std::optional<renderer::PenPreviewOverlay> ProductCanvas::pen_preview_overlay(
    const core::PathIntent& path, core::AffineTransform world) const {
  if (!pen_tool_active_) return std::nullopt;
  const auto projection = current_projection();
  const auto pointer_view = pen_gesture_active_
      ? std::optional<QPointF>{pen_press_view_} : pen_hover_view_;
  if (!pointer_view) return std::nullopt;
  const core::Point pointer_world = projection.view_to_world(
      {pointer_view->x(), pointer_view->y()});

  renderer::PenPreviewOverlay preview;
  if (!pen_gesture_active_ &&
      QGuiApplication::keyboardModifiers().testFlag(Qt::ControlModifier)) {
    const auto hit = hit_path_component(*pointer_view);
    const auto contour = hit ? std::ranges::find(path.contours, hit->contour,
                                                  &core::PathContourIntent::id)
                             : path.contours.end();
    const auto anchor = hit && contour != path.contours.end()
        ? std::ranges::find(contour->anchors, hit->anchor, &core::PathAnchorIntent::id)
        : std::vector<core::PathAnchorIntent>::const_iterator{};
    if (hit && hit->component == core::PathComponent::anchor &&
        contour != path.contours.end() && anchor != contour->anchors.end()) {
      preview.deleting = true;
      preview.marker = map_parameter_point_to_world(path.id, anchor->position);
      preview.cubic.fill(*preview.marker);
      return preview;
    }
  }
  if (!editor_.paths.pen_session()) {
    if (pen_insert_press_) {
      preview.inserting = true;
      preview.marker = map_parameter_point_to_world(path.id, pen_insert_press_->point);
      preview.cubic.fill(*preview.marker);
      return preview;
    }
    const auto local = unmap_parameter_point_from_world(path.id, pointer_world);
    const auto nearest = local ? core::nearest_path_segment(
        path, *local) : std::nullopt;
    if (!nearest || nearest->parameter <= 1.0e-6 ||
        nearest->parameter >= 1.0 - 1.0e-6) return std::nullopt;
    const core::Point marker = map_parameter_point_to_world(path.id, nearest->point).value_or(pointer_world);
    const auto marker_view = projection.world_to_view(marker);
    if (std::hypot(marker_view.x - pointer_view->x(),
                   marker_view.y - pointer_view->y()) > 8.0) return std::nullopt;
    preview.inserting = true;
    preview.marker = marker;
    preview.cubic.fill(marker);
    return preview;
  }

  const auto& session = *editor_.paths.pen_session();
  const auto contour = std::ranges::find(path.contours, session.contour,
                                         &core::PathContourIntent::id);
  if (contour == path.contours.end() || contour->closed || contour->anchors.empty())
    return std::nullopt;
  const auto endpoint = std::ranges::find(contour->anchors, session.endpoint,
                                          &core::PathAnchorIntent::id);
  if (endpoint == contour->anchors.end()) return std::nullopt;
  const auto to_world = [&](core::Point local) {
    return map_parameter_point_to_world(path.id, local).value_or(core::transform_point(world, local));
  };
  const auto handle_world = [&](const core::PathAnchorIntent& anchor,
                                const std::optional<core::Point>& handle) {
    return handle ? to_world({anchor.position.x + handle->x,
                              anchor.position.y + handle->y})
                  : to_world(anchor.position);
  };

  core::Point candidate = pointer_world;
  const core::Point endpoint_world = to_world(endpoint->position);
  const auto modifiers = QGuiApplication::keyboardModifiers();
  const bool orthogonal = modifiers.testFlag(Qt::ShiftModifier) &&
      (!snap_preferences_.enabled || snap_preferences_.orthogonal);
  const bool angular = modifiers.testFlag(Qt::ControlModifier) ||
      (snap_preferences_.enabled && snap_preferences_.angles);
  if (orthogonal || angular) {
    core::SnapQuery query;
    query.moving_world = candidate;
    query.gesture_origin_world = endpoint_world;
    query.angle_constraint = orthogonal ? core::AngleConstraint::degrees_90
                                        : core::AngleConstraint::configured;
    query.angle_increment_degrees = snap_preferences_.angle_increment_degrees;
    query.enabled_classes = 0;
    query.world_to_view_scale = projection.scale;
    query.toolkit_scale = devicePixelRatioF();
    if (const auto snapped = perspective_snap(query)) candidate = snapped->snapped_world;
  } else if (snap_preferences_.enabled) {
    core::SnapQuery query;
    query.moving_world = candidate;
    query.excluded_sources = {path.id};
    query.enabled_classes = core::enabled_snap_classes(snap_preferences_);
    query.world_to_view_scale = projection.scale;
    query.toolkit_scale = devicePixelRatioF();
    query.grid_size = snap_preferences_.grid_size;
    if (const auto snapped = perspective_snap(query)) candidate = snapped->snapped_world;
  }
  const auto& closure_anchor = session.prepend ? contour->anchors.back()
                                                : contour->anchors.front();
  const auto closure_world = to_world(closure_anchor.position);
  const auto closure_view = projection.world_to_view(closure_world);
  if (contour->anchors.size() >= 2 &&
      std::hypot(closure_view.x - pointer_view->x(),
                 closure_view.y - pointer_view->y()) <= 8.0) {
    candidate = closure_world;
    preview.closing = true;
  }
  preview.marker = candidate;

  std::optional<core::Point> dragged_handle;
  if (pen_gesture_active_ &&
      (pen_drag_view_ - pen_press_view_).manhattanLength() >= 3.0) {
    core::Point dragged = projection.view_to_world({pen_drag_view_.x(), pen_drag_view_.y()});
    if (modifiers.testFlag(Qt::ControlModifier) ||
        (snap_preferences_.enabled && snap_preferences_.angles)) {
      core::SnapQuery handle_query;
      handle_query.moving_world = dragged;
      handle_query.gesture_origin_world = candidate;
      handle_query.angle_constraint = core::AngleConstraint::configured;
      handle_query.angle_increment_degrees = snap_preferences_.angle_increment_degrees;
      handle_query.enabled_classes = 0;
      handle_query.world_to_view_scale = projection.scale;
      handle_query.toolkit_scale = devicePixelRatioF();
      if (const auto snapped = perspective_snap(handle_query))
        dragged = snapped->snapped_world;
    }
    dragged_handle = dragged;
    preview.outgoing_handle = dragged;
    const auto anchor_local = unmap_parameter_point_from_world(path.id, candidate);
    const auto dragged_local = unmap_parameter_point_from_world(path.id, dragged);
    if (anchor_local && dragged_local)
      preview.incoming_handle = to_world({2 * anchor_local->x - dragged_local->x,
                                         2 * anchor_local->y - dragged_local->y});
  }

  if (session.prepend) {
    preview.cubic[0] = candidate;
    preview.cubic[1] = preview.closing
        ? handle_world(closure_anchor, closure_anchor.outgoing)
        : dragged_handle.value_or(candidate);
    preview.cubic[2] = handle_world(*endpoint, endpoint->incoming);
    preview.cubic[3] = endpoint_world;
    preview.cubic_segment = dragged_handle.has_value() || endpoint->incoming.has_value() ||
        (preview.closing && closure_anchor.outgoing.has_value());
  } else {
    preview.cubic[0] = endpoint_world;
    preview.cubic[1] = handle_world(*endpoint, endpoint->outgoing);
    preview.cubic[2] = preview.closing
        ? handle_world(contour->anchors.front(), contour->anchors.front().incoming)
        : preview.incoming_handle.value_or(candidate);
    preview.cubic[3] = candidate;
    preview.cubic_segment = endpoint->outgoing.has_value() ||
        preview.incoming_handle.has_value() ||
        (preview.closing && contour->anchors.front().incoming.has_value());
  }
  if (core::perspective_ancestor(editor_.session.displayed_document(), path.id, core::PerspectiveRole::plane)) {
    const auto mapping = core::perspective_object_mapping(editor_.session.displayed_document(), path.id);
    const auto backward = mapping ? mapping->inverted() : std::nullopt;
    if (!backward) return {};
    std::array<core::Point, 4> points;
    for (unsigned i = 0; i < 4; ++i) {
      const auto point = backward->map(preview.cubic[i]);
      if (!point) return {};
      points[i] = *point;
    }
    auto source = std::make_shared<core::CanonicalPath>();
    source->elements.push_back({core::PathVerb::move, {points[0]}});
    if (preview.cubic_segment) source->elements.push_back({core::PathVerb::cubic, {points[1], points[2], points[3]}});
    else source->elements.push_back({core::PathVerb::line, {points[3]}});
    preview.projected_path = core::project_perspective_path(source, *mapping);
  }
  return preview;
}

bool ProductCanvas::pencil_pressure_available() const noexcept {
return pencil_pressure_available_;
}

void ProductCanvas::set_pencil_stabilizer_enabled(bool value) noexcept {
  pencil_stabilizer_enabled_ = value;
}

void ProductCanvas::set_pencil_lazy_radius(double value) noexcept {
  pencil_lazy_radius_ = std::clamp(value, 0.0, 200.0);
}

void ProductCanvas::set_pencil_smoothness(double value) noexcept {
  pencil_smoothness_ = std::clamp(value, 0.0, 100.0);
}

void ProductCanvas::set_pencil_stabilizer_mode(
    PencilStabilizerMode value) noexcept { pencil_stabilizer_mode_ = value; }

void ProductCanvas::set_pencil_sculpt(bool value) noexcept {
  pencil_sculpt_ = value;
}

void ProductCanvas::set_pencil_close_path(bool value) noexcept {
  pencil_close_path_ = value;
}

bool ProductCanvas::pencil_stabilizer_enabled() const noexcept {
  return pencil_stabilizer_enabled_;
}

double ProductCanvas::pencil_lazy_radius() const noexcept {
  return pencil_lazy_radius_;
}

double ProductCanvas::pencil_smoothness() const noexcept {
  return pencil_smoothness_;
}

ProductCanvas::PencilStabilizerMode ProductCanvas::pencil_stabilizer_mode() const noexcept {
  return pencil_stabilizer_mode_;
}

bool ProductCanvas::pencil_sculpt() const noexcept { return pencil_sculpt_; }

bool ProductCanvas::pencil_close_path() const noexcept {
  return pencil_close_path_;
}

void ProductCanvas::capture_pen_orientation(const QTabletEvent& event) {
  // Tilt and barrel roll arrive in screen axes. Brushes read them in document
  // axes, so a turned or mirrored view must not turn the brush tip with it.
  const core::Point screen_tilt{std::clamp(event.xTilt() / 90., -1., 1.),
                                std::clamp(event.yTilt() / 90., -1., 1.)};
  pencil_tilt_ = core::make_view_orientation(view_rotation_, {}).vector_from_screen(screen_tilt);
  const double screen_roll = tablet_roll(event) * std::numbers::pi;
  const double turns = core::screen_angle_to_view(view_rotation_, screen_roll) / std::numbers::pi;
  pencil_roll_ = view_rotation_.identity() ? tablet_roll(event) : turns - 2.0 * std::floor((turns + 1.0) / 2.0);
}

bool ProductCanvas::begin_pencil_stroke(
    QPointF view, double pressure, bool pressure_available) {
  pencil_preview_updates_.begin_gesture();
  const auto projection = current_projection();
  if (!std::isfinite(projection.scale) || projection.scale <= 0.0) return false;
  // Includes the view rotation, so strokes land under the pen in a turned view.
  pencil_view_to_world_ = projection.view_to_world_transform();
  const auto& brush = editor_.pencil.drawing_brush();
  pencil_pen_filter_ = core::PenInputFilter(brush ? brush->brush_behavior.get().pen : core::BrushPenInput{});
  pressure = pencil_pen_filter_.apply({{view.x(), view.y()}, pressure, steady_seconds()}, pressure_available).pressure;
  auto sample=capture_brush_input(pencil_speed_,{view.x(),view.y()},pressure,pressure_available,
      pressure_available ? pencil_tilt_ : core::Point{},pressure_available ? pencil_roll_ : 0.);
  if (editor_.perspective.drawing_plane()) {
    snapping_.rebuild(editor_.session.displayed_document(), editor_.frame.scene());
    sample.position = snap_pencil_on_plane(sample.position);
  }
  pencil_input_sample_=sample;
  std::optional<core::PencilSculptTarget> sculpt_target;
  if (!knife_tool_active_ && !blob_brush_tool_active_ && pencil_sculpt_ && editor_.session.selection().ordered.size() == 1 &&
      editor_.session.selection().primary) {
    const auto owner = *editor_.session.selection().primary;
    const auto* path = editor_.session.document().find_path(owner);
    const auto world = path ? editor_.session.document().world_matrix(owner) : std::nullopt;
    const auto local = world ? core::inverse(*world) : std::nullopt;
    if (path && world && local) {
      const core::Point pointer_world = projection.view_to_world(sample.position);
      const auto source = unmap_parameter_point_from_world(owner, pointer_world);
      const auto nearest = source ? core::nearest_path_segment(*path, *source) : std::nullopt;
      if (nearest) {
        const core::Point nearest_world = map_parameter_point_to_world(owner, nearest->point).value_or(pointer_world);
        const core::Point nearest_view = projection.world_to_view(nearest_world);
        if (std::hypot(nearest_view.x - sample.position.x,
                       nearest_view.y - sample.position.y) <= 10.0) {
          const double parameter = std::clamp(nearest->parameter, 0.001, 0.999);
          sculpt_target = core::PencilSculptTarget{
              owner, nearest->contour, nearest->segment, parameter};
          // Snap the first accepted sample to the exact split point.
          const auto& contour = *std::ranges::find(
              path->contours, nearest->contour, &core::PathContourIntent::id);
          const std::size_t index = static_cast<std::size_t>(std::distance(
              contour.segments.begin(),
              std::ranges::find(contour.segments, nearest->segment)));
          const auto& a = contour.anchors[index];
          const auto& b = contour.anchors[(index + 1) % contour.anchors.size()];
          const core::Point p0 = a.position;
          const core::Point p1 = a.outgoing
              ? core::Point{p0.x + a.outgoing->x, p0.y + a.outgoing->y} : p0;
          const core::Point p3 = b.position;
          const core::Point p2 = b.incoming
              ? core::Point{p3.x + b.incoming->x, p3.y + b.incoming->y} : p3;
          const double u = 1.0 - parameter;
          const core::Point split{
              p0.x * u * u * u + p1.x * 3.0 * u * u * parameter +
                  p2.x * 3.0 * u * parameter * parameter +
                  p3.x * parameter * parameter * parameter,
              p0.y * u * u * u + p1.y * 3.0 * u * u * parameter +
                  p2.y * 3.0 * u * parameter * parameter +
                  p3.y * parameter * parameter * parameter};
          const auto exact_view = projection.world_to_view(
              map_parameter_point_to_world(owner, split).value_or(pointer_world));
          sample.position = exact_view;
        }
      }
    }
  }
  const auto result = editor_.pencil.begin_pencil_stroke(
      sample, pencil_view_to_world_, pencil_smoothness_, pencil_close_path_,
      sculpt_target, knife_tool_active_ ? std::optional{knife_width_} : std::nullopt,
      blob_brush_tool_active_ ? std::optional{blob_brush_stroke_settings()} : std::nullopt);
  if (!result.ok) {
    failed_(QString::fromStdString(result.message));
    return false;
  }
  pencil_gesture_active_ = true;
  pencil_gesture_close_path_ = pencil_close_path_;
  pencil_pressure_available_ = pressure_available;
  pencil_last_pressure_ = pressure_available ? pressure : 1.0;
  pencil_lazy_view_ = sample.position;
  pencil_pointer_view_ = {view.x(), view.y()};
  pencil_window_view_.assign(1, pencil_lazy_view_);
  pencil_preview_world_.clear();
  pencil_preview_world_.push_back(core::transform_point(
      pencil_view_to_world_, sample.position));
  submit_scene();
  changed_();
  return true;
}

void ProductCanvas::append_pencil_sample(
    QPointF view, double pressure, bool pressure_available) {
  if (!pencil_gesture_active_) return;
  if (pressure_available && pressure <= 0.0) pressure = pencil_last_pressure_;
  // The brush's StreamLine, Stabilization and pressure processing run first;
  // the tool's own stabilizer then works on the processed pointer.
  const auto processed = pencil_pen_filter_.apply({{view.x(), view.y()}, pressure, steady_seconds()}, pressure_available);
  pressure = processed.pressure;
  const core::Point raw = processed.position;
  const core::Point prior_pointer = pencil_pointer_view_;
  pencil_pointer_view_ = raw;
  const core::Point delta{raw.x - pencil_lazy_view_.x,
                          raw.y - pencil_lazy_view_.y};
  const double distance = std::hypot(delta.x, delta.y);
  if (!pencil_stabilizing() || pencil_lazy_radius_ <= 0.0) {
    pencil_lazy_view_ = raw;
  } else if (pencil_stabilizer_mode_ == PencilStabilizerMode::rope) {
    if (distance <= pencil_lazy_radius_) {
      pencil_preview_updates_.offer(view);
      return;
    }
    const double amount = (distance - pencil_lazy_radius_) / distance;
    pencil_lazy_view_.x += delta.x * amount;
    pencil_lazy_view_.y += delta.y * amount;
  } else {
    const double raw_distance = std::hypot(raw.x - prior_pointer.x,
                                           raw.y - prior_pointer.y);
    const std::size_t steps = std::max<std::size_t>(
        1, static_cast<std::size_t>(std::ceil(raw_distance / 2.0)));
    for (std::size_t step = 1; step <= steps; ++step) {
      const double t = static_cast<double>(step) / static_cast<double>(steps);
      pencil_window_view_.push_back({
          prior_pointer.x + (raw.x - prior_pointer.x) * t,
          prior_pointer.y + (raw.y - prior_pointer.y) * t});
    }
    double trailing_length = 0.0;
    std::size_t first = pencil_window_view_.size() - 1;
    while (first > 0) {
      const auto& a = pencil_window_view_[first];
      const auto& b = pencil_window_view_[first - 1];
      const double segment = std::hypot(a.x - b.x, a.y - b.y);
      if (trailing_length + segment > pencil_lazy_radius_) break;
      trailing_length += segment;
      --first;
    }
    if (first > 0)
      pencil_window_view_.erase(pencil_window_view_.begin(),
                                pencil_window_view_.begin() +
                                    static_cast<std::ptrdiff_t>(first));
    pencil_lazy_view_ = {};
    for (const auto point : pencil_window_view_) {
      pencil_lazy_view_.x += point.x;
      pencil_lazy_view_.y += point.y;
    }
    const double count = static_cast<double>(pencil_window_view_.size());
    pencil_lazy_view_.x /= count;
    pencil_lazy_view_.y /= count;
  }
  const auto sample=capture_brush_input(pencil_speed_,snap_pencil_on_plane(pencil_lazy_view_),pressure,pressure_available,
      pressure_available ? pencil_tilt_ : core::Point{},pressure_available ? pencil_roll_ : 0.,&pencil_input_sample_);
  pencil_input_sample_=sample;
  const auto result = editor_.pencil.append_pencil_samples({sample});
  if (!result.ok) {
    pencil_gesture_active_ = false;
    pencil_preview_updates_.discard();
    pencil_preview_world_.clear();
    failed_(QString::fromStdString(result.message));
    submit_scene();
    return;
  }
  const bool pressure_was_available = pencil_pressure_available_;
  pencil_pressure_available_ =
      pencil_pressure_available_ && pressure_available;
  if (pressure_available) pencil_last_pressure_ = pressure;
  if (pressure_was_available != pencil_pressure_available_) changed_();
  const auto world = core::transform_point(pencil_view_to_world_, sample.position);
  if (pencil_preview_world_.empty() || pencil_preview_world_.back() != world)
    pencil_preview_world_.push_back(world);
  // Keep every authored pressure/position sample. Only the expensive evaluated
  // overlay and presentation are coalesced, including pressure-only changes.
  pencil_preview_updates_.offer(view);
}

void ProductCanvas::finish_pencil_stroke(
    QPointF view, double pressure, bool pressure_available) {
  if (!pencil_gesture_active_) return;
  append_pencil_sample(view, pressure, pressure_available);
  pencil_preview_updates_.discard();
  if (!pencil_gesture_active_) return;
  pencil_gesture_active_ = false;
  const auto result = editor_.pencil.commit_pencil_stroke();
  pencil_preview_world_.clear();
  pencil_window_view_.clear();
  if (!result.ok) failed_(QString::fromStdString(result.message));
  submit_scene_and_overlays();
  changed_();
}

void ProductCanvas::cancel_pencil_stroke() {
  pencil_preview_updates_.discard();
  if (!pencil_gesture_active_) return;
  pencil_gesture_active_ = false;
  pencil_preview_world_.clear();
  pencil_window_view_.clear();
  (void)editor_.pencil.cancel_pencil_stroke();
  submit_scene_and_overlays();
  changed_();
}

void ProductCanvas::preview_pencil_cleanup(double cleanup, std::optional<double> corner_angle) {
  pencil_cleanup_preview_.clear();
  pencil_cleanup_preview_owners_.clear();
  if (!editor_.session.selection().primary) {
    submit_scene();
    return;
  }
  const auto owner = *editor_.session.selection().primary;
  const auto world = editor_.session.document().world_matrix(owner);
  const auto projection = current_projection();
  if (!world || !std::isfinite(projection.scale) || projection.scale <= 0.0) {
    submit_scene();
    return;
  }
  const core::AffineTransform world_to_view = projection.world_to_view_transform();
  const auto candidate = editor_.pencil.preview_pencil_cleanup(
      owner, cleanup, core::compose(world_to_view, *world), corner_angle);
  if (!candidate) {
    submit_scene();
    return;
  }
  const auto cubic = [](core::Point p0, core::Point p1, core::Point p2,
                        core::Point p3, double t) {
    const double u = 1.0 - t;
    return core::Point{
        p0.x * u * u * u + p1.x * 3.0 * u * u * t +
            p2.x * 3.0 * u * t * t + p3.x * t * t * t,
        p0.y * u * u * u + p1.y * 3.0 * u * u * t +
            p2.y * 3.0 * u * t * t + p3.y * t * t * t};
  };
  for (const auto& contour : candidate->contours) {
    if (contour.anchors.empty()) continue;
    renderer::PencilPreviewOverlay preview;
    preview.closed = contour.closed;
    preview.points.push_back(core::transform_point(
        *world, contour.anchors.front().position));
    preview.nodes.reserve(contour.anchors.size());
    for (const auto& anchor : contour.anchors)
      preview.nodes.push_back(core::transform_point(*world, anchor.position));
    for (std::size_t segment = 0; segment < contour.segments.size(); ++segment) {
      const auto& start = contour.anchors[segment];
      const auto& end = contour.anchors[(segment + 1) % contour.anchors.size()];
      const core::Point p0 = start.position;
      const core::Point p1 = start.outgoing
          ? core::Point{p0.x + start.outgoing->x, p0.y + start.outgoing->y} : p0;
      const core::Point p3 = end.position;
      const core::Point p2 = end.incoming
          ? core::Point{p3.x + end.incoming->x, p3.y + end.incoming->y} : p3;
      for (std::size_t step = 1; step <= 12; ++step)
        preview.points.push_back(core::transform_point(
            *world, cubic(p0, p1, p2, p3,
                          static_cast<double>(step) / 12.0)));
    }
    pencil_cleanup_preview_.push_back(std::move(preview));
  }
  if (!pencil_cleanup_preview_.empty()) pencil_cleanup_preview_owners_ = {owner};
  submit_scene();
}

void ProductCanvas::cancel_pencil_cleanup_preview() {
  if (pencil_cleanup_preview_.empty() && pencil_cleanup_preview_owners_.empty()) return;
  pencil_cleanup_preview_.clear();
  pencil_cleanup_preview_owners_.clear();
  submit_scene();
}

void ProductCanvas::apply_pencil_cleanup(double cleanup, std::optional<double> corner_angle) {
  pencil_cleanup_preview_.clear();
  pencil_cleanup_preview_owners_.clear();
  if (!editor_.session.selection().primary) {
    failed_(QStringLiteral("Select one path to clean up"));
    return;
  }
  const auto world = editor_.session.document().world_matrix(*editor_.session.selection().primary);
  const auto projection = current_projection();
  if (!world || !std::isfinite(projection.scale) || projection.scale <= 0.0) {
    failed_(QStringLiteral("The selected path cannot be cleaned up"));
    return;
  }
  const core::AffineTransform world_to_view = projection.world_to_view_transform();
  const auto result = editor_.pencil.cleanup_pencil_path(
      *editor_.session.selection().primary, cleanup,
      core::compose(world_to_view, *world), corner_angle);
  if (!result.ok) failed_(QString::fromStdString(result.message));
  const auto& point = editor_.session.primary_path_component();
  if (point) selected_path_component_ = PathComponentHit{point->contour, point->anchor, point->component};
  else selected_path_component_.reset();
  submit_scene_and_overlays();
  changed_();
}

void ProductCanvas::cancel_pencil_tool_state() {
  knife_tool_active_ = false;
  blob_brush_tool_active_ = false;
  if (twirl_gesture_) { twirl_pointer({}, {}, 3); releaseMouse(); }
  twirl_resize_.reset();
  twirl_tool_active_ = false;
  stroke_width_tool_active_ = false;
  if (stroke_width_drag_) cancel_stroke_width_drag();
  if (!pencil_tool_active_ && !pencil_gesture_active_) return;
  if (pencil_gesture_active_) cancel_pencil_stroke();
  pencil_tablet_gesture_ = false;
  pencil_tool_active_ = false;
  pencil_preview_world_.clear();
  pencil_cleanup_preview_.clear();
  pencil_cleanup_preview_owners_.clear();
  pencil_window_view_.clear();
  (void)editor_.pencil.deactivate_pencil();
}

void ProductCanvas::tabletEvent(QTabletEvent* event) {
  static const bool trace_pen = qEnvironmentVariableIsSet("VECTO_TABLET_CAPTURE_TRACE");
  if (trace_pen && paint_field_tool_active_)
    qInfo() << "[paint-tablet]" << event->type() << "position" << event->position()
            << "pressure" << event->pressure() << "tilt-degrees" << QPointF(event->xTilt(), event->yTilt())
            << "device" << event->pointingDevice() << "painting" << paint_field_gesture_.has_value();
  if (freeform_gesture_) {
    pointer_view_ = event->position();
    if (event->type() == QEvent::TabletMove) {
      if (freeform_gesture_->color) freeform_color_mode(event->modifiers(), event->position());
      freeform_updates_.offer(event->position());
    } else if (freeform_gesture_->color) {
      if ((event->type() == QEvent::TabletPress || event->type() == QEvent::TabletRelease) &&
          event->button() == Qt::LeftButton) {
        freeform_gesture_->sample_pressed = event->type() == QEvent::TabletPress;
        sync_color_key_sampling(event->position());
      }
    } else if (event->type() == QEvent::TabletRelease) {
      finish_freeform_gesture(event->position());
    }
    event->accept(); return;
  }
  if (event->type() == QEvent::TabletPress && event->button() == Qt::LeftButton &&
      begin_freeform_pointer(event->position(), event->modifiers())) { event->accept(); return; }
  if (event->type()==QEvent::TabletPress) {
    const bool handled=spatial_viewport_pen_click_duplicate(event->position(),event->button()) ||
        spatial_viewport_press(event->position(),event->button(),event->modifiers());
    if (handled) { event->accept(); return; }
  }
  if (spatial_view_drag_ || spatial_move_drag_) {
    if (event->type()==QEvent::TabletMove) spatial_widget_updates_.offer(event->position());
    else if (event->type()==QEvent::TabletRelease) end_spatial_viewport_gesture(event->position());
    event->accept(); return;
  }
  // A stylus side button is a tablet event, not necessarily a synthesized mouse
  // event. Resolve navigation before either Pen or Pencil consumes the contact.
  if (camera_navigation_mode_!=CameraNavigationMode::edit) {
    if (event->type()==QEvent::TabletPress) {
      const auto trigger = hotkey_mouse_trigger(event->button());
      const bool pan = hotkeys().gesture("CameraPan", trigger, event->modifiers(), navigation_held_keys_);
      if (pan || hotkeys().gesture("CameraLook", trigger, event->modifiers(), navigation_held_keys_))
        (void)begin_spatial_navigation(event->position(),event->button(),pan);
    }
    else if (event->type()==QEvent::TabletMove && spatial_drag_) {
      navigation_latest_ = event->position(); navigation_stylus_motion_ = true;
      spatial_updates_.offer(event->position());
    }
    else if (event->type()==QEvent::TabletRelease && spatial_drag_ && event->button()==spatial_drag_->button)
      end_spatial_navigation(event->position());
    event->accept(); return;
  }
  if (rotate_gesture_.tablet(event)) return;
  if (event->type() == QEvent::TabletPress && hotkeys().gesture("CanvasPan",
      hotkey_mouse_trigger(event->button()), event->modifiers(), navigation_held_keys_)) {
    pan_button_ = event->button();
    begin_pan(event->position());
    event->accept();
    return;
  }
  if (event->type() == QEvent::TabletRelease && panning_ && event->button() == pan_button_) {
    end_pan(event->buttons().testFlag(Qt::LeftButton), event->position());
    event->accept();
    return;
  }
  if (event->type() == QEvent::TabletMove && panning_) {
    if (event->buttons().testFlag(pan_button_)) {
      navigation_latest_ = event->position(); navigation_stylus_motion_ = true;
      pan_updates_.offer(event->position());
    } else end_pan(false, event->position());
    event->accept();
    return;
  }
  const bool pressure_available = event->pointingDevice() &&
      // Pixel Select treats pen contact as geometry; pressure is a paint setting.
      event->pointingDevice()->capabilities().testFlag(
          QInputDevice::Capability::Pressure);
  // Pixel Select ignores pressure: Qt's synthesized mouse events drive it, which keeps
  // double-click polygon closing and runs its menu outside Qt's tablet bookkeeping.
  if (pixel_selection_tool_active_ || fill_tool_active_ || pixel_move_active() || pixel_transform_active()) {
    // Magnetic Lasso narrows its edge Width with pen pressure.
    const bool touching = event->type() != QEvent::TabletRelease && event->pressure() > 0.0;
    pixel_pen_pressure_ = pressure_available && touching ? std::optional{event->pressure()} : std::nullopt;
    event->ignore();
    return;
  }
  if (paint_field_tool_active_) {
    // Hovering with the eraser end already shows the eraser's size.
    set_paint_field_eraser_end(event->pointerType() == QPointingDevice::PointerType::Eraser);
    if (pressure_available) paint_pen_seen_ = std::chrono::steady_clock::now();
    // Record contact pressure and tilt; the synthesized mouse events drive the stroke.
    if (event->type() != QEvent::TabletRelease && event->pressure() > 0.0) {
      paint_field_pressure_ = pressure_available ? std::optional{event->pressure()} : std::nullopt;
      capture_pen_orientation(*event);
      // The driver's mouse press came first: the stroke's held first sample can go now.
      if (paint_field_pressure_) release_held_pen_sample();
    }
    event->ignore();
    return;
  }
  if (!pencil_tool_active_) {
    QWidget::tabletEvent(event);
    return;
  }
  const bool contact = event->pressure() > 0.0;
  capture_pen_orientation(*event);
  if (event->type() == QEvent::TabletPress && event->button() == Qt::LeftButton && contact) {
    // The synthesized mouse press runs the canvas's full press routing (component
    // drags, move shortcut, navigation, ...) and begins the stroke with this pressure.
    pencil_tablet_press_ = std::pair{event->pressure(), pressure_available};
    event->ignore();
    return;
  }
  if (event->type() == QEvent::TabletMove && pencil_tablet_gesture_) {
    // A zero-pressure move can precede TabletRelease. It is hover, not a
    // pressure-unavailable drawing sample (which would be normalized to 1).
    if (contact)
      append_pencil_sample(event->position(), event->pressure(), pressure_available);
    event->accept();
    return;
  }
  if (event->type() == QEvent::TabletRelease && event->button() == Qt::LeftButton && pencil_tablet_gesture_) {
    // Release may lose pressure/capability metadata. Preserve the last contact
    // pressure at its final position instead of appending a full-pressure tip.
    finish_pencil_stroke(event->position(),
        pressure_available && contact ? event->pressure() : pencil_last_pressure_,
        pencil_pressure_available_);
    pencil_tablet_gesture_ = false;
    releaseMouse();
    // The stroke began from a synthesized mouse press; let Qt synthesize its release.
    pencil_tablet_release_ = true;
    event->ignore();
    return;
  }
  // Pen hover is intentionally non-drawing. Side buttons and other presses fall
  // back to the mouse path (context menu, Shape Builder confirm, navigation).
  if (event->type() == QEvent::TabletMove && event->buttons() == Qt::NoButton) {
    // Pen hover sends no mouse moves; the Blob Brush ring follows the pen.
    if (blob_brush_tool_active_) {
      pointer_view_ = event->position();
      if (!point_cloud_hover_timer_.isActive()) point_cloud_hover_timer_.start();
    }
    event->accept();
  } else {
    event->ignore();
  }
}

}  // namespace vecto::ui::windows
