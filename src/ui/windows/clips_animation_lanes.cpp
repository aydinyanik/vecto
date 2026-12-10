#include "clips_animation_lanes.hpp"

#include "animation_clip_events_controls.hpp"
#include "ui_theme_colors.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/timeline_commands.hpp"

#include <QtGui/QPainter>
#include <QtGui/QPen>
#include <QtWidgets/QWidget>

#include <algorithm>
#include <cmath>

namespace vecto::ui::windows {
namespace {
constexpr double kEdgeGrab = 6.0;

// GAME-031: short ticks at the bar's bottom edge where the clip's Action fires its events, in
// every cycle with Repeat; the selected events' ticks in the clip-selection colour. Display only.
void paint_event_ticks(QPainter& painter, const QWidget& widget, const ClipsAnimationLanes::Geometry& geometry,
                       const core::AnimationClip& clip, const core::AnimationSource& source, const QRectF& bar) {
  if (bar.width() < 8) return;  // too short to show where anything fires
  const auto& chosen = selected_animation_events();
  const bool repeats = clip.repeat && clip.cycle_length > 0.0;
  const auto tick = [&](double scene) {
    if (scene < clip.start - 1e-6 || scene > clip.end + 1e-6) return;
    // An event on the clip's first or last frame is drawn just inside the bar's border.
    const double x = std::clamp(geometry.x_of_seconds(scene / geometry.fps), bar.left() + 3, bar.right() - 3);
    painter.drawLine(QPointF(x, bar.bottom() - 7), QPointF(x, bar.bottom() - 1));
  };
  for (const bool selected_pass : {false, true}) {
    painter.setPen(selected_pass ? QPen(theme_color(QColor("#d89545"), &widget), 2.0)
                                 : QPen(theme_color(QColor("#e6dcff"), &widget), 1.0));
    for (const auto& event : source.events) {
      const bool selected = std::ranges::find(chosen, event.id) != chosen.end();
      if (selected != selected_pass) continue;
      const double base = core::animation_clip_scene_time(clip, event.frame);
      if (!repeats) {
        tick(base);
        continue;
      }
      // A repeated clip plays only its cycle's source frames.
      if (event.frame < clip.cycle_start || event.frame > clip.cycle_end) continue;
      const double first = std::ceil((clip.start - base) / clip.cycle_length);
      const double last = std::floor((clip.end - base) / clip.cycle_length);
      // Bounded, however short the cycle is drawn.
      for (double cycle = first; cycle <= last && cycle - first < 4096.0; cycle += 1.0)
        tick(base + cycle * clip.cycle_length);
    }
  }
}
}  // namespace

void ClipsAnimationLanes::collect(const core::Uuid& board) {
  lanes_.clear();
  const auto& document = editor_.session.document();
  const auto* artboard = document.find_artboard(board);
  if (!artboard) return;
  std::vector<core::Uuid> order;
  const auto visit = [&](auto&& self, const core::Uuid& id) -> void {
    order.push_back(id);
    if (const auto* children = document.children_of(id))
      for (const auto& child : *children) self(self, child);
  };
  for (const auto& id : artboard->children) visit(visit, id);
  const auto rank = [&](const core::Uuid& id) {
    return static_cast<std::size_t>(std::ranges::find(order, id) - order.begin());
  };
  for (const auto& clip : document.animation_clips()) {
    if (std::ranges::find(order, clip.root) == order.end()) continue;
    auto lane = std::ranges::find_if(lanes_, [&](const Lane& entry) {
      return entry.root == clip.root && entry.layer == clip.layer;
    });
    if (lane == lanes_.end()) {
      const auto root = document.name_of(clip.root);
      std::string name(root);
      if (clip.layer)
        if (const auto* layer = document.find_animation_layer(*clip.layer)) name += " · " + layer->name;
      lanes_.push_back({std::move(name), clip.root, clip.layer, {}});
      lane = std::prev(lanes_.end());
    }
    lane->clips.push_back(clip.id);
  }
  // Hierarchy order, and Base before layers within a root.
  std::ranges::stable_sort(lanes_, [&](const Lane& a, const Lane& b) {
    if (a.root != b.root) return rank(a.root) < rank(b.root);
    return !a.layer && b.layer;
  });
}

std::optional<std::pair<double, double>> ClipsAnimationLanes::span_seconds(double fps) const {
  std::optional<std::pair<double, double>> span;
  const auto& document = editor_.session.document();
  for (const auto& lane : lanes_)
    for (const auto& id : lane.clips)
      if (const auto* clip = document.find_animation_clip(id)) {
        const double first = clip->start / fps;
        const double last = clip->end / fps;
        span = span ? std::pair{std::min(span->first, first), std::max(span->second, last)} : std::pair{first, last};
      }
  return span;
}

QRectF ClipsAnimationLanes::bar_rect(const core::AnimationClip& clip, int lane, const Geometry& geometry) const {
  const auto row = geometry.lane_rect(lane);
  const double left = geometry.x_of_seconds(clip.start / geometry.fps);
  const double right = geometry.x_of_seconds(clip.end / geometry.fps);
  return QRectF(QPointF(left, row.top() + 6), QPointF(std::max(right, left + 4.0), row.bottom() - 6));
}

void ClipsAnimationLanes::paint(QPainter& painter, const QWidget& widget, const Geometry& geometry) const {
  const auto& document = editor_.session.document();
  const auto& selected = editor_.timeline.timeline_selection().clips;
  const auto edited = editor_.timeline.source_edit_clip();
  for (std::size_t index = 0; index < lanes_.size(); ++index) {
    const auto& lane = lanes_[index];
    const auto row = geometry.lane_rect(static_cast<int>(index));
    for (const auto& id : lane.clips) {
      const auto* clip = document.find_animation_clip(id);
      if (!clip) continue;
      const auto rect = bar_rect(*clip, static_cast<int>(index), geometry);
      // Inherit continues the mapping outside the clip; a thin line shows how far it reaches.
      painter.setPen(QPen(theme_color(QColor("#8a7fb8"), &widget), 1.0, Qt::DashLine));
      const double middle = rect.center().y();
      if (clip->before == core::AnimationClipPolicy::inherit)
        painter.drawLine(QPointF(row.left(), middle), QPointF(rect.left(), middle));
      if (clip->after == core::AnimationClipPolicy::inherit)
        painter.drawLine(QPointF(rect.right(), middle), QPointF(row.right(), middle));
      const bool is_selected = std::ranges::find(selected, id) != selected.end();
      painter.setBrush(theme_color(lane.layer ? QColor("#4b5f86") : QColor("#5a4c86"), &widget));
      painter.setPen(QPen(theme_color(is_selected || edited == id ? QColor("#d89545") : QColor("#8c86a6"), &widget),
                          is_selected ? 2.0 : 1.0));
      painter.drawRoundedRect(rect, 3, 3);
      // Repeat marks each cycle boundary inside the bar.
      if (clip->repeat && clip->cycle_length > 0.0) {
        painter.setPen(QPen(theme_color(QColor("#c8c0e6"), &widget), 1.0, Qt::DotLine));
        const double first = std::ceil((clip->start - clip->origin) / clip->cycle_length);
        for (double cycle = first; clip->origin + cycle * clip->cycle_length < clip->end; cycle += 1.0) {
          const double x = geometry.x_of_seconds((clip->origin + cycle * clip->cycle_length) / geometry.fps);
          if (x > rect.left() + 1 && x < rect.right() - 1) painter.drawLine(QPointF(x, rect.top() + 3), QPointF(x, rect.bottom() - 3));
        }
      }
      // Blend In and Blend Out ramps, where they apply.
      painter.setPen(QPen(theme_color(QColor("#e6dcff"), &widget), 1.0));
      const double frame = editor_.timeline.current_frame();
      if (clip->before != core::AnimationClipPolicy::inherit)
        if (const double in = core::animation_clip_blend_in_at(document, *clip, frame); in > 0.0) {
          const double x = geometry.x_of_seconds((clip->start + in) / geometry.fps);
          painter.drawLine(QPointF(rect.left(), rect.bottom()), QPointF(std::min(x, rect.right()), rect.top()));
        }
      if (clip->after != core::AnimationClipPolicy::inherit)
        if (const double out = core::animation_clip_blend_out_at(document, *clip, frame); out > 0.0) {
          const double x = geometry.x_of_seconds((clip->end - out) / geometry.fps);
          painter.drawLine(QPointF(std::max(x, rect.left()), rect.top()), QPointF(rect.right(), rect.bottom()));
        }
      // GAME-031: the Action's events.
      if (const auto* source = document.find_animation_source(clip->source); source && !source->events.empty())
        paint_event_ticks(painter, widget, geometry, *clip, *source, rect);
      // A clip bound to a removed object, or overlapped by two others on a channel, is diagnosed.
      const bool missing = std::ranges::any_of(clip->bindings, [&](const core::AnimationClipBinding& binding) {
        return !document.contains_node(binding.target);
      }) || !core::animation_clip_overlap_refusal(document, {id}).empty();
      QString name = QString::fromStdString(core::animation_clip_name(document, *clip));
      if (missing) name = QStringLiteral("⚠ ") + name;
      painter.setPen(theme_color(QColor("#eeeeee"), &widget));
      painter.drawText(rect.adjusted(8, 0, -8, 0), Qt::AlignVCenter, name);
    }
  }
}

core::ActionResult ClipsAnimationLanes::begin_drag(const Hit& hit, bool alt, bool stretch, double press_frame) {
  Drag drag;
  drag.anchor = hit.clip;
  drag.press_frame = press_frame;
  switch (hit.part) {
    case Part::body: drag.kind = DragKind::move; break;
    case Part::start_edge: drag.kind = stretch ? DragKind::stretch_start : DragKind::trim_start; break;
    case Part::end_edge: drag.kind = stretch ? DragKind::stretch_end : DragKind::trim_end; break;
  }
  auto clips = editor_.timeline.selected_animation_clips();
  if (std::ranges::find(clips, hit.clip) == clips.end()) clips = {hit.clip};
  // Alt on the body drops copies sharing the sources, and the drag moves them.
  if (alt && hit.part == Part::body) {
    std::vector<core::Uuid> copies;
    const auto result = editor_.timeline.duplicate_animation_clips(clips, 0.0, &copies);
    if (!result.ok) return result;
    const auto at = std::ranges::find(clips, hit.clip) - clips.begin();
    drag.anchor = copies[static_cast<std::size_t>(at)];
    clips = std::move(copies);
  }
  const auto& document = editor_.session.document();
  for (const auto& id : clips)
    if (const auto* clip = document.find_animation_clip(id)) drag.original.emplace_back(id, core::animation_clip_timing(*clip));
  // Snap targets: the playhead and the edges of every clip not being dragged.
  drag.targets.push_back(editor_.timeline.current_frame());
  for (const auto& clip : document.animation_clips()) {
    if (std::ranges::find(clips, clip.id) != clips.end()) continue;
    drag.targets.push_back(clip.start);
    drag.targets.push_back(clip.end);
  }
  drag_ = std::move(drag);
  return {true, {}};
}

double ClipsAnimationLanes::snapped(double edge, double snap_frames, bool* hit) const {
  double best = std::round(edge);
  double distance = snap_frames;
  if (hit) *hit = false;
  for (const double target : drag_->targets)
    if (const double gap = std::abs(target - edge); gap < distance) {
      distance = gap;
      best = target;
      if (hit) *hit = true;
    }
  return best;
}

void ClipsAnimationLanes::drag_to(double frame, double snap_frames) {
  if (!drag_) return;
  const auto anchor = std::ranges::find(drag_->original, drag_->anchor, &std::pair<core::Uuid, core::AnimationClipTiming>::first);
  if (anchor == drag_->original.end()) return;
  const auto& base = anchor->second;
  const double delta = frame - drag_->press_frame;
  std::vector<std::pair<core::Uuid, core::AnimationClipTiming>> edits;
  switch (drag_->kind) {
    case DragKind::move: {
      // An edge near a target snaps to it, the nearer edge first; otherwise the start lands on a whole frame.
      bool start_hit = false;
      bool end_hit = false;
      const double start = snapped(base.start + delta, snap_frames, &start_hit) - base.start;
      const double end = snapped(base.end + delta, snap_frames, &end_hit) - base.end;
      double moved = start;
      if (end_hit && (!start_hit || std::abs(end - delta) < std::abs(start - delta))) moved = end;
      for (const auto& [id, timing] : drag_->original) edits.emplace_back(id, core::animation_clip_moved(timing, moved));
      break;
    }
    case DragKind::trim_start:
    case DragKind::trim_end: {
      const bool start = drag_->kind == DragKind::trim_start;
      const double edge = snapped((start ? base.start : base.end) + delta, snap_frames);
      const double change = edge - (start ? base.start : base.end);
      for (auto [id, timing] : drag_->original) {
        if (start) timing.start = std::min(timing.start + change, timing.end - 1.0);
        else timing.end = std::max(timing.end + change, timing.start + 1.0);
        edits.emplace_back(id, timing);
      }
      break;
    }
    case DragKind::stretch_start:
    case DragKind::stretch_end: {
      const bool start = drag_->kind == DragKind::stretch_start;
      const double length = base.end - base.start;
      const double edge = snapped((start ? base.start : base.end) + delta, snap_frames);
      const double factor = std::max(start ? (base.end - edge) / length : (edge - base.start) / length, 1.0 / length);
      for (const auto& [id, timing] : drag_->original) {
        auto stretched = core::animation_clip_stretched(timing, factor);
        // Stretching from the start keeps the end where it is.
        if (start) stretched = core::animation_clip_moved(stretched, timing.end - stretched.end);
        edits.emplace_back(id, stretched);
      }
      break;
    }
  }
  const auto result = editor_.timeline.stream_animation_clip_timings(edits);
  // A refused position (a third overlap) keeps the last one that worked.
  drag_->refusal = result.ok ? QString{} : QString::fromStdString(result.message);
}

QString ClipsAnimationLanes::end_drag() {
  if (!drag_) return {};
  auto refusal = std::move(drag_->refusal);
  drag_.reset();
  return refusal;
}

std::optional<ClipsAnimationLanes::Hit> ClipsAnimationLanes::hit(QPointF point, const Geometry& geometry) const {
  const auto& document = editor_.session.document();
  // Later clips draw on top, so they win.
  for (std::size_t index = lanes_.size(); index-- > 0;) {
    if (!geometry.lane_rect(static_cast<int>(index)).contains(point)) continue;
    const auto& clips = lanes_[index].clips;
    for (auto it = clips.rbegin(); it != clips.rend(); ++it) {
      const auto* clip = document.find_animation_clip(*it);
      if (!clip) continue;
      const auto rect = bar_rect(*clip, static_cast<int>(index), geometry);
      if (!rect.adjusted(-kEdgeGrab / 2, 0, kEdgeGrab / 2, 0).contains(point)) continue;
      const bool narrow = rect.width() < 3 * kEdgeGrab;
      if (!narrow && std::abs(point.x() - rect.left()) < kEdgeGrab) return Hit{*it, Part::start_edge};
      if (!narrow && std::abs(point.x() - rect.right()) < kEdgeGrab) return Hit{*it, Part::end_edge};
      return Hit{*it, Part::body};
    }
  }
  return std::nullopt;
}

}  // namespace vecto::ui::windows
