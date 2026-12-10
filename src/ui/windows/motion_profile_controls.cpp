#include "motion_profile_controls.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/timeline_commands.hpp"
#include "vecto/core/document_properties.hpp"
#include <QtCore/QLineF>
#include <algorithm>
#include <cmath>
#include <limits>

namespace vecto::ui::windows {
namespace {
bool same_control_value(int kind, const MotionProfileTarget& a, const MotionProfileTarget& b) {
  if (kind == 0) return a.procedure.departure == b.procedure.departure;
  if (kind == 1) return a.procedure.arrival == b.procedure.arrival;
  if (kind == 2) return a.procedure.amount == b.procedure.amount;
  if (kind == 3) return a.procedure.oscillations == b.procedure.oscillations;
  if (kind == 4) return a.procedure.tail == b.procedure.tail;
  if (kind == 7) return a.procedure.peak_time == b.procedure.peak_time;
  return kind == 5 ? a.connection.left == b.connection.left : a.connection.right == b.connection.right;
}
}

std::optional<core::Point> motion_amount_feature(
    const core::AnimationTrack& track, std::size_t index, bool departure) {
  const auto& a = track.keys[index]; const auto& b = track.keys[index + 1];
  const auto& p = *(departure ? a.departure_procedure : a.procedure);
  if (a.value == b.value) return {};
  double time = p.peak_time;
  if (!core::elastic_return_crossing(p)) {
    const bool accent = p.family == core::MotionFamily::recoil || p.family == core::MotionFamily::double_hit;
    auto zero = a, one = a;
    (departure ? zero.departure_procedure : zero.procedure)->amount = 0;
    (departure ? one.departure_procedure : one.procedure)->amount = 1;
    const auto displacement = [&](double t) {
      if (accent) return std::abs(core::sample_animation_transition(one, t) - core::sample_animation_transition(zero, t));
      const double value = core::sample_animation_procedure(p, t);
      return std::max(-value, value - 1);
    };
    double best{};
    for (int j = 1; j < 128; ++j) {
      const double t = j / 128.0, score = displacement(t);
      if (score > best) { best = score; time = t; }
    }
    if (best <= 1e-8) return {};
    double lo = std::max(0.0, time - 1.0 / 128), hi = std::min(1.0, time + 1.0 / 128);
    for (int j = 0; j < 28; ++j) {
      const double x = std::lerp(lo, hi, 1.0 / 3), y = std::lerp(lo, hi, 2.0 / 3);
      if (displacement(x) > displacement(y)) hi = y; else lo = x;
    }
    time = (lo + hi) / 2;
    if (accent) {
      const double frame = std::lerp(a.frame, b.frame, time);
      const auto value = core::sample_track(track, frame);
      return value ? std::optional{core::Point{frame, std::get<double>(*value)}} : std::nullopt;
    }
  }
  time = core::animation_motion_feature_time(a, departure, time);
  if (time < 0 || time > 1) return {};
  const double frame = std::lerp(a.frame, b.frame, time);
  const auto value = core::sample_track(track, frame);
  return value ? std::optional{core::Point{frame, std::get<double>(*value)}} : std::nullopt;
}

std::vector<MotionProfileControl> motion_profile_controls(core::EditorServices& editor) {
  std::vector<MotionProfileControl> result;
  const auto& doc = editor.session.document();
  const auto visible = editor.timeline.visible_animation_tracks();
  for (const auto& ref : core::motion_key_side_targets(doc, editor.timeline.timeline_selection().keys, core::MotionKeySide::both)) {
    const auto* track = doc.find_container_animation_track(ref.track);
    if (!track || !track->enabled || track->value_type != core::AnimationValueType::number ||
        std::ranges::find(visible, track) == visible.end() ||
        !core::animation_component_editable(doc, {track->owner, track->property})) continue;
    const auto affected = core::animation_affected_owners(doc, track->owner);
    if (!std::ranges::any_of(affected, [&](const auto& id) {
          return std::ranges::find(editor.session.inspected_selection().ordered, id) != editor.session.inspected_selection().ordered.end();
        })) continue;
    const auto it = std::ranges::find(track->keys, ref.key, &core::AnimationKey::id);
    if (it == track->keys.end() || std::next(it) == track->keys.end()) continue;
    const auto index = static_cast<std::size_t>(it - track->keys.begin());
    const auto& a = *it; const auto& b = *std::next(it);
    const double span = b.frame - a.frame;
    for (const bool departure : {true, false}) {
      const auto& profile = departure ? a.departure_procedure : a.procedure;
      if (!profile) continue;
      const auto& p = *profile;
      const auto add = [&](int kind, double frame) {
        MotionProfileTarget target{ref, track->owner, p, a.motion_connection};
        auto group = std::ranges::find_if(result, [&](const auto& h) {
          const auto& q = h.targets.front().procedure;
          return h.kind == kind && h.departure == departure && h.first == a.frame && h.last == b.frame &&
              q.family == p.family && q.direction == p.direction && q.return_crossing == p.return_crossing;
        });
        if (group == result.end()) result.push_back({kind, departure, false, a.frame, b.frame, frame, {target}});
        else {
          group->mixed |= !same_control_value(kind, group->targets.front(), target);
          group->targets.push_back(std::move(target));
        }
      };
      const bool sole = !a.procedure || !a.departure_procedure;
      if (!core::elastic_return_crossing(p)) {
        if (departure || sole) add(0, a.frame + span * p.departure);
        if (!departure || sole) add(1, b.frame - span * p.arrival);
      }
      if (p.family == core::MotionFamily::back || p.family == core::MotionFamily::elastic ||
          p.family == core::MotionFamily::recoil || p.family == core::MotionFamily::double_hit) {
        const auto peak = motion_amount_feature(*track, index, departure);
        // Zero amplitude still needs a way back to a nonzero value.
        add(2, peak ? peak->x : a.frame + span * core::animation_motion_feature_time(a, departure, p.peak_time));
        if (core::elastic_return_crossing(p)) add(7, a.frame + span * core::animation_motion_feature_time(a, departure, p.peak_time));
      }
      if (core::animation_arrival_profile(a) == &p && core::elastic_return_crossing(p)) {
        const auto rebound = core::animation_tail_extremum(*track, index);
        add(3, rebound ? rebound->x : b.frame);
        add(4, core::animation_tail_end(*track, index));
      }
      if (!sole) add(departure ? 5 : 6, a.frame + span * (departure ? a.motion_connection.left : a.motion_connection.right));
    }
  }
  return result;
}

QString motion_profile_control_label(const MotionProfileControl& h) {
  static const QStringList names{QStringLiteral("Departure influence"), QStringLiteral("Arrival influence"),
      QStringLiteral("Amplitude"), QStringLiteral("Rebound spacing"), QStringLiteral("Tail duration"),
      QStringLiteral("Outgoing handoff"), QStringLiteral("Incoming handoff"), QStringLiteral("Peak time")};
  const auto& p = h.targets.front().procedure;
  QString value;
  if (h.kind == 2) value = QString::number(p.amount, 'g', 4);
  else if (h.kind == 3) value = QString::number(p.oscillations, 'g', 4);
  else if (h.kind == 4) value = QString::number(p.tail, 'g', 4) + QStringLiteral(" intervals (requested)");
  else if (h.kind == 7) value = QString::number(p.peak_time, 'g', 4);
  else value = QString::number(h.kind == 0 ? p.departure : h.kind == 1 ? p.arrival :
      h.kind == 5 ? h.targets.front().connection.left : h.targets.front().connection.right, 'g', 4);
  return QStringLiteral("%1 · %2 · %3–%4 · %5%6 (%7 channels). %8. Right-click to reset.")
      .arg(h.departure ? QStringLiteral("Outgoing") : QStringLiteral("Incoming"), names[h.kind])
      .arg(h.first, 0, 'g', 8).arg(h.last, 0, 'g', 8).arg(h.mixed ? QStringLiteral("Mixed · ") : QString{}, value)
      .arg(h.targets.size()).arg(QStringLiteral("Drag left or right"));
}

void paint_motion_profile_control(QPainter& p, const MotionProfileControl& h) {
  p.setRenderHint(QPainter::Antialiasing);
  p.setPen(QPen(QColor("#f4d8ad"), 1.5, h.mixed ? Qt::DashLine : Qt::SolidLine));
  p.setBrush(Qt::NoBrush);
  const QRectF r(h.point.x()-5, h.point.y()-5, 10, 10);
  if (h.kind != 2 && h.kind != 3) {
    const double direction = h.kind == 1 || h.kind == 6 ? -1 : 1;
    p.drawPolygon(QPolygonF{h.point+QPointF(-direction*4,-5), h.point+QPointF(direction*5,0), h.point+QPointF(-direction*4,5)});
  } else p.drawEllipse(r);
}

std::optional<std::size_t> motion_profile_control_at(const std::vector<MotionProfileControl>& controls, QPointF p) {
  std::optional<std::size_t> result;
  double best = 9;
  for (std::size_t i = 0; i < controls.size(); ++i) {
    const double d = QLineF(p, controls[i].point).length();
    if (d <= best) { best = d; result = i; }
  }
  return result;
}
} // namespace vecto::ui::windows
