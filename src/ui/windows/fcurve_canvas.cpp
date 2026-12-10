#include "fcurve_canvas.hpp"
#include "hotkey_preferences.hpp"
#include "curve_tangent_controls.hpp"
#include "../system_cursor.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/timeline_commands.hpp"
#include "vecto/core/motion_commands.hpp"

namespace vecto::ui::windows {
namespace {
// Segments drawn outside the widget by more than this are culled from the painted path:
// beyond the plot clip (8 px), the 1.6 px pen and the 14 px hit-test stroke.
constexpr double kCullMargin = 16.0;

void append_path_elements(QPainterPath& to, const QPainterPath& from, int first) {
  for (int index = first; index < from.elementCount(); ++index) {
    const auto element = from.elementAt(index);
    if (element.isMoveTo()) {
      to.moveTo(element);
    } else if (element.isLineTo()) {
      to.lineTo(element);
    } else if (element.isCurveTo()) {
      to.cubicTo(element, from.elementAt(index + 1), from.elementAt(index + 2));
      index += 2;
    }
  }
}
}  // namespace

FCurveCanvas::FCurveCanvas(core::EditorServices& editor, Command command, QWidget* parent)
  : QWidget(parent), editor_(editor), command_(std::move(command)),
      pointer_updates_(this, [this](QPointF point) { apply_pointer(point, pointer_modifiers_); }, false) {
  setObjectName(QStringLiteral("fcurveCanvas"));
  setAccessibleName(QStringLiteral("F-curve graph"));
  setAccessibleDescription(QStringLiteral(
      "Frames horizontally, values vertically. Drag keys or tangent handles; Alt-drag keys for unsnapped subframe time. "
      "Hold Move (V) to drag the selected keys from anywhere; tap for sticky Move. Shift locks the dominant axis. "
      "1 / middle drag pans, 2 / Alt-right drag zooms, H frames all, S frames selection. "
      "Shift breaks tangents, Ctrl changes length, Alt changes angle. "
      "Ctrl-click a curve to insert a whole-frame key without changing its shape; Ctrl+Alt-click inserts at exact subframe time. Escape cancels. "
      "The keyboard context menu lists motion handles with individual reset and fine adjustments."));
  setFocusPolicy(Qt::StrongFocus);
  setMinimumSize(280, 100);
  setMouseTracking(true);
  // The cached layer covers the whole widget, including the ruler/margins.
  // Do not repaint ancestor backgrounds beneath this opaque graph.
  setAttribute(Qt::WA_OpaquePaintEvent);
}

void FCurveCanvas::refresh(bool model_changed) {
  if (model_changed) {
    const auto previous = std::move(curves_);
    curves_.clear();
    const auto visible = editor_.timeline.visible_animation_tracks();
    const auto& selected = editor_.timeline.timeline_selection().tracks;
    for (const auto* track : visible) {
      if (track->value_type != core::AnimationValueType::number) continue;
      if (!selected.empty() && std::ranges::find(selected, track->id) == selected.end())
        continue;
      const auto* displayed = editor_.motion.animation_display_document().find_container_animation_track(track->id);
      curves_.push_back({displayed ? *displayed : *track, {}, propertyColor(track->property)});
    }
    const bool content_changed = previous.size() != curves_.size() ||
        !std::equal(previous.begin(), previous.end(), curves_.begin(),
            [](const auto& a, const auto& b) { return a.track == b.track; });
    if (!framed_ && !curves_.empty()) frameAll();
    else rebuild_paths(content_changed);
  }
  update();
}

std::uint64_t FCurveCanvas::pathBuildCount() const noexcept { return path_builds_; }

bool FCurveCanvas::streamingPositionTangents() const noexcept { return streaming_position_tangents_; }

QRectF FCurveCanvas::plotRect() const {
return QRectF(64, 31, std::max(1, width() - 78), std::max(1, height() - 54));
}

QPointF FCurveCanvas::graphPoint(double frame, double value) const {
const auto r = plotRect();
return {r.left() + (frame - frame_min_) / frame_span_ * r.width(),
r.bottom() - (value - value_min_) / value_span_ * r.height()};
}

QPointF FCurveCanvas::graphValue(QPointF point) const {
const auto r = plotRect();
return {frame_min_ + (point.x() - r.left()) / r.width() * frame_span_,
value_min_ + (r.bottom() - point.y()) / r.height() * value_span_};
}

std::optional<QPointF> FCurveCanvas::keyPoint(core::TrackKeyRef ref) const {
for (const auto& curve : curves_)
if (curve.track.id == ref.track)
for (const auto& key : curve.track.keys)
if (key.id == ref.key) return graphPoint(key.frame, std::get<double>(key.value));
return {};
}

std::optional<QPointF> FCurveCanvas::tangentPoint(core::TrackKeyRef ref,
                                   bool incoming) const {
for (const auto& curve : curves_)
if (curve.track.id == ref.track)
for (std::size_t i = 0; i < curve.track.keys.size(); ++i)
if (curve.track.keys[i].id == ref.key && tangent_visible(curve.track, i, incoming))
return handle_point(curve.track, i, incoming);
return {};
}

QRectF FCurveCanvas::playheadLabelRect() const {
const auto r = plotRect();
const double x = graphPoint(editor_.timeline.current_edit_frame(), 0).x();
if (x < r.left() || x > r.right()) return {};
const double width = std::max(30, fontMetrics().horizontalAdvance(QString::number(editor_.timeline.current_edit_frame())) + 12);
return {std::clamp(x - width / 2, r.left(), std::max(r.left(), r.right() - width)), 3, width, 24};
}

bool FCurveCanvas::speedVisible() const noexcept { return speed_visible_; }

std::uint64_t FCurveCanvas::speedBuildCount() const noexcept { return speed_builds_; }

double FCurveCanvas::speedMaximum() const noexcept { return speed_maximum_; }

void FCurveCanvas::setSpeedVisible(bool visible) {
  if (speed_visible_ == visible) return;
  speed_visible_ = visible; rebuild_speed_paths(); layer_dirty_ = true; update();
}

QColor FCurveCanvas::propertyColor(std::string_view property) {
  return animation_channel_color(property);
}

void FCurveCanvas::frameAll() { frame_keys(false); }

void FCurveCanvas::frameSelection() { frame_keys(true); }

void FCurveCanvas::zeroTangentAngle() { tangent_preset(core::AnimationTangentMode::unified, 0.0, 0.0); }

void FCurveCanvas::zeroTangentLength() { tangent_preset(core::AnimationTangentMode::unified, {}, {}, 0.0, 0.0); }

void FCurveCanvas::cancelGesture() {
  pointer_updates_.discard();
  const bool edit = editing_;
  const bool restore_frame = scrubbing_;
  editing_ = panning_ = zooming_ = scrubbing_ = marquee_ = pending_key_ = false;
  motion_drag_.reset(); motion_track_.reset();
  navigation_key_ = 0; tangent_chord_ = false;
  move_shortcut_held_ = move_shortcut_used_ = move_mode_ = false;
  unsetCursor();
  if (mouseGrabber() == this) releaseMouse();
  if (restore_frame && editor_.timeline.current_frame() != scrub_start_frame_)
    command_(editor_.timeline.set_current_frame(scrub_start_frame_));
  if (edit && editor_.session.transaction_active()) command_(editor_.session.cancel_transaction());
  update();
}

bool FCurveCanvas::event(QEvent* event) {
  if (event->type() == QEvent::PaletteChange) { layer_dirty_ = true; update(); }
  if (event->type() == QEvent::WindowDeactivate) cancelGesture();
  if (event->type() == QEvent::FocusOut) {
    move_shortcut_held_ = move_shortcut_used_ = false;
    if (!move_mode_) unsetCursor();
  }
  if (event->type() == QEvent::ShortcutOverride) {
    if (handle_tool_shortcut(static_cast<QKeyEvent*>(event))) return true;
    const auto* key = static_cast<QKeyEvent*>(event);
    if (key->matches(QKeySequence::SelectAll) || key->matches(QKeySequence::Undo) ||
        key->matches(QKeySequence::Redo) || key->key() == Qt::Key_Delete ||
        key->key() == Qt::Key_Backspace || key->key() == Qt::Key_Escape ||
        curve_shortcut(key)) {
      event->accept(); return true;
    }
  }
  return QWidget::event(event);
}

void FCurveCanvas::paintEvent(QPaintEvent*) {
  MotionPathUiStageScope stage("fcurve.layer_check");
  const auto pixels = (size() * devicePixelRatioF()).expandedTo(QSize(1, 1));
  if (layer_.size() != pixels || layer_.devicePixelRatio() != devicePixelRatioF()) {
    stage.next("fcurve.layer_allocate");
    layer_ = QPixmap(pixels);
    layer_.setDevicePixelRatio(devicePixelRatioF());
    layer_dirty_ = true;
  }
  if (layer_dirty_) {
    stage.next("fcurve.layer_render");
    QPainter cached(&layer_);
    paint_curves(cached);
    layer_dirty_ = false;
  }
  stage.next("fcurve.blit");
  QPainter p(this);
  p.drawPixmap(0, 0, layer_);
  stage.next("fcurve.ruler");
  const auto r = plotRect();
  paint_timeline_ruler_numbers(p, frame_min_, frame_span_, r.width(), editor_.timeline.active_timeline().fps,
      [this](double frame) { return graphPoint(frame, 0).x(); }, 3, true);
  stage.next("fcurve.playhead_geometry");
  const double x = graphPoint(editor_.timeline.current_edit_frame(), 0).x();
  if (x >= r.left() && x <= r.right()) {
    stage.next("fcurve.playhead_line");
    static const bool bounded_playhead_raster =
        qEnvironmentVariableIntValue("VECTO_DISABLE_FCURVE_PLAYHEAD_BANDS") != 1;
    paint_timeline_playhead_line(p, QPointF(x, 30), QPointF(x, r.bottom()),
                                bounded_playhead_raster);
    stage.next("fcurve.playhead_label_geometry");
    const auto label = playheadLabelRect();
    stage.next("fcurve.playhead_label");
    paint_timeline_playhead_label(p, label, editor_.timeline.current_edit_frame());
  }
  stage.next("fcurve.marquee");
  if (marquee_) {
    p.setPen(QPen(QColor("#a9c6ff"), 1, Qt::DashLine));
    p.setBrush(QColor(110, 150, 220, 30));
    p.drawRect(QRectF(origin_, last_).normalized());
  }
  stage.next("fcurve.painter_end");
}

void FCurveCanvas::resizeEvent(QResizeEvent* event) {
  QWidget::resizeEvent(event);
  rebuild_paths();
}

void FCurveCanvas::hideEvent(QHideEvent* event) {
  cancelGesture();
  QWidget::hideEvent(event);
}

void FCurveCanvas::paint_curves(QPainter& p) {
  MotionPathUiStageScope stage("fcurve.background_grid");
  p.fillRect(rect(), neutral_theme_color(QColor("#15191C")));
  const auto r = plotRect();
  p.fillRect(QRectF(0, 0, width(), 30), neutral_theme_color(QColor("#1E2125")));
  p.setFont(font());
  draw_grid(p, r);
  p.save();
  p.setClipRect(r.adjusted(-8, -8, 8, 8));
  p.setRenderHint(QPainter::Antialiasing);
  stage.next("fcurve.speed");
  paint_speed(p);
  for (const auto& curve : curves_) {
    stage.next("fcurve.curve_path");
    p.setPen(QPen(curve.color, 1.6, curve.track.enabled ? Qt::SolidLine : Qt::DashLine));
    p.setBrush(Qt::NoBrush);
    p.drawPath(curve.track.enabled ? curve.visible_path : curve.path);
    stage.next("fcurve.keys_tangents");
    for (std::size_t i = 0; i < curve.track.keys.size(); ++i) {
      const auto& key = curve.track.keys[i];
      const core::TrackKeyRef ref{curve.track.id, key.id};
      const auto point = graphPoint(key.frame, std::get<double>(key.value));
      if (!r.adjusted(-7, -7, 7, 7).contains(point)) continue;
      const bool active = selected(ref);
      if (active) {
        for (const bool incoming : {true, false}) {
          if (!tangent_visible(curve.track, i, incoming)) continue;
          const auto handle = handle_point(curve.track, i, incoming);
          paint_curve_tangent(p, point, handle, key.tangents.mode != core::AnimationTangentMode::broken);
        }
      }
      paint_keyframe_marker(p, point, keyframe_marker(curve.track,i), curve.color, active);
    }
  }
  stage.next("fcurve.motion_handles");
  paint_motion_handles(p);
  p.restore();
  if (curves_.empty()) {
    p.setPen(theme_color(QColor("#c8cbd0")));
    p.drawText(r, Qt::AlignCenter,
        QStringLiteral("Select numeric animation tracks to edit F-curves"));
  }
}

bool FCurveCanvas::selected(core::TrackKeyRef ref) const {
  return std::ranges::find(editor_.timeline.timeline_selection().keys, ref) !=
      editor_.timeline.timeline_selection().keys.end();
}

bool FCurveCanvas::tangent_visible(const core::AnimationTrack& t, std::size_t i, bool incoming) {
  return incoming ? i > 0 && !t.keys[i - 1].procedure && !t.keys[i - 1].departure_procedure && t.keys[i - 1].interpolation == core::AnimationInterpolation::spline
                  : i + 1 < t.keys.size() && !t.keys[i].procedure && !t.keys[i].departure_procedure && t.keys[i].interpolation == core::AnimationInterpolation::spline;
}

QPointF FCurveCanvas::tangent_point(const core::AnimationTrack& t, std::size_t i, bool incoming) const {
  const auto& key = t.keys[i];
  const auto control = core::animation_key_control(t, i, incoming);
  return graphPoint(key.frame + control.x, std::get<double>(key.value) + control.y);
}

QPointF FCurveCanvas::handle_point(const core::AnimationTrack& t, std::size_t i, bool incoming) const {
  const auto point = graphPoint(t.keys[i].frame, std::get<double>(t.keys[i].value));
  const auto control = tangent_point(t, i, incoming);
  if (QLineF(point, control).length() >= 14) return control;
  // Zero/short handles stay pickable; the curve still uses the exact control.
  const double sign = incoming ? -1.0 : 1.0;
  const auto direction = graphPoint(t.keys[i].frame + sign,
      std::get<double>(t.keys[i].value) + sign * core::animation_key_slope(t, i, incoming)) - point;
  return point + direction * (14.0 / std::hypot(direction.x(), direction.y()));
}

void FCurveCanvas::rebuild_paths(bool expand_values) {
  frame_min_ = std::max(0.0, frame_min_);
  ++path_builds_;
  layer_dirty_ = true;
  for (auto& curve : curves_) {
    curve.path = {};
    curve.visible_path = {};
    curve.hit_path.reset();
    const auto& keys = curve.track.keys;
    if (keys.empty()) continue;
    if (curve.track.settings.before != core::AnimationExtrapolation::hold && keys.size() > 1) {
      append_track_extrapolation(curve, frame_min_, std::min(keys.front().frame, frame_min_ + frame_span_), true);
      curve.path.moveTo(graphPoint(keys.front().frame, std::get<double>(keys.front().value)));
    } else {
      curve.path.moveTo(graphPoint(std::min(frame_min_, keys.front().frame), std::get<double>(keys.front().value)));
      curve.path.lineTo(graphPoint(keys.front().frame, std::get<double>(keys.front().value)));
    }
    // Paint and hit tests need only what reaches the widget: this copy skips segments whose
    // control hull lies wholly beyond it. The full path keeps value fitting and dashed
    // (disabled) curves, whose dash phase runs from the path's start, unchanged.
    // It shares `path` until the first culled segment. Disabled curves are never culled.
    bool culled = false, joined = true;
    const double cull_left = -kCullMargin, cull_right = width() + kCullMargin;
    auto left = graphPoint(keys.front().frame, std::get<double>(keys.front().value));
    for (std::size_t i = 0; i + 1 < keys.size(); ++i) {
      const auto& a = keys[i]; const auto& b = keys[i + 1];
      const auto right = graphPoint(b.frame, std::get<double>(b.value));
      const bool procedural = a.procedure || a.departure_procedure ||
          (i > 0 && core::animation_tail_end(curve.track, i - 1) > a.frame);
      const bool cubic = !procedural && a.interpolation != core::AnimationInterpolation::step &&
          a.interpolation != core::AnimationInterpolation::linear;
      const auto first_control = cubic ? tangent_point(curve.track, i, false) : left;
      const auto last_control = cubic ? tangent_point(curve.track, i + 1, true) : right;
      const auto reaches_widget = [&] {
        const double low = std::min({left.x(), right.x(), first_control.x(), last_control.x()});
        const double high = std::max({left.x(), right.x(), first_control.x(), last_control.x()});
        return high >= cull_left && low <= cull_right;
      };
      const bool keep = !curve.track.enabled || procedural || reaches_widget();
      if (!keep && !culled) {
        culled = true;
        curve.visible_path = curve.path;
      }
      if (culled && keep && !joined) curve.visible_path.moveTo(left);
      joined = keep;
      const bool mirror = culled && keep;
      const auto line_to = [&](QPointF point) {
        curve.path.lineTo(point);
        if (mirror) curve.visible_path.lineTo(point);
      };
      if (procedural) {
        const double x0 = std::max(static_cast<double>(a.frame), frame_min_);
        const double x1 = std::min(static_cast<double>(b.frame), frame_min_ + frame_span_);
        if (x1 > x0) {
          const int steps = std::clamp(static_cast<int>((x1 - x0) / frame_span_ * plotRect().width()), 24, 2048);
          for (int j = 0; j <= steps; ++j) {
            const double frame = std::lerp(x0, x1, j / static_cast<double>(steps));
            const auto sample = core::sample_track(curve.track, frame);
            if (sample) {
              const double value = !a.procedure && !a.departure_procedure && a.interpolation == core::AnimationInterpolation::step && frame == b.frame
                  ? std::get<double>(a.value) : std::get<double>(*sample);
              line_to(graphPoint(frame, value));
            }
          }
        }
        line_to(right);
      } else if (a.interpolation == core::AnimationInterpolation::step) {
        line_to(graphPoint(b.frame, std::get<double>(a.value)));
        line_to(right);
      } else if (a.interpolation == core::AnimationInterpolation::linear) {
        line_to(right);
      } else {
        curve.path.cubicTo(first_control, last_control, right);
        if (mirror) curve.visible_path.cubicTo(first_control, last_control, right);
      }
      left = right;
    }
    // Tails and extrapolation are bounded by the view: the culled copy takes them whole.
    const int suffix = curve.path.elementCount();
    const auto finish_visible = [&] {
      if (!culled) {
        curve.visible_path = curve.path;
        return;
      }
      if (!joined) curve.visible_path.moveTo(graphPoint(keys.back().frame, std::get<double>(keys.back().value)));
      append_path_elements(curve.visible_path, curve.path, suffix);
    };
    if (curve.track.settings.after != core::AnimationExtrapolation::hold && keys.size() > 1) {
      append_track_extrapolation(curve, std::max(keys.back().frame, frame_min_), frame_min_ + frame_span_, false);
      finish_visible();
      continue;
    }
    const double tail_end = keys.size() > 1 ? core::animation_tail_end(curve.track, keys.size() - 2) : keys.back().frame;
    if (tail_end > keys.back().frame) {
      const double x0 = std::max(static_cast<double>(keys.back().frame), frame_min_);
      const double x1 = std::min(tail_end, frame_min_ + frame_span_);
      if (x1 > x0) {
        const int steps = std::clamp(static_cast<int>((x1 - x0) / frame_span_ * plotRect().width()), 24, 2048);
        for (int j = 0; j <= steps; ++j) {
          const double frame = std::lerp(x0, x1, j / static_cast<double>(steps));
          const auto value = core::sample_track(curve.track, frame);
          if (value) curve.path.lineTo(graphPoint(frame, std::get<double>(*value)));
        }
      }
      curve.path.lineTo(graphPoint(tail_end, std::get<double>(keys.back().value)));
    }
    curve.path.lineTo(graphPoint(std::max(frame_min_ + frame_span_, tail_end), std::get<double>(keys.back().value)));
    finish_visible();
  }
  if (expand_values && expand_vertical_view()) {
    rebuild_paths();
    return;
  }
  rebuild_speed_paths();
  update();
}

void FCurveCanvas::frame_keys(bool selection_only) {
  // Frame Selected fits the selected keys. With no selected key on the shown curves it
  // fits the selected tracks, which are exactly the curves shown (see refresh()).
  if (selection_only && !editor_.timeline.timeline_selection().tracks.empty()) {
    const bool any_key_selected = std::ranges::any_of(curves_, [&](const auto& curve) {
      return std::ranges::any_of(curve.track.keys, [&](const auto& key) {
        return selected({curve.track.id, key.id});
      });
    });
    if (!any_key_selected) selection_only = false;
  }
  double f0 = std::numeric_limits<double>::infinity(), f1 = -f0;
  double v0 = f0, v1 = -f0;
  bool subframes{};
  for (const auto& curve : curves_)
    for (std::size_t i = 0; i < curve.track.keys.size(); ++i) {
      const auto& key = curve.track.keys[i];
      const bool incoming_selected = i + 1 < curve.track.keys.size() &&
          selected({curve.track.id, curve.track.keys[i + 1].id}) && (key.procedure || key.departure_procedure);
      if (selection_only && !selected({curve.track.id, key.id}) && !incoming_selected) continue;
      subframes |= key.frame != std::floor(key.frame);
      const double v = std::get<double>(key.value);
      f0 = std::min(f0, static_cast<double>(key.frame)); f1 = std::max(f1, static_cast<double>(key.frame));
      v0 = std::min(v0, v); v1 = std::max(v1, v);
      if ((key.procedure || key.departure_procedure) && i + 1 < curve.track.keys.size()) {
        const double end = core::animation_tail_end(curve.track, i);
        f1 = std::max(f1, end);
        for (int j = 0; j <= 192; ++j) {
          const double frame = std::lerp(static_cast<double>(key.frame), end, j / 192.0);
          const auto sample = core::sample_track(curve.track, frame);
          if (sample) { v0 = std::min(v0, std::get<double>(*sample)); v1 = std::max(v1, std::get<double>(*sample)); }
        }
      }
      for (const bool in : {true, false}) {
        if (!tangent_visible(curve.track, i, in)) continue;
        const auto h = graphValue(tangent_point(curve.track, i, in));
        v0 = std::min(v0, h.y()); v1 = std::max(v1, h.y());
      }
    }
  if (!std::isfinite(f0) || !std::isfinite(v0) || !std::isfinite(v1)) return;
  const double fs = std::max(subframes && f1 > f0 ? 1e-5 : 10.0, f1 - f0);
  // A curve that changes fills the view however small its range (an Amount from 0 to 0.1);
  // only a flat curve gets a unit-tall view around its value.
  const double range = v1 - v0;
  const bool flat = range <= 1e-9 * std::max({1.0, std::abs(v0), std::abs(v1)});
  const double vs = flat ? 1.0 : range;
  frame_min_ = (f0 + f1 - fs * 1.2) / 2; frame_span_ = fs * 1.2;
  value_min_ = (v0 + v1 - vs * 1.3) / 2; value_span_ = vs * 1.3;
  framed_ = true;
  rebuild_paths();
}

void FCurveCanvas::draw_grid(QPainter& p, QRectF r) const {
  const auto step = [](double span, double divisions) {
    const double raw = span / std::max(1.0, divisions);
    const double scale = std::pow(10.0, std::floor(std::log10(raw)));
    const double ratio = raw / scale;
    return scale * (ratio <= 1 ? 1 : ratio <= 2 ? 2 : ratio <= 5 ? 5 : 10);
  };
  const double fx = timeline_grid_step(editor_.timeline.active_timeline().fps, frame_span_, r.width(), 24, true);
  const double vy = step(value_span_, r.height() / 45);
  for (int i = 0; i <= static_cast<int>(r.width() / 24) + 1; ++i) {
    const double f = std::ceil(frame_min_ / fx) * fx + i * fx;
    if (f > frame_min_ + frame_span_) break;
    const double x = graphPoint(f, 0).x();
    p.setPen(theme_color(QColor("#34373c"))); p.drawLine(QPointF(x, r.top()), QPointF(x, r.bottom()));
    p.setPen(theme_color(QColor("#77736f"))); p.drawLine(QPointF(x, 26), QPointF(x, 29));
  }
  for (int i = 0; i < 100; ++i) {
    const double v = std::ceil(value_min_ / vy) * vy + i * vy;
    if (v > value_min_ + value_span_) break;
    const double y = graphPoint(0, v).y();
    p.setPen(theme_color(QColor(v == 0 ? "#69717c" : "#34373c")));
    p.drawLine(QPointF(r.left(), y), QPointF(r.right(), y));
    p.setPen(theme_color(QColor("#c8cbd0")));
    p.drawText(QRectF(2, y - 10, 55, 20), Qt::AlignRight | Qt::AlignVCenter,
               QString::number(v, 'g', 5));
  }
  p.setPen(theme_color(QColor("#c8cbd0")));
  p.drawText(QRectF(r.left(), r.bottom() + 3, r.width(), 18), Qt::AlignRight,
             QStringLiteral("Frames  ·  Values in property units"));
}

bool FCurveCanvas::handle_tool_shortcut(QKeyEvent* event) {
  if (event->type() == QEvent::KeyRelease && move_shortcut_held_ &&
      event->key() == move_shortcut_key_) {
    if (!event->isAutoRepeat()) {
      if (!move_shortcut_used_) move_mode_ = true;
      move_shortcut_held_ = move_shortcut_used_ = false;
      if (!move_mode_) unsetCursor();
    }
    event->accept(); return true;
  }
  if (!hotkeys().matches(QStringLiteral("MoveTool"), *event)) return false;
  if (event->type() == QEvent::KeyPress && !event->isAutoRepeat() &&
      !move_shortcut_held_ && !editing_) {
    move_shortcut_held_ = true; move_shortcut_used_ = false; move_shortcut_key_ = event->key();
    setCursor(system_cursor(Qt::SizeAllCursor));
  }
  event->accept(); return true;
}

void FCurveCanvas::keyReleaseEvent(QKeyEvent* event) {
  if (handle_tool_shortcut(event)) return;
  if (event->key() == Qt::Key_Shift && editing_ && !tangent_) {
    pointer_modifiers_ = event->modifiers(); pointer_modifiers_.setFlag(Qt::ShiftModifier, false);
    pointer_updates_.flush(last_);
  }
  if (event->key() == navigation_key_ && !event->isAutoRepeat()) navigation_key_ = 0;
  event->accept();
}

bool FCurveCanvas::curve_shortcut(const QKeyEvent* event) {
  if (hotkeys().held_key(QStringLiteral("NavigateKeyPan"), *event) ||
      hotkeys().held_key(QStringLiteral("NavigateKeyDolly"), *event) ||
      hotkeys().held_key(QStringLiteral("NavigateKeyOrbit"), *event))
    return true;
  const int key = event->key();
  const auto mods = event->modifiers();
  if (mods.testFlag(Qt::ControlModifier))
    return key == Qt::Key_F || key == Qt::Key_G;
  if (mods.testFlag(Qt::AltModifier))
    return key == Qt::Key_L || key == Qt::Key_T || key == Qt::Key_S ||
        key == Qt::Key_I || key == Qt::Key_E || key == Qt::Key_O ||
        key == Qt::Key_F || key == Qt::Key_G;
  return key == Qt::Key_A || key == Qt::Key_B || key == Qt::Key_L ||
      key == Qt::Key_T || key == Qt::Key_S || key == Qt::Key_H || key == Qt::Key_O ||
      key == Qt::Key_F || key == Qt::Key_G || key == Qt::Key_Home ||
      key == Qt::Key_F7 || key == Qt::Key_F8 || key == Qt::Key_Tab ||
      (key >= Qt::Key_0 && key <= Qt::Key_9);
}

void FCurveCanvas::tangent_preset(core::AnimationTangentMode mode, std::optional<double> in,
    std::optional<double> out, std::optional<double> in_weight,
    std::optional<double> out_weight, bool symmetrize) {
  auto result = editor_.timeline.begin_key_transaction("Set Tangents");
  if (result.ok) {
    result = editor_.timeline.stream_selected_key_tangents(mode, in, out, in_weight, out_weight, {}, {}, symmetrize);
    if (result.ok) result = editor_.session.commit_transaction();
    else (void)editor_.session.cancel_transaction();
  }
  command_(result);
}

bool FCurveCanvas::handle_curve_shortcut(QKeyEvent* event) {
  int key = event->key();
  const auto mods = event->modifiers();
  bool alt = mods.testFlag(Qt::AltModifier);
  if (mods.testFlag(Qt::ControlModifier)) {
    if (key == Qt::Key_F || key == Qt::Key_G) {
      command_(editor_.timeline.step_to_key(key == Qt::Key_F ? -1 : 1)); return true;
    }
    return false;
  }
  if (tangent_chord_) {
    tangent_chord_ = false;
    switch (key) {
      case Qt::Key_1: key = Qt::Key_A; break;
      case Qt::Key_2: key = Qt::Key_B; break;
      case Qt::Key_3: key = Qt::Key_0; break;
      case Qt::Key_4: key = Qt::Key_L; break;
      case Qt::Key_6: key = Qt::Key_L; alt = true; break;
      case Qt::Key_7: key = Qt::Key_T; alt = true; break;
      case Qt::Key_8: key = Qt::Key_S; alt = true; break;
      case Qt::Key_9: key = Qt::Key_E; alt = true; break;
      case Qt::Key_I: case Qt::Key_O: alt = true; break;
      default: return true;
    }
  } else if (hotkeys().held_key(QStringLiteral("NavigateKeyPan"), *event) ||
             hotkeys().held_key(QStringLiteral("NavigateKeyDolly"), *event) ||
             hotkeys().held_key(QStringLiteral("NavigateKeyOrbit"), *event)) {
    // The shared held navigation keys: hold and left-drag to pan or zoom.
    if (!event->isAutoRepeat()) navigation_key_ = key;
    return true;
  }
  if (key == Qt::Key_F || key == Qt::Key_G) {
    if (alt || mods.testFlag(Qt::ShiftModifier))
      command_(editor_.timeline.set_current_frame(key == Qt::Key_F ? editor_.timeline.active_timeline().playback_start
                                                         : editor_.timeline.active_timeline().playback_end));
    else command_(editor_.timeline.step_frame(key == Qt::Key_F ? -1 : 1));
    return true;
  }
  if (alt) {
    switch (key) {
      case Qt::Key_L: command_(editor_.timeline.set_selected_key_interpolation(core::AnimationInterpolation::linear)); return true;
      case Qt::Key_T: command_(editor_.timeline.set_selected_key_interpolation(core::AnimationInterpolation::step)); return true;
      case Qt::Key_S: tangent_preset(core::AnimationTangentMode::automatic); return true;
      case Qt::Key_I: tangent_preset(core::AnimationTangentMode::broken, 0.0, {}); return true;
      case Qt::Key_E: tangent_preset(core::AnimationTangentMode::unified, 0.0, 0.0); return true;
      case Qt::Key_O: tangent_preset(core::AnimationTangentMode::broken, {}, 0.0); return true;
      default: return false;
    }
  }
  switch (key) {
    case Qt::Key_T: tangent_chord_ = true; return true;
    case Qt::Key_A: tangent_preset(core::AnimationTangentMode::automatic); return true;
    case Qt::Key_B: {
      bool all_broken = !editor_.timeline.timeline_selection().keys.empty();
      for (const auto& ref : editor_.timeline.timeline_selection().keys) {
        const auto* track = editor_.session.document().find_container_animation_track(ref.track);
        if (!track) { all_broken = false; break; }
        const auto found = std::ranges::find(track->keys, ref.key, &core::AnimationKey::id);
        if (found == track->keys.end() || found->tangents.mode != core::AnimationTangentMode::broken)
          all_broken = false;
      }
      tangent_preset(all_broken ? core::AnimationTangentMode::unified : core::AnimationTangentMode::broken);
      return true;
    }
    case Qt::Key_0: zeroTangentAngle(); return true;
    case Qt::Key_L: zeroTangentLength(); return true;
    case Qt::Key_S: frameSelection(); return true;
    case Qt::Key_H: case Qt::Key_Home: frameAll(); return true;
    case Qt::Key_O: frame_min_ = editor_.timeline.current_edit_frame() - frame_span_ / 2; rebuild_paths(); return true;
    case Qt::Key_Tab: if (toggleMode) toggleMode(); return true;
    case Qt::Key_F7: command_(editor_.timeline.set_playing(false)); return true;
    case Qt::Key_F8: command_(editor_.timeline.set_playing(!editor_.timeline.playing())); return true;
    default: return false;
  }
}

QPointF FCurveCanvas::drag_graph_value(QPointF point) const {
  auto value = graphValue(point);
  const auto r = plotRect();
  value.setY(drag_value_min_ + (r.bottom() - point.y()) / r.height() * drag_value_span_);
  return value;
}

QPointF FCurveCanvas::drag_graph_point(double frame, double value) const {
  auto point = graphPoint(frame, value);
  const auto r = plotRect();
  point.setY(r.bottom() - (value - drag_value_min_) / drag_value_span_ * r.height());
  return point;
}

bool FCurveCanvas::expand_vertical_view() {
  // Keep the visible handle in the press-time coordinate space while captured,
  // including outside the widget. Fit the committed result on release instead.
  if (editing_ && tangent_) return false;
  const auto r = plotRect();
  double low = value_min_, high = value_min_ + value_span_;
  const auto include = [&](double y) {
    const double value = graphValue({r.left(), y}).y();
    if (!std::isfinite(value)) return;
    low = std::min(low, value); high = std::max(high, value);
  };
  // Reuse the evaluated viewport paths (including procedural tails). Cubic
  // boundingRect includes actual extrema, not just the endpoint key values.
  for (const auto& curve : curves_) {
    if (curve.path.isEmpty()) continue;
    const auto bounds = curve.path.boundingRect();
    include(bounds.top()); include(bounds.bottom());
    for (std::size_t i = 0; i < curve.track.keys.size(); ++i) {
      if (!selected({curve.track.id, curve.track.keys[i].id})) continue;
      for (const bool incoming : {true, false})
        if (tangent_visible(curve.track, i, incoming))
          include(tangent_point(curve.track, i, incoming).y());
    }
  }
  for (const auto& handle : motion_handles()) include(handle.point.y());
  const double padding = std::max(1e-6, (high - low) * 0.15);
  const bool below = low < value_min_ - value_span_ * 1e-9;
  const bool above = high > value_min_ + value_span_ + value_span_ * 1e-9;
  if (!below && !above) return false;
  if (below) low -= padding;
  if (above) high += padding;
  if (!std::isfinite(high - low)) return false;
  value_min_ = low; value_span_ = high - low;
  return true;
}

}  // namespace vecto::ui::windows
