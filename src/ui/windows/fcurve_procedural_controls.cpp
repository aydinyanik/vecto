#include "fcurve_canvas.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/timeline_commands.hpp"
#include "vecto/core/motion_commands.hpp"
#include "../system_cursor.hpp"
#include "motion_profile_controls.hpp"

namespace vecto::ui::windows {

std::optional<core::Point> FCurveCanvas::motion_amount_feature(const core::AnimationTrack& track, std::size_t index, bool departure) const {
  return windows::motion_amount_feature(track, index, departure);
}

auto FCurveCanvas::motion_handles() const -> std::vector<MotionHandle> {
  std::vector<MotionHandle> result;
  const auto targets = core::motion_key_side_targets(editor_.session.document(), editor_.timeline.timeline_selection().keys, core::MotionKeySide::both);
  for (const auto& curve : curves_) {
    for (std::size_t i = 0; i + 1 < curve.track.keys.size(); ++i) {
      const auto& a = curve.track.keys[i]; const auto& b = curve.track.keys[i + 1];
      const core::TrackKeyRef ref{curve.track.id, a.id};
      if (std::ranges::find(targets, ref) == targets.end()) continue;
      const double span = static_cast<double>(b.frame) - a.frame;
      const double av = std::get<double>(a.value), bv = std::get<double>(b.value);
      const auto start = graphPoint(a.frame, av), end = graphPoint(b.frame, bv);
      if (a.procedure && a.departure_procedure) {
        for (const int kind : {5, 6}) {
          const double frame = a.frame + span * (kind == 5 ? a.motion_connection.left : a.motion_connection.right);
          if (const auto value = core::sample_track(curve.track, frame)) {
            const auto point = graphPoint(frame, std::get<double>(*value));
            result.push_back({ref, kind, point, point, {}, span, static_cast<double>(a.frame),
                bv, bv - av, 0, i, kind == 5, a.motion_connection});
          }
        }
      }
      for (const bool departure : {true, false}) {
        const auto& profile = departure ? a.departure_procedure : a.procedure;
        if (!profile) continue;
        const auto& p = *profile;
        const bool sole = !a.procedure || !a.departure_procedure;
        const bool arrival_owner = core::animation_arrival_profile(a) == &p;
        const auto add = [&](int kind, QPointF point, QPointF anchor) {
          const double limit = i + 2 < curve.track.keys.size() ? curve.track.keys[i + 2].frame : 1e9;
          result.push_back({ref, kind, point, anchor, p, span, static_cast<double>(a.frame), bv, bv - av, limit, i, departure});
        };
        if (!core::elastic_return_crossing(p)) {
          if (departure || sole) add(0, graphPoint(a.frame + span * p.departure, av), start);
          if (!departure || sole) add(1, graphPoint(b.frame - span * p.arrival, bv), end);
        }
        if ((p.family == core::MotionFamily::back || p.family == core::MotionFamily::elastic) ||
            p.family == core::MotionFamily::recoil || p.family == core::MotionFamily::double_hit) {
          if (const auto peak = motion_amount_feature(curve.track, i, departure))
            add(2, graphPoint(peak->x, peak->y), graphPoint(peak->x, p.direction == core::MotionDirection::in ? av : bv));
        }
        if (arrival_owner && core::elastic_return_crossing(p)) {
          if (const auto rebound = core::animation_tail_extremum(curve.track, i))
            add(3, graphPoint(rebound->x, rebound->y), end);
          const double tail_end = core::animation_tail_end(curve.track, i);
          if (const auto value = core::sample_track(curve.track, tail_end))
            add(4, graphPoint(tail_end, std::get<double>(*value)), end);
        }
      }
    }
  }
  return result;
}

void FCurveCanvas::paint_motion_handles(QPainter& p) const {
  for (const auto& h : motion_handles()) {
    p.setPen(QPen(QColor("#b99d7c"), 1, Qt::DashLine));
    // Rebound/tail controls sit on the curve; only influence/amplitude need guides.
    if (h.kind < 3) p.drawLine(h.anchor, h.point);
    p.setPen(QPen(QColor("#f4d8ad"), 1.5)); p.setBrush(Qt::NoBrush);
    const QRectF r(h.point.x() - 6, h.point.y() - 6, 12, 12);
    if (h.kind == 0) p.drawChord(r, 90 * 16, 180 * 16);
    else if (h.kind == 1) p.drawChord(r, -90 * 16, 180 * 16);
    else if (h.kind == 5 || h.kind == 6) {
      const double direction = h.kind == 5 ? 1 : -1;
      p.setBrush(QColor("#f4d8ad"));
      p.drawPolygon(QPolygonF{h.point + QPointF(0, -7), h.point + QPointF(direction * 10, 0), h.point + QPointF(0, 7)});
    }
    else if (h.kind == 4) p.drawPolygon(QPolygonF{h.point + QPointF(0, -7), h.point + QPointF(12, 0), h.point + QPointF(0, 7)});
    else p.drawEllipse(r);
  }
}

auto FCurveCanvas::motion_handle_at(QPointF point) const -> std::optional<MotionHandle> {
  std::optional<MotionHandle> chosen;
  double best = std::numeric_limits<double>::infinity();
  for (const auto& h : motion_handles()) {
    const auto hit = h.point + (h.kind == 4 ? QPointF(6, 0) : h.kind == 5 ? QPointF(4, 0) : h.kind == 6 ? QPointF(-4, 0) : QPointF{});
    if (QLineF(point, hit).length() > 9) continue;
    // Prefer the nearest attachment, not vector order, when opposing triangles
    // get close at a zoomed-out minimum gap. Their bases remain distinct.
    const double distance = QLineF(point, h.point).length();
    if (distance < best) { best = distance; chosen = h; }
  }
  return chosen;
}

bool FCurveCanvas::begin_motion_handle(QPointF point) {
  const auto h = motion_handle_at(point);
  if (!h) return false;
  const auto* track = editor_.session.document().find_container_animation_track(h->ref.track);
  if (!track) return false;
  motion_track_ = *track;
  const auto result = editor_.timeline.begin_key_transaction(h->kind >= 5 ? "Adjust Motion Handoff" : "Adjust Procedural Motion");
  if (!result.ok) { motion_track_.reset(); command_(result); return true; }
  motion_drag_ = *h; editing_ = true; pending_key_ = tangent_ = false;
  grabMouse(); return true;
}

void FCurveCanvas::move_motion_handle(QPointF point) {
  const auto h = *motion_drag_;
  auto p = h.procedure;
  const auto delta = drag_graph_value(point) - drag_graph_value(origin_);
  if (h.kind >= 5) {
    auto c = h.connection;
    if (h.kind == 5) c.left = std::clamp(c.left + delta.x() / h.span, .05, c.right - core::kMotionConnectionGap);
    else c.right = std::clamp(c.right + delta.x() / h.span, c.left + core::kMotionConnectionGap, .95);
    command_(editor_.motion.stream_motion_connection(h.ref, c));
    return;
  }
  if (h.kind == 0) p.departure = std::clamp(p.departure + delta.x() / h.span, 0.01, 0.98 - p.arrival);
  if (h.kind == 1) p.arrival = std::clamp(p.arrival - delta.x() / h.span, 0.01, 0.98 - p.departure);
  if (h.kind == 2 && h.delta != 0) {
    if (core::elastic_return_crossing(p)) {
      if (motion_track_) {
        const double desired = (drag_graph_value(h.point).x() + delta.x() - h.start_frame) / h.span;
        double lo = .1, hi = .9;
        for (int j = 0; j < 28; ++j) {
          auto candidate = p; candidate.peak_time = (lo + hi) / 2;
          auto& key = motion_track_->keys[h.index];
          (h.departure ? key.departure_procedure : key.procedure) = candidate;
          if (core::animation_motion_feature_time(key, h.departure, candidate.peak_time) < desired) lo = candidate.peak_time;
          else hi = candidate.peak_time;
        }
        p.peak_time = (lo + hi) / 2;
        auto zero = p; zero.amount = 0;
        (h.departure ? motion_track_->keys[h.index].departure_procedure : motion_track_->keys[h.index].procedure) = zero;
        const double frame = h.start_frame + h.span * core::animation_motion_feature_time(
            motion_track_->keys[h.index], h.departure, p.peak_time);
        if (const auto base = core::sample_track(*motion_track_, frame))
          p.amount = std::clamp((drag_graph_value(h.point).y() + delta.y() - std::get<double>(*base)) / (0.45 * h.delta), 0.0, 3.0);
      }
    } else {
      if (motion_track_) {
        const double frame = drag_graph_value(h.point).x();
        auto zero = p, one = p; zero.amount = 0; one.amount = 1;
        auto& slot = h.departure ? motion_track_->keys[h.index].departure_procedure : motion_track_->keys[h.index].procedure;
        slot = zero; const auto v0 = core::sample_track(*motion_track_, frame);
        slot = one; const auto v1 = core::sample_track(*motion_track_, frame);
        if (v0 && v1) {
          const double slope = std::get<double>(*v1) - std::get<double>(*v0);
          if (std::abs(slope) > 1e-12) p.amount = std::clamp(p.amount + delta.y() / slope, 0.0, 3.0);
        }
      }
    }
  }
  if (h.kind == 3 && motion_track_) {
    const double desired = drag_graph_value(h.point).x() + delta.x();
    // Invert the position of the actual rebound, rather than dragging a free-space slider.
    double lo = 1, hi = 8, best = p.oscillations, error = std::numeric_limits<double>::infinity();
    for (int j = 0; j < 24; ++j) {
      const double frequency = (lo + hi) / 2;
      auto candidate = p; candidate.oscillations = frequency;
      (h.departure ? motion_track_->keys[h.index].departure_procedure : motion_track_->keys[h.index].procedure) = candidate;
      const auto feature = core::animation_tail_extremum(*motion_track_, h.index);
      if (!feature) { hi = frequency; continue; }
      if (std::abs(feature->x - desired) < error) { error = std::abs(feature->x - desired); best = frequency; }
      if (feature->x > desired) lo = frequency; else hi = frequency;
    }
    p.oscillations = best;
  }
  if (h.kind == 4) {
    const double displayed = drag_graph_value(h.point).x();
    p.tail = std::clamp((std::min(h.limit, displayed + delta.x()) - h.start_frame - h.span) / h.span, 0.0, 10.0);
  }
  command_(editor_.motion.stream_key_procedure(h.ref, p, h.departure));
}

bool FCurveCanvas::motion_tooltip(QPointF point) {
  if (const auto chosen = motion_handle_at(point)) {
    const auto& h = *chosen;
    const QStringList names{QStringLiteral("Departure influence"), QStringLiteral("Arrival influence"),
        QStringLiteral("Overshoot peak — drag time/value"), QStringLiteral("Rebound spacing — drag horizontally"),
        QStringLiteral("Tail end — drag horizontally"),
        QStringLiteral("Protected section end — drag horizontally"),
        QStringLiteral("Protected section start — drag horizontally")};
    const bool accent = h.procedure.family == core::MotionFamily::recoil || h.procedure.family == core::MotionFamily::double_hit;
    QString label = (h.departure ? QStringLiteral("Outgoing: ") : QStringLiteral("Incoming: ")) +
        (h.kind == 2 && accent ? QStringLiteral("Accent depth — drag value") : names[h.kind]);
    if (h.kind >= 5) label += QStringLiteral(". Minimum gap: 2% of the key interval; the other handle stays fixed");
    if (h.kind == 4 && h.start_frame + h.span * (1 + h.procedure.tail) > h.limit)
      label += QStringLiteral(" (limited by next key)");
    setToolTip(label + QStringLiteral(". Context menu: reset this handle and fine adjustments; keyboard menu lists all handles."));
    setCursor(system_cursor(h.kind == 2 ? (core::elastic_return_crossing(h.procedure) ? Qt::SizeAllCursor : Qt::SizeVerCursor) : Qt::SizeHorCursor));
    return true;
  }
  setToolTip({}); unsetCursor(); return false;
}

void FCurveCanvas::rebuild_speed_paths() {
  speed_maximum_ = 0;
  for (auto& curve : curves_) curve.speed_path = {};
  if (!speed_visible_) return;
  ++speed_builds_;
  const auto r = plotRect();
  const double last_frame = frame_min_ + frame_span_;
  const double fps = editor_.timeline.active_timeline().fps;
  for (auto& curve : curves_) {
    const auto& keys = curve.track.keys;
    if (!curve.track.enabled || keys.empty()) continue;
    // Each interval is separate: never draw a false speed spike across a jump.
    const auto interval = [&](double begin, double end) {
      const double a = std::max(frame_min_, begin);
      const double b = std::min(last_frame, end);
      if (b <= a) return;
      const int samples = std::clamp(
          static_cast<int>(std::ceil((b - a) / frame_span_ * r.width() / 3)), 2, 1024);
      bool connected = false;
      for (int i = 0; i <= samples; ++i) {
        const double frame = a + (b - a) * i / samples;
        const double probe = i == 0 ? std::nextafter(frame, b)
            : i == samples ? std::nextafter(frame, a) : frame;
        const auto rate = core::sample_track_derivative(curve.track, probe);
        const double speed = rate ? std::abs(*rate) * fps : -1;
        if (speed < 0 || !std::isfinite(speed)) { connected = false; continue; }
        speed_maximum_ = std::max(speed_maximum_, speed);
        if (connected) curve.speed_path.lineTo(frame, speed);
        else curve.speed_path.moveTo(frame, speed);
        connected = true;
      }
    };
    interval(frame_min_, keys.front().frame);
    for (std::size_t i = 1; i < keys.size(); ++i)
      interval(keys[i - 1].frame, keys[i].frame);
    interval(keys.back().frame, last_frame);
  }
  // A separate visible-range speed scale leaves value framing untouched.
  const double sx = r.width() / frame_span_;
  const double sy = -r.height() * 0.85 / std::max(speed_maximum_, 1e-12);
  const QTransform to_pixels(sx, 0, 0, sy, r.left() - frame_min_ * sx, r.bottom());
  for (auto& curve : curves_) curve.speed_path = to_pixels.map(curve.speed_path);
}

void FCurveCanvas::paint_speed(QPainter& painter) const {
  if (!speed_visible_ || curves_.empty()) return;
  painter.save();
  painter.setClipRect(plotRect());
  painter.setBrush(Qt::NoBrush);
  for (const auto& curve : curves_) {
    auto dim = curve.color;
    dim.setAlpha(90);
    painter.setPen(QPen(dim, 1.25));
    painter.drawPath(curve.speed_path);
  }
  painter.setPen(QColor("#85898f"));
  painter.drawText(plotRect().adjusted(8, 4, -8, -4), Qt::AlignRight | Qt::AlignTop,
      QStringLiteral("Speed  0–%1 units/s  ·  auto scale").arg(speed_maximum_, 0, 'g', 4));
  painter.restore();
}

void FCurveCanvas::append_track_extrapolation(Curve& curve, double first, double last, bool before) {
  if (last <= first) return;
  const auto& track = curve.track;
  const auto mode = before ? track.settings.before : track.settings.after;
  const auto count = before ? track.settings.before_repetitions : track.settings.after_repetitions;
  const double start = track.keys.front().frame, end = track.keys.back().frame;
  const double span = end - start;
  // Work is bounded by visible pixels, including for unlimited repetitions.
  const int steps = std::clamp(static_cast<int>((last - first) / frame_span_ * plotRect().width()), 24, 2048);
  bool connected = false;
  double previous_cycle{};
  for (int i = 0; i <= steps; ++i) {
    const double frame = std::lerp(first, last, double(i) / steps);
    const auto value = core::sample_track(track, frame);
    if (!value) { connected = false; continue; }
    const double distance = (before ? start - frame : frame - end) / span;
    const double cycle = std::ceil(count ? std::min(distance, double(count)) : distance);
    const auto point = graphPoint(frame, std::get<double>(*value));
    // Never draw a slanted segment across the wrap discontinuity of Repeat.
    if (connected && !(mode == core::AnimationExtrapolation::repeat && cycle != previous_cycle))
      curve.path.lineTo(point);
    else curve.path.moveTo(point);
    previous_cycle = cycle; connected = true;
  }
}

}  // namespace vecto::ui::windows
