#include "fcurve_canvas.hpp"
#include "curve_presets.hpp"
#include "hotkey_preferences.hpp"
#include "curve_tangent_controls.hpp"
#include "ui/field_menu_command.hpp"
#include <tuple>
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/timeline_commands.hpp"
#include "vecto/core/motion_commands.hpp"
#include "ui_icons.hpp"
#include "../system_cursor.hpp"

namespace vecto::ui::windows {

void FCurveCanvas::mousePressEvent(QMouseEvent* event) {
  setFocus(Qt::MouseFocusReason);
  pointer_updates_.begin_gesture();
  pointer_moved_ = false;
  origin_ = last_ = event->position();
  drag_value_min_ = value_min_; drag_value_span_ = value_span_;
  // Held 2 zooms time and values; held 3 zooms time only.
  const bool held_left = event->button() == Qt::LeftButton && navigation_key_;
  const bool time_zoom = held_left &&
      navigation_key_ == hotkeys().binding(QStringLiteral("NavigateKeyOrbit")).key;
  if ((event->button() == Qt::RightButton && event->modifiers().testFlag(Qt::AltModifier)) || time_zoom ||
      (held_left && navigation_key_ == hotkeys().binding(QStringLiteral("NavigateKeyDolly")).key)) {
    zooming_ = true; zoom_time_only_ = time_zoom; pan_frame_ = frame_min_; pan_value_ = value_min_;
    pan_frame_span_ = frame_span_; pan_value_span_ = value_span_; grabMouse(); return;
  }
  if (event->button() == Qt::MiddleButton ||
      (event->button() == Qt::LeftButton && navigation_key_ &&
       navigation_key_ == hotkeys().binding(QStringLiteral("NavigateKeyPan")).key)) {
    panning_ = true; pan_frame_ = frame_min_; pan_value_ = value_min_;
    grabMouse(); return;
  }
  if (event->button() != Qt::LeftButton) return;
  if (playheadLabelRect().contains(origin_)) { begin_scrub(origin_, true); return; }
  if (origin_.y() < plotRect().top() && origin_.x() >= plotRect().left()) {
    begin_scrub(origin_, false); scrub(origin_); return;
  }
  if (editor_.session.transaction_active()) return;
  if ((move_shortcut_held_ || move_mode_) && plotRect().contains(origin_) &&
      !editor_.timeline.timeline_selection().keys.empty()) {
    // A held Move starts at the pointer, not the key under it. Keep the selection.
    move_shortcut_used_ = true;
    pending_key_ = true; tangent_ = toggle_click_ = false;
    duplicate_ = event->modifiers().testFlag(Qt::ControlModifier);
    grabMouse(); return;
  }
  std::optional<core::TrackKeyRef> hit;
  for (const auto& curve : curves_)
    for (const auto& key : curve.track.keys) {
      const auto p = graphPoint(key.frame, std::get<double>(key.value));
      if (QLineF(p, origin_).length() <= 8) hit = core::TrackKeyRef{curve.track.id, key.id};
    }
  if (hit) {
    toggle_click_ = selected(*hit) && event->modifiers().testFlag(Qt::ControlModifier);
    const auto mods = event->modifiers();
    if (mods.testFlag(Qt::ShiftModifier) && editor_.timeline.timeline_selection().primary_key &&
        editor_.timeline.timeline_selection().primary_key->track == hit->track) {
      const auto* t = editor_.session.document().find_container_animation_track(hit->track);
      const auto a = std::ranges::find(t->keys, editor_.timeline.timeline_selection().primary_key->key,
                                        &core::AnimationKey::id);
      const auto b = std::ranges::find(t->keys, hit->key, &core::AnimationKey::id);
      std::vector<core::TrackKeyRef> range;
      if (a != t->keys.end() && b != t->keys.end())
        for (auto it = std::min(a, b); it <= std::max(a, b); ++it) range.push_back({t->id, it->id});
      for (const auto& ref : range) (void)editor_.timeline.select_timeline_key(ref, core::SelectionGesture::add);
    } else if (!selected(*hit)) {
      const auto result = editor_.timeline.select_timeline_key(*hit,
          mods.testFlag(Qt::ControlModifier) ? core::SelectionGesture::add : core::SelectionGesture::replace);
      if (!result.ok) { command_(result); return; }
    }
    drag_key_ = *hit;
    pending_key_ = selected(*hit);
    tangent_ = false;
    duplicate_ = mods.testFlag(Qt::ControlModifier);
    // Refresh can replace curve copies, so hold only stable IDs across callbacks.
    command_({true, {}});
    if (pending_key_) grabMouse();
    return;
  }
  if (begin_motion_handle(origin_)) return;
  for (const auto& curve : curves_) {
    for (std::size_t i = 0; i < curve.track.keys.size(); ++i) {
      const auto& key = curve.track.keys[i];
      const core::TrackKeyRef ref{curve.track.id, key.id};
      if (!selected(ref)) continue;
      for (const bool incoming : {true, false}) {
        if (!tangent_visible(curve.track, i, incoming) ||
            QLineF(origin_, handle_point(curve.track, i, incoming)).length() > 8) continue;
        drag_key_ = ref; incoming_ = incoming; tangent_ = pending_key_ = true;
        key_origin_ = {static_cast<double>(key.frame), std::get<double>(key.value)};
        tangent_mode_ = key.tangents.mode == core::AnimationTangentMode::broken
            ? core::AnimationTangentMode::broken : core::AnimationTangentMode::unified;
        tangent_span_ = incoming ? key.frame - static_cast<double>(curve.track.keys[i - 1].frame)
                                 : static_cast<double>(curve.track.keys[i + 1].frame) - key.frame;
        tangent_slope_ = core::animation_key_slope(curve.track, i, incoming);
        tangent_vector_ = tangent_point(curve.track, i, incoming) - graphPoint(key_origin_.x(), key_origin_.y());
        grabMouse(); return;
      }
    }
  }
  if (event->modifiers().testFlag(Qt::ControlModifier)) {
    if (const auto track = curve_at(origin_)) {
      const double pointer_frame = graphValue(origin_).x();
      const double frame = std::clamp(event->modifiers().testFlag(Qt::AltModifier)
          ? pointer_frame : std::round(pointer_frame), -1e9, 1e9);
      command_(editor_.timeline.insert_curve_key(*track, frame)); return;
    }
  }
  if (playhead_line_hit(origin_)) { begin_scrub(origin_, true); return; }
  marquee_ = true;
  additive_ = event->modifiers().testFlag(Qt::ShiftModifier) ||
              event->modifiers().testFlag(Qt::ControlModifier);
  grabMouse(); update();
}

void FCurveCanvas::mouseMoveEvent(QMouseEvent* event) {
  if (editing_ || pending_key_ || scrubbing_ || panning_ || zooming_) {
    if (!begin_key_drag(event->position())) return;
    pointer_moved_ |= event->position() != origin_;
    pointer_modifiers_ = event->modifiers();
    last_ = event->position();
    pointer_updates_.offer(last_);
    event->accept();
    return;
  }
  apply_pointer(event->position(), event->modifiers());
}

bool FCurveCanvas::begin_key_drag(QPointF point) {
  if (!pending_key_ || editing_ || QLineF(origin_, point).length() < QApplication::startDragDistance())
    return true;
  const auto result = editor_.timeline.begin_key_transaction(tangent_ ? "Edit Tangents" :
                                                    duplicate_ ? "Duplicate Keys" : "Move Keys");
  if (!result.ok) { pending_key_ = false; command_(result); return false; }
  editing_ = true;
  // Capture the gesture selection before deferred previews can refresh the UI.
  const auto& keys = editor_.timeline.timeline_selection().keys;
  position_tangent_selection_ = tangent_ && !keys.empty() &&
      std::ranges::all_of(keys, [&](const auto& ref) {
        const auto* track = editor_.session.document().find_container_animation_track(ref.track);
        return track && (track->property == core::kTransformPositionX ||
                         track->property == core::kTransformPositionY);
      });
  return true;
}

void FCurveCanvas::apply_pointer(QPointF point, Qt::KeyboardModifiers modifiers) {
  last_ = point;
  if (motion_drag_) { move_motion_handle(last_); return; }
  const bool over_motion = !editing_ && motion_tooltip(last_);
  if (zooming_) {
    const double factor = std::exp((last_.x() - origin_.x()) * -0.006);
    // The frame and value under the pressed point stay in place.
    const auto plot = plotRect();
    const double anchor_x = std::clamp((origin_.x() - plot.left()) / plot.width(), 0.0, 1.0);
    const double anchor_y = std::clamp((plot.bottom() - origin_.y()) / plot.height(), 0.0, 1.0);
    frame_span_ = std::clamp(pan_frame_span_ * factor, 1e-5, 2.0e9);
    frame_min_ = pan_frame_ + (pan_frame_span_ - frame_span_) * anchor_x;
    if (!zoom_time_only_) {
      value_span_ = std::clamp(pan_value_span_ * factor, 0.0001, 2.0e12);
      value_min_ = pan_value_ + (pan_value_span_ - value_span_) * anchor_y;
    }
    rebuild_paths(); return;
  }
  if (panning_) {
    frame_min_ = pan_frame_ - (last_.x() - origin_.x()) / plotRect().width() * frame_span_;
    value_min_ = pan_value_ + (last_.y() - origin_.y()) / plotRect().height() * value_span_;
    rebuild_paths(); return;
  }
  if (scrubbing_) { scrub(last_); return; }
  if (marquee_) { update(); return; }
  if (!begin_key_drag(last_)) return;
  if (!editing_) {
    if (move_shortcut_held_ || move_mode_) { setCursor(system_cursor(Qt::SizeAllCursor)); return; }
    if (over_motion) return;
    if (playheadLabelRect().contains(last_) || playhead_line_hit(last_)) setCursor(system_cursor(Qt::SizeHorCursor));
    else if (modifiers.testFlag(Qt::ControlModifier) && curve_at(last_)) setCursor(system_cursor(Qt::CrossCursor));
    else unsetCursor();
    return;
  }
  if (tangent_) {
    const auto mods = modifiers;
    const bool length_only = mods.testFlag(Qt::ControlModifier);
    const double length = std::hypot(tangent_vector_.x(), tangent_vector_.y());
    QPointF direction = tangent_vector_;
    if (length < 0.001) {
      const double sign = incoming_ ? -1.0 : 1.0;
      direction = drag_graph_point(key_origin_.x() + sign, key_origin_.y() + sign * tangent_slope_) -
                  drag_graph_point(key_origin_.x(), key_origin_.y());
    }
    const auto vector = constrained_tangent_vector(tangent_vector_, tangent_vector_ + last_ - origin_, direction, mods);
    const auto at = drag_graph_value(drag_graph_point(key_origin_.x(), key_origin_.y()) + vector) - key_origin_;
    const double reach = std::clamp(incoming_ ? -at.x() : at.x(), 0.0, tangent_span_);
    const double slope = std::abs(at.x()) > 0.000001
        ? std::clamp(at.y() / at.x(), -1.0e9, 1.0e9) : tangent_slope_;
    const auto mode = mods.testFlag(Qt::ShiftModifier)
        ? core::AnimationTangentMode::broken : tangent_mode_;
    const QScopedValueRollback preview_scope(streaming_position_tangents_, position_tangent_selection_);
    command_(editor_.timeline.stream_selected_key_tangents(mode,
        incoming_ && !length_only ? std::optional{slope} : std::nullopt,
        !incoming_ && !length_only ? std::optional{slope} : std::nullopt,
        incoming_ ? std::optional{reach / tangent_span_} : std::nullopt,
        incoming_ ? std::nullopt : std::optional{reach / tangent_span_},
        incoming_ ? std::optional{core::Point{reach / tangent_span_, at.y()}} : std::nullopt,
        incoming_ ? std::nullopt : std::optional{core::Point{reach / tangent_span_, at.y()}}));
  } else {
    QPointF delta = drag_graph_value(last_) - drag_graph_value(origin_);
    if (modifiers.testFlag(Qt::ShiftModifier)) {
      if (std::abs(last_.x() - origin_.x()) >= std::abs(last_.y() - origin_.y())) delta.setY(0);
      else delta.setX(0);
    }
    const double frames = std::clamp(modifiers.testFlag(Qt::AltModifier) ? delta.x() : std::round(delta.x()), -1.0e9, 1.0e9);
    command_(editor_.timeline.stream_selected_key_transform(frames, delta.y(), duplicate_));
  }
}

void FCurveCanvas::mouseReleaseEvent(QMouseEvent* event) {
  if (!panning_ && !zooming_ && event->button() != Qt::LeftButton) return;
  QPointer<FCurveCanvas> guard(this);
  if ((editing_ || pending_key_ || scrubbing_ || panning_ || zooming_) &&
      (pointer_moved_ || event->position() != origin_)) {
    pointer_modifiers_ = event->modifiers();
    pointer_updates_.flush(event->position());
    if (!guard) return;
  }
  pointer_updates_.discard();
  if (panning_ || zooming_) { panning_ = zooming_ = false; releaseMouse(); return; }
  if (editing_) {
    motion_drag_.reset(); motion_track_.reset();
    editing_ = pending_key_ = false;
    releaseMouse();
    command_(editor_.session.commit_transaction());
    if (!guard) return;
    if (tangent_ && expand_vertical_view()) rebuild_paths();
  } else if (marquee_) {
    const QRectF area = QRectF(origin_, event->position()).normalized();
    std::vector<core::TrackKeyRef> refs;
    for (const auto& curve : curves_)
      for (const auto& key : curve.track.keys)
        if (area.contains(graphPoint(key.frame, std::get<double>(key.value))))
          refs.push_back({curve.track.id, key.id});
    bool first = !additive_;
    for (const auto& ref : refs) {
      (void)editor_.timeline.select_timeline_key(ref, first ? core::SelectionGesture::replace : core::SelectionGesture::add);
      first = false;
    }
    if (refs.empty() && !additive_ && !editor_.timeline.timeline_selection().tracks.empty()) {
      const auto track = editor_.timeline.timeline_selection().tracks.front();
      (void)editor_.timeline.select_timeline_track(track);
    }
    marquee_ = false; releaseMouse(); command_({true, {}});
    if (!guard) return;
  }
  if (pending_key_ && !tangent_ && toggle_click_)
    command_(editor_.timeline.select_timeline_key(drag_key_, core::SelectionGesture::toggle));
  if (!guard) return;
  pending_key_ = scrubbing_ = toggle_click_ = false;
  if (mouseGrabber() == this) releaseMouse();
}

void FCurveCanvas::wheelEvent(QWheelEvent* event) {
  if (editing_) return;
  const auto anchor = graphValue(event->position());
  const auto r = plotRect();
  const double factor = std::pow(1.0015, -event->angleDelta().y());
  if (!event->modifiers().testFlag(Qt::ControlModifier)) {
    frame_span_ = std::clamp(frame_span_ * factor, 1e-5, 2.0e9);
    frame_min_ = anchor.x() - (event->position().x() - r.left()) / r.width() * frame_span_;
  }
  if (!event->modifiers().testFlag(Qt::ShiftModifier)) {
    value_span_ = std::clamp(value_span_ * factor, 0.0001, 2.0e12);
    value_min_ = anchor.y() - (r.bottom() - event->position().y()) / r.height() * value_span_;
  }
  rebuild_paths(); event->accept();
}

void FCurveCanvas::keyPressEvent(QKeyEvent* event) {
  if (event->key() == Qt::Key_Escape) { cancelGesture(); event->accept(); return; }
  if (handle_tool_shortcut(event)) return;
  if (event->key() == Qt::Key_Shift && editing_ && !tangent_) {
    pointer_modifiers_ = event->modifiers(); pointer_modifiers_.setFlag(Qt::ShiftModifier, true);
    pointer_updates_.flush(last_); event->accept(); return;
  }
  if (editing_) { event->accept(); return; }
  if (handle_curve_shortcut(event)) return;
  if (event->matches(QKeySequence::SelectAll)) {
    std::vector<core::TrackKeyRef> refs;
    for (const auto& curve : curves_)
      for (const auto& key : curve.track.keys) refs.push_back({curve.track.id, key.id});
    for (std::size_t i = 0; i < refs.size(); ++i)
      (void)editor_.timeline.select_timeline_key(refs[i], i == 0 ? core::SelectionGesture::replace : core::SelectionGesture::add);
    command_({true, {}}); return;
  }
  if (event->key() == Qt::Key_BracketLeft || event->key() == Qt::Key_BracketRight) {
    std::vector<core::TrackKeyRef> refs;
    for (const auto& curve : curves_)
      for (const auto& key : curve.track.keys) refs.push_back({curve.track.id, key.id});
    if (refs.empty()) return;
    auto found = editor_.timeline.timeline_selection().primary_key
        ? std::ranges::find(refs, *editor_.timeline.timeline_selection().primary_key) : refs.end();
    const auto index = found == refs.end() ? 0 :
        (static_cast<std::size_t>(found - refs.begin()) + refs.size() +
         (event->key() == Qt::Key_BracketLeft ? -1 : 1)) % refs.size();
    command_(editor_.timeline.select_timeline_key(refs[index], event->modifiers().testFlag(Qt::ShiftModifier)
        ? core::SelectionGesture::add : core::SelectionGesture::replace));
    return;
  }
  if (event->key() == Qt::Key_Delete || event->key() == Qt::Key_Backspace) {
    command_(editor_.timeline.delete_selected_keys()); return;
  }
  if (event->matches(QKeySequence::Undo)) { command_(editor_.session.undo()); return; }
  if (event->matches(QKeySequence::Redo)) { command_(editor_.session.redo()); return; }
  const bool horizontal = event->key() == Qt::Key_Left || event->key() == Qt::Key_Right;
  const bool vertical = event->key() == Qt::Key_Up || event->key() == Qt::Key_Down;
  if (horizontal || vertical) {
    const int sign = event->key() == Qt::Key_Left || event->key() == Qt::Key_Down ? -1 : 1;
    const int step = event->modifiers().testFlag(Qt::ShiftModifier) ? 10 : 1;
    if (editor_.timeline.timeline_selection().keys.empty()) {
      command_(editor_.timeline.step_frame(sign * step)); return;
    }
    auto result = editor_.timeline.begin_key_transaction("Nudge Keys");
    if (result.ok) {
      result = editor_.timeline.stream_selected_key_transform(horizontal ? sign * step : 0,
                                                     vertical ? sign * step : 0);
      if (result.ok) result = editor_.session.commit_transaction();
      else (void)editor_.session.cancel_transaction();
    }
    command_(result); return;
  }
  if (event->key() == Qt::Key_Space) {
    command_(editor_.timeline.set_playing(!editor_.timeline.playing())); return;
  }
  event->accept();
}

bool FCurveCanvas::focusNextPrevChild(bool next) {
  if (toggleMode) { toggleMode(); return true; }
  return QWidget::focusNextPrevChild(next);
}

bool FCurveCanvas::playhead_line_hit(QPointF point) const {
  return plotRect().contains(point) &&
      std::abs(point.x() - graphPoint(editor_.timeline.current_edit_frame(), 0).x()) <= 6;
}

void FCurveCanvas::begin_scrub(QPointF point, bool preserve_offset) {
  if (editor_.session.transaction_active()) return;
  scrub_start_frame_ = editor_.timeline.current_frame();
  scrub_offset_ = preserve_offset ? graphValue(point).x() - editor_.timeline.current_edit_frame() : 0.0;
  scrubbing_ = true; setCursor(system_cursor(Qt::SizeHorCursor)); grabMouse();
}

std::optional<core::Uuid> FCurveCanvas::curve_at(QPointF point) const {
  if (!plotRect().contains(point)) return {};
  const double frame = graphValue(point).x();
  double distance = std::numeric_limits<double>::infinity();
  std::optional<core::Uuid> hit;
  for (const auto& curve : curves_) {
    if (!curve.track.enabled || curve.track.keys.size() < 2 ||
        frame <= curve.track.keys.front().frame || frame >= curve.track.keys.back().frame) continue;
    // Tangent previews rebuild geometry without picking curves. Stroke only
    // on demand, then retain it for subsequent Ctrl-hover/insertion queries.
    if (!curve.hit_path) {
      QPainterPathStroker stroke; stroke.setWidth(14);
      curve.hit_path = stroke.createStroke(curve.visible_path);
    }
    if (!curve.hit_path->contains(point)) continue;
    const auto sampled = core::sample_track(curve.track, frame);
    if (!sampled) continue;
    const double dy = std::abs(graphPoint(frame, std::get<double>(*sampled)).y() - point.y());
    if (dy < distance) { distance = dy; hit = curve.track.id; }
  }
  return hit;
}

void FCurveCanvas::scrub(QPointF p) {
  // In Edit Source the graph shows the clip's own frames; the scene playhead goes where that frame plays.
  const auto frame = editor_.timeline.scene_frame_for_edit(
      static_cast<std::int32_t>(std::round(graphValue(p).x() - scrub_offset_)));
  if (frame == editor_.timeline.current_frame()) return;
  if (scrubFrame) scrubFrame(frame);
  else command_(editor_.timeline.set_current_frame(frame));
}

void FCurveCanvas::append_motion_bake_action(QMenu* menu, std::vector<core::TrackKeyRef> intervals, const MotionMenuGuard& valid, bool all) {
  menu->addSeparator();
  auto* action = menu->addAction(all ? QStringLiteral("Bake Selected Motion to Editable Keys…") : QStringLiteral("Bake Interval to Editable Keys…"),
      [this, intervals = std::move(intervals), valid] {
        if (!valid()) return;
        show_motion_bake(editor_, editor_.motion.make_motion_bake_request(intervals, true), [this](const core::ActionResult& result) {
          command_(result); if (result.ok) frameAll();
        }, this);
      });
  action->setObjectName(all ? QStringLiteral("fcurveBakeSelectedMotion") : QStringLiteral("fcurveBakeMotion"));
  action->setToolTip(QStringLiteral("Prepare editable subframe keys at motion features, with bounded spline approximation between them. Review both profiles and connected tails before applying."));
}

QString FCurveCanvas::motion_handle_name(const MotionHandle& h) const {
  const QStringList names{QStringLiteral("Departure influence"), QStringLiteral("Arrival influence"),
      QStringLiteral("Peak / amplitude"), QStringLiteral("Rebound spacing"), QStringLiteral("Tail end"),
      QStringLiteral("Outgoing section end"), QStringLiteral("Incoming section start")};
  const bool accent = h.kind == 2 && (h.procedure.family == core::MotionFamily::recoil || h.procedure.family == core::MotionFamily::double_hit);
  return (h.departure ? QStringLiteral("Outgoing · ") : QStringLiteral("Incoming · ")) +
      (accent ? QStringLiteral("Accent depth") : names[h.kind]);
}

void FCurveCanvas::populate_motion_menu(QMenu* menu, const MotionHandle& h, const MotionMenuGuard& valid) {
  menu->addSection(motion_handle_name(h));
  const auto apply = [this, h, valid](core::AnimationProcedure p) {
    if (!valid()) return;
    auto result = editor_.timeline.begin_key_transaction("Adjust Procedural Motion");
    if (result.ok) {
      result = editor_.motion.stream_key_procedure(h.ref, p, h.departure);
      if (result.ok) result = editor_.session.commit_transaction();
      else (void)editor_.session.cancel_transaction();
    }
    command_(result);
  };
  if (h.kind >= 5) {
    const auto apply_connection = [this, h, valid](double value) {
      if (!valid()) return;
      auto c = h.connection;
      if (h.kind == 5) c.left = std::clamp(value, .05, c.right - core::kMotionConnectionGap);
      else c.right = std::clamp(value, c.left + core::kMotionConnectionGap, .95);
      auto result = editor_.timeline.begin_key_transaction("Adjust Motion Handoff");
      if (result.ok) {
        result = editor_.motion.stream_motion_connection(h.ref, c);
        if (result.ok) result = editor_.session.commit_transaction();
        else (void)editor_.session.cancel_transaction();
      }
      command_(result);
    };
    menu->addAction(QStringLiteral("Reset to Default"), [h, apply_connection] {
      apply_connection(h.kind == 5 ? core::AnimationMotionConnection{}.left : core::AnimationMotionConnection{}.right);
    });
    const double at = h.kind == 5 ? h.connection.left : h.connection.right;
    menu->addSection(QStringLiteral("Position: %1%").arg(at * 100, 0, 'f', 3));
    for (const double step : {.01, .001}) for (const int sign : {-1, 1}) {
      const auto label = (sign < 0 ? QStringLiteral("Earlier") : QStringLiteral("Later")) +
          (step == .001 ? QStringLiteral(" (fine)") : QString{});
      menu->addAction(label, [at, step, sign, apply_connection] { apply_connection(at + sign * step); });
    }
    append_motion_bake_action(menu, {h.ref}, valid);
    return;
  }
  menu->addAction(QStringLiteral("Reset to Default"), [h, apply] {
    auto p = h.procedure; const core::AnimationProcedure defaults;
    switch (h.kind) {
      case 0: p.departure = std::clamp(defaults.departure, .01, .98 - p.arrival); break;
      case 1: p.arrival = std::clamp(defaults.arrival, .01, .98 - p.departure); break;
      case 2:
        p.amount = defaults.amount;
        if (core::elastic_return_crossing(p)) p.peak_time = defaults.peak_time;
        break;
      case 3: p.oscillations = defaults.oscillations; break;
      case 4: p.tail = defaults.tail; break;
      default: return;
    }
    apply(p);
  })->setToolTip(QStringLiteral("Reset only this handle; retain the other shape settings and opposite endpoint profile."));
  const auto field = [h, apply](QMenu* parent, QString label, double core::AnimationProcedure::*member,
      double step, double low, double high, bool percent = false) {
    const double value = h.procedure.*member;
    auto* submenu = parent->addMenu(label + QStringLiteral(": %1%2").arg(value * (percent ? 100 : 1), 0, 'f', 3)
        .arg(percent ? QStringLiteral("%") : QString{}));
    submenu->addAction(QStringLiteral("Reset to Default"), [=] {
      auto p = h.procedure; p.*member = std::clamp(core::AnimationProcedure{}.*member, low, high); apply(p);
    });
    for (const double scale : {1.0, .1}) for (const int sign : {-1, 1}) {
      const auto action = (sign < 0 ? QStringLiteral("Decrease") : QStringLiteral("Increase")) +
          (scale == .1 ? QStringLiteral(" (fine)") : QString{});
      submenu->addAction(action, [=] {
        auto p = h.procedure; p.*member = std::clamp(value + sign * step * scale, low, high); apply(p);
      })->setToolTip(QStringLiteral("Step: %1%2").arg(step * scale * (percent ? 100 : 1), 0, 'g', 6)
          .arg(percent ? QStringLiteral("%") : QString{}));
    }
  };
  const auto influence = [&](QMenu* parent, bool departure) {
    field(parent, departure ? QStringLiteral("Departure influence") : QStringLiteral("Arrival influence"),
        departure ? &core::AnimationProcedure::departure : &core::AnimationProcedure::arrival,
        .01, .01, .98 - (departure ? h.procedure.arrival : h.procedure.departure), true);
  };
  const auto amount = [&](QMenu* parent) { field(parent, QStringLiteral("Peak height"), &core::AnimationProcedure::amount, .1, 0, 3); };
  const auto frequency = [&](QMenu* parent) { field(parent, QStringLiteral("Oscillation frequency"), &core::AnimationProcedure::oscillations, .1, 1, 8); };
  const auto peak = [&](QMenu* parent) { field(parent, QStringLiteral("Peak time (source section)"), &core::AnimationProcedure::peak_time, .01, .1, .9, true); };
  const auto tail = [&](QMenu* parent) { field(parent, QStringLiteral("Tail duration × interval"), &core::AnimationProcedure::tail, .1, 0, 10); };
  if (h.kind < 2) influence(menu, h.kind == 0);
  if (h.kind == 2) { amount(menu); if (core::elastic_return_crossing(h.procedure)) peak(menu); }
  if (h.kind == 3) frequency(menu);
  if (h.kind == 4) tail(menu);
  // Keep parameters reachable when their feature is flat, clipped or dormant.
  auto* settings = menu->addMenu(QStringLiteral("Motion settings"));
  if (!core::elastic_return_crossing(h.procedure)) { influence(settings, true); influence(settings, false); }
  if (h.procedure.family == core::MotionFamily::elastic) frequency(settings);
  if (h.procedure.family == core::MotionFamily::elastic || h.procedure.family == core::MotionFamily::back ||
      h.procedure.family == core::MotionFamily::recoil || h.procedure.family == core::MotionFamily::double_hit) amount(settings);
  if (core::elastic_return_crossing(h.procedure)) {
    peak(settings); tail(settings);
    settings->addAction(h.procedure.tail > 0 ? QStringLiteral("Disable tail") : QStringLiteral("Enable tail"), [h, apply] {
      auto p = h.procedure; p.tail = p.tail > 0 ? 0 : core::AnimationProcedure{}.tail; apply(p);
    });
  }
  settings->addSeparator();
  settings->addAction(QStringLiteral("Reset Entire Motion"), [h, apply] {
    core::AnimationProcedure defaults;
    defaults.family = h.procedure.family; defaults.direction = h.procedure.direction;
    defaults.return_crossing = h.procedure.return_crossing; apply(defaults);
  });
  append_motion_bake_action(menu, {h.ref}, valid);
}

void FCurveCanvas::contextMenuEvent(QContextMenuEvent* event) {
  if (editor_.session.transaction_active()) return;
  if (editor_.motion.motion_audition_active()) { editor_.motion.end_motion_audition(); command_({true, {}}); }
  refresh(true);  // Never derive edits from a delayed display/candidate track copy.
  const auto handles = motion_handles();
  const bool dormant = std::ranges::any_of(editor_.timeline.timeline_selection().keys, [&](const core::TrackKeyRef& ref) {
    const auto* track = editor_.session.document().find_container_animation_track(ref.track);
    return track && track->value_type == core::AnimationValueType::number && !track->keys.empty() &&
        track->keys.back().id == ref.key && (track->keys.back().procedure || track->keys.back().departure_procedure);
  });
  const auto revision = editor_.session.document().mutation_revision(), session = editor_.session.document_session_generation();
  const auto selection = std::make_shared<const core::TimelineSelection>(editor_.timeline.timeline_selection());
  const auto owners = std::make_shared<const std::vector<core::Uuid>>(editor_.session.selection().ordered);
  const auto artboard = editor_.session.active_artboard_id();
  const MotionMenuGuard valid = [this, revision, session, selection, owners, artboard] {
    if (editor_.session.transaction_active() || revision != editor_.session.document().mutation_revision() ||
        session != editor_.session.document_session_generation() || *selection != editor_.timeline.timeline_selection() ||
        *owners != editor_.session.selection().ordered || artboard != editor_.session.active_artboard_id()) {
      command_({false, "Key context changed; reopen the menu."}); return false;
    }
    return true;
  };
  auto* menu = new QMenu(this); menu->setObjectName(QStringLiteral("fcurveMotionContext"));
  menu->setAttribute(Qt::WA_DeleteOnClose);
  const bool numeric_keys = !selection->keys.empty() && std::ranges::all_of(selection->keys, [this](const auto& ref) {
    const auto* track = editor_.session.document().find_container_animation_track(ref.track);
    return track && track->value_type == core::AnimationValueType::number;
  });
  for (const auto& [label, name, mode, symmetric] : {
      std::tuple{"Break Tangents", "fcurveBreakTangents", core::AnimationTangentMode::broken, false},
      std::tuple{"Link Tangents", "fcurveLinkTangents", core::AnimationTangentMode::unified, false},
      std::tuple{"Symmetrize Tangents", "fcurveSymmetrizeTangents", core::AnimationTangentMode::unified, true}}) {
    auto* action = menu->addAction(QString::fromLatin1(label));
    action->setObjectName(QString::fromLatin1(name)); action->setEnabled(numeric_keys);
    connect(action, &QAction::triggered, this, [this, valid, mode, symmetric] {
      ui::run_field_menu_command(this, this, [this, valid, mode, symmetric] {
        if (valid()) tangent_preset(mode, {}, {}, {}, {}, symmetric);
      });
    });
  }
  auto* presets = menu->addMenu(QStringLiteral("Presets"));
  presets->setObjectName(QStringLiteral("fcurvePresets"));
  presets->menuAction()->setObjectName(QStringLiteral("fcurvePresetsAction"));
  presets->setEnabled(numeric_keys && !core::procedural_transition_targets(
      editor_.session.document(), selection->keys).empty());
  presets->setToolTipsVisible(true);
  const auto add_preset = [this, presets, valid](const QString& label, std::optional<core::AnimationProcedure> procedure) {
    auto* action = presets->addAction(curve_preset_icon(procedure, devicePixelRatioF()), label);
    action->setToolTip(QStringLiteral("Apply to selected adjacent keys, or to the next key when one key is selected in a track."));
    if (procedure && procedure->family == core::MotionFamily::strong) {
      const auto id = QString::fromLatin1(procedure->direction == core::MotionDirection::in ? "timelineEaseIn" :
          procedure->direction == core::MotionDirection::out ? "timelineEaseOut" : "timelineEasyEase");
      action->setObjectName(id);
      action->setProperty("hotkeyId", id);
      action->setProperty("hotkeyBound", true);  // TimelineHotkeys owns keyboard routing.
      const auto description = hotkeys().commands().value(id).description;
      hotkeys().observe(action, [action, id, label, description] {
        const auto binding = hotkeys().binding(id);
        action->setText(label + (binding.empty() ? QString{} : '\t' + binding.text()));
        action->setToolTip(description + (binding.empty() ? QString{} : QStringLiteral(" · ") + binding.text()));
        action->setProperty("commandSearchShortcut", binding.empty() ? QString{} : binding.text());
      });
    }
    connect(action, &QAction::triggered, this, [this, valid, procedure] {
      ui::run_field_menu_command(this, this, [this, valid, procedure] {
        if (valid()) command_(editor_.motion.set_selected_curve_preset(procedure));
      });
    });
  };
  for (const auto& preset : curve_presets()) add_preset(QString::fromLatin1(preset.label), preset.procedure);
  menu->addSeparator();
  auto* mirror = menu->addAction(ui_icon(u"square-centerline-dashed-horizontal"),
      QStringLiteral("Mirror Selected Keyframes"), [this, valid] {
        if (valid()) command_(editor_.timeline.mirror_selected_keys());
      });
  mirror->setObjectName(QStringLiteral("fcurveMirrorKeysAction"));
  mirror->setEnabled(editor_.timeline.timeline_selection().keys.size() > 1);
  if (!handles.empty()) menu->addSeparator();
  const auto chosen = event->reason() == QContextMenuEvent::Keyboard ? std::optional<MotionHandle>{} : motion_handle_at(event->pos());
  if (chosen) populate_motion_menu(menu, *chosen, valid);
  else if (!handles.empty()) {
    std::vector<core::TrackKeyRef> intervals;
    std::set<std::pair<std::string, std::string>> seen;
    for (const auto& h : handles) {
      if (seen.emplace(h.ref.track.text(), h.ref.key.text()).second) intervals.push_back(h.ref);
      const auto* track = editor_.session.document().find_container_animation_track(h.ref.track);
      if (!track) continue;
      const auto owner = QString::fromStdString(std::string(editor_.session.document().name_of(track->owner)));
      const auto label = owner + QStringLiteral(" · ") + QString::fromStdString(track->property) + QStringLiteral(" · %1 → %2 · ")
          .arg(h.start_frame, 0, 'g', 15).arg(h.start_frame + h.span, 0, 'g', 15) + motion_handle_name(h);
      auto* submenu = menu->addMenu(label);
      submenu->setToolTip(QString::fromStdString(track->owner.text()));
      connect(submenu, &QMenu::aboutToShow, this, [this, submenu, h, valid] {
        if (submenu->actions().isEmpty()) populate_motion_menu(submenu, h, valid);
      });
    }
    append_motion_bake_action(menu, std::move(intervals), valid, true);
  }
  if (dormant) {
    if (!menu->actions().isEmpty()) menu->addSeparator();
    auto* clear = menu->addAction(QStringLiteral("Clear Dormant Motion"), [this, valid] {
      if (valid()) command_(editor_.motion.clear_selected_dormant_motion());
    });
    clear->setObjectName(QStringLiteral("fcurveClearDormantMotion"));
    clear->setToolTip(QStringLiteral("Remove both retained profiles from selected final keys only. Keep active incoming motion, keys, tangents and handoff settings. Undo restores the dormant profiles."));
  }
  menu->popup(mapToGlobal(event->reason() == QContextMenuEvent::Keyboard ? plotRect().center().toPoint() : event->pos()));
  event->accept();
}

}  // namespace vecto::ui::windows
