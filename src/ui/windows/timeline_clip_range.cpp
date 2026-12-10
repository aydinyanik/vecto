#include "timeline_clip_range.hpp"
#include "attribute_help.hpp"
#include "attribute_tooltips.hpp"
#include "latest_pointer_frame_coalescer.hpp"
#include "ui_icons.hpp"
#include "ui_theme_colors.hpp"
#include "ui_theme.hpp"
#include "../field_menu_command.hpp"
#include "../system_cursor.hpp"
#include "../tablet_input.hpp"
#include "vecto/core/artboard_commands.hpp"
#include "vecto/core/artboard_render_settings.hpp"
#include "vecto/core/composition_time.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/editorial_commands.hpp"
#include "vecto/core/published_frame.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/speed_integral.hpp"
#include "vecto/core/timeline_commands.hpp"
#include "vecto/core/video_time_map.hpp"
#include <QtGui/QContextMenuEvent>
#include <QtGui/QKeyEvent>
#include <QtGui/QMouseEvent>
#include <QtGui/QPainter>
#include <QtWidgets/QMenu>
#include <algorithm>
#include <cmath>
#include <limits>

namespace vecto::ui::windows {
namespace {
struct Clips {
  std::vector<core::ClipTimingEdit> media;
  std::vector<double> media_ends;
  std::vector<core::CompositionTimingEdit> compositions;
  double start{std::numeric_limits<double>::infinity()}, end{-std::numeric_limits<double>::infinity()};
  bool locked{};
  bool valid() const { return std::isfinite(start) && std::isfinite(end) && end > start; }
};
Clips selected_clips(core::EditorServices& editor) {
  Clips result;
  const auto& document = editor.session.document();
  const auto* sampled = editor.frame.sampled_document();
  const auto& evaluated = sampled ? *sampled : document;
  for (const auto& id : editor.session.selection().ordered) {
    const auto* board = document.owning_artboard(id);
    if (!board || board->id != editor.session.active_artboard_id()) continue;
    double start{}, end{};
    if (const auto* image = document.raster.find_image(id); image && image->video) {
      start = image->video->start_seconds; end = core::video_clip_end(document, *image);
      result.media.push_back({id, *image->video});
      result.media_ends.push_back(end);
    } else if (const auto* group = evaluated.find_group(id); group && group->composition) {
      start = group->composition->in_seconds; end = group->composition->out_seconds;
      result.compositions.push_back({id, *group->composition});
    } else continue;
    result.locked |= document.effective_lock(id, core::LockScope::full_branch);
    result.start = std::min(result.start, start); result.end = std::max(result.end, end);
  }
  return result;
}
core::ActionResult fit_render_range(core::EditorServices& editor) {
  const auto clips = selected_clips(editor);
  const auto* board = editor.session.document().find_artboard(editor.session.active_artboard_id());
  if (!clips.valid() || !board) return {false, "Select a video, audio or composition clip first"};
  auto edited = *board;
  auto* setting = core::active_render_setting(edited);
  if (!setting) return {false, "No active render setting"};
  // Clips use a half-open seconds interval; output uses inclusive sampled frames.
  const auto first = std::ceil(clips.start * board->timeline.fps - 1e-7);
  const auto last = std::ceil(clips.end * board->timeline.fps - 1e-7) - 1;
  if (first < -1e9 || last > 1e9 || last < first) return {false, "Clip span contains no supported output frames"};
  setting->request.frames = core::RenderFrameMode::custom;
  setting->request.start = static_cast<std::int64_t>(first);
  setting->request.end = static_cast<std::int64_t>(last);
  setting->request.step = 1;
  edited.timeline.playback_start = static_cast<std::int32_t>(first);
  edited.timeline.playback_end = static_cast<std::int32_t>(last);
  const auto result = editor.artboards.apply_render_settings(edited);
  if (!result.ok) return result;
  (void)editor.timeline.set_preview_range(edited.timeline.playback_start, edited.timeline.playback_end);
  return editor.timeline.set_current_frame(std::clamp(editor.timeline.current_frame(),
      edited.timeline.playback_start, edited.timeline.playback_end));
}
double source_delta(const core::Document& document, const core::ClipTimingEdit& clip, double from, double delta, double fps) {
  const auto& timing = clip.timing;
  if (timing.retime.mode != core::VideoRetimeMode::speed) return delta;
  const auto* track = document.find_raw_only_animation_track(clip.id, "retime.speed");
  if (track && track->enabled && !track->keys.empty())
    return core::speed_track_integral(*track, from*fps, (from+delta)*fps, timing.retime.speed, .1, 100000)/(100*fps);
  return delta*timing.retime.speed/100.;
}
}

void append_clip_render_range_action(QMenu& menu, QWidget* owner, core::EditorServices& editor, ClipRangeCommand command) {
  menu.setToolTipsVisible(true);
  auto* action = menu.addAction(QStringLiteral("Fit Render Range to Selected Clips"));
  action->setObjectName(QStringLiteral("timelineFitRenderRangeToClips"));
  action->setToolTip(attribute_tooltip(QStringLiteral("timeline.clip.fit_render_range")));
  action->setEnabled(selected_clips(editor).valid());
  QObject::connect(action, &QAction::triggered, owner, [owner, &editor, command = std::move(command)] {
    ui::run_field_menu_command(owner, owner, [&editor, command] { command(fit_render_range(editor)); });
  });
}

struct TimelineClipRange::State {
  core::EditorServices& editor;
  ClipRangeCommand command;
  std::function<double(double)> frame_x, frame_at;
  LatestPointerFrameCoalescer pointer;
  Clips clips, baseline;
  std::vector<core::Uuid> owners;
  core::Uuid board;
  std::uint64_t session{};
  double press_frame{}, fps{};
  bool dragging{}, end{}, moving{};
  State(TimelineClipRange* owner, core::EditorServices& services, ClipRangeCommand callback,
        std::function<double(double)> x, std::function<double(double)> frame)
      : editor(services), command(std::move(callback)), frame_x(std::move(x)), frame_at(std::move(frame)),
        pointer(owner, [owner](QPointF point) { owner->apply(point); }) {}
};

TimelineClipRange::TimelineClipRange(core::EditorServices& editor, ClipRangeCommand command,
    std::function<double(double)> frame_x, std::function<double(double)> frame_at, QWidget* parent)
    : QWidget(parent), state_(std::make_unique<State>(this, editor, std::move(command), std::move(frame_x), std::move(frame_at))) {
  setObjectName(QStringLiteral("timelineClipRange"));
  setAccessibleName(QStringLiteral("Selected clip START and END trim handles"));
  bind_attribute_help(this, QStringLiteral("timeline.clip.trim"));
  setFocusPolicy(Qt::StrongFocus); setMouseTracking(true);
  ui::TabletInput::enable_mouse_capture(*this);
}
TimelineClipRange::~TimelineClipRange() { cancel(); }

bool TimelineClipRange::refresh() {
  auto& s = *state_;
  if (s.dragging && (s.owners != s.editor.session.selection().ordered || s.board != s.editor.session.active_artboard_id() ||
      s.session != s.editor.session.document_session_generation())) cancel();
  s.clips = selected_clips(s.editor);
  setVisible(s.clips.valid()); update();
  return s.clips.valid();
}
QPointF TimelineClipRange::handlePoint(bool end) const {
  const auto& s = *state_;
  const auto x = s.frame_x((end ? s.clips.end : s.clips.start) * s.editor.timeline.active_timeline().fps);
  return {std::clamp(x, 7., std::max(7., width()-7.)), height()/2.};
}
int TimelineClipRange::hit(QPointF point) const {
  if (!state_->clips.valid() || state_->clips.locked) return -1;
  const auto a = handlePoint(false), b = handlePoint(true);
  const auto da = std::abs(point.x()-a.x()), db = std::abs(point.x()-b.x());
  if (da <= 7 && da <= db) return 0;
  if (db <= 7) return 1;
  return point.x() > a.x() && point.x() < b.x() ? 2 : -1;
}
void TimelineClipRange::paintEvent(QPaintEvent*) {
  QPainter painter(this); painter.fillRect(rect(), neutral_theme_color(QColor("#15191C")));
  if (!state_->clips.valid()) return;
  const auto color = theme_color(QColor(state_->clips.locked ? "#77736f" : "#E9A44B"));
  const auto start = handlePoint(false), end = handlePoint(true);
  auto line_color = state_->clips.locked ? color
      : QColor(is_light_theme(ui_theme()) ? "#8A652B" : "#B38A45");
  line_color.setAlpha(150);
  painter.setPen(QPen(line_color, 2)); painter.drawLine(start, end);
  painter.setFont(font());
  for (bool out : {false, true}) {
    const auto point = out ? end : start;
    if (point.x() < 0 || point.x() > width()) continue;
    const QRect icon(qRound(point.x())-6, qRound(point.y())-6, 12, 12);
    painter.fillRect(icon, neutral_theme_color(QColor("#15191C")));
    ui_icon(out ? u"clip-out" : u"clip-in", {12,12}, color.name().toUtf8(), devicePixelRatioF()).paint(&painter, icon);
  }

}
void TimelineClipRange::mousePressEvent(QMouseEvent* event) {
  auto& s = *state_;
  if (event->button() != Qt::LeftButton || s.editor.session.transaction_active()) return;
  const auto edge = hit(event->position()); if (edge < 0) return;
  s.baseline = selected_clips(s.editor); if (!s.baseline.valid() || s.baseline.locked) return;
  const auto result = s.editor.session.begin_transaction(edge == 2 ? "Move Selected Clips" : "Trim Selected Clips");
  if (!result.ok) { s.command(result); return; }
  s.owners = s.editor.session.selection().ordered; s.board = s.editor.session.active_artboard_id();
  s.session = s.editor.session.document_session_generation();
  s.press_frame = s.frame_at(event->position().x()); s.fps = s.editor.timeline.active_timeline().fps;
  s.end = edge == 1; s.moving = edge == 2; s.dragging = true; s.pointer.begin_gesture(); setFocus(); grabMouse(); event->accept();
}
void TimelineClipRange::apply(QPointF point) {
  auto& s = *state_; if (!s.dragging) return;
  double delta = std::round(s.frame_at(point.x())-s.press_frame) / s.fps;
  double lo = -1e6, hi = 1e6;
  for (std::size_t i = 0; i < s.baseline.media.size(); ++i) {
    const auto& item = s.baseline.media[i]; const auto& v = item.timing;
    if (s.moving) { lo = std::max(lo,-1e6-v.start_seconds); hi = std::min(hi,1e6-v.start_seconds); continue; }
    const auto out = core::video_source_out(v);
    const auto from = s.end ? s.baseline.media_ends[i] : v.start_seconds;
    const auto allowed = [&](double d) {
      const auto source = source_delta(s.editor.session.document(),item,from,d,s.fps);
      return std::isfinite(source) && (s.end ? source > v.source_in-out && source <= v.duration_seconds-out
          : source >= -v.source_in && source < out-v.source_in);
    };
    if (!allowed(delta)) {
      double accepted = 0, rejected = delta;
      for (int iteration = 0; iteration < 48; ++iteration) {
        const auto middle = (accepted+rejected)/2;
        if (allowed(middle)) accepted = middle; else rejected = middle;
      }
      delta = accepted;
    }
    if (s.end) lo = std::max(lo,v.start_seconds-from+std::min(1/s.fps,from-v.start_seconds));
    else hi = std::min(hi,s.baseline.media_ends[i]-from-std::min(1/s.fps,s.baseline.media_ends[i]-from));
  }
  for (const auto& item : s.baseline.compositions) {
    const auto& v = item.timing;
    if (s.moving) { lo = std::max(lo,-1e6-v.in_seconds); hi = std::min(hi,1e6-v.out_seconds); continue; }
    if (s.end) lo = std::max(lo,v.in_seconds-v.out_seconds+1/s.fps);
    else hi = std::min(hi,v.out_seconds-v.in_seconds-1/s.fps);
  }
  delta = std::clamp(delta,lo,std::max(lo,hi));
  auto media = s.baseline.media;
  for (std::size_t i = 0; i < media.size(); ++i) {
    auto& item = media[i];
    if (s.moving) { item.timing.start_seconds += delta; continue; }
    const auto from = s.end ? s.baseline.media_ends[i] : item.timing.start_seconds;
    const auto source = source_delta(s.editor.session.document(),item,from,delta,s.fps);
    if (s.end) item.timing.source_out = core::video_source_out(item.timing)+source;
    else { item.timing.start_seconds += delta; item.timing.source_in += source; }
  }
  auto compositions = s.baseline.compositions;
  for (auto& item : compositions) {
    if (s.moving) { item.timing.in_seconds += delta; item.timing.out_seconds += delta; continue; }
    if (s.end) item.timing.out_seconds += delta;
    else {
      const auto in = item.timing.in_seconds;
      item.timing.in_seconds += delta;
      item.timing.source_offset_seconds += core::composition_elapsed_seconds(s.editor.session.document(), item.id, in, in+delta, item.timing.speed);
    }
  }
  auto result = media.empty() ? core::ActionResult{true,{}} : s.editor.editorial.stream_clip_timing(media);
  if (result.ok && !compositions.empty()) result = s.editor.artboards.stream_composition_timing(compositions);
  if (!result.ok) cancel();
  s.command(result); refresh();
}
void TimelineClipRange::mouseMoveEvent(QMouseEvent* event) {
  if (state_->dragging) state_->pointer.offer(event->position());
  else setCursor(system_cursor(hit(event->position()) >= 0 ? Qt::SizeHorCursor : Qt::ArrowCursor));
}
void TimelineClipRange::mouseReleaseEvent(QMouseEvent* event) {
  auto& s = *state_;
  if (!s.dragging || event->button() != Qt::LeftButton) return;
  s.pointer.flush(event->position()); if (!s.dragging) return;
  s.dragging = false; releaseMouse(); s.command(s.editor.session.commit_transaction()); refresh();
}
void TimelineClipRange::cancel() {
  auto& s = *state_; s.pointer.discard(); if (!s.dragging) return;
  s.dragging = false; if (mouseGrabber() == this) releaseMouse();
  if (s.session == s.editor.session.document_session_generation() && s.editor.session.transaction_active())
    s.command(s.editor.session.cancel_transaction());
}
void TimelineClipRange::keyPressEvent(QKeyEvent* event) {
  if (event->key() == Qt::Key_Escape) { cancel(); refresh(); event->accept(); return; }
  if (event->matches(QKeySequence::Undo) || event->matches(QKeySequence::Redo)) {
    cancel(); state_->command(event->matches(QKeySequence::Redo) ? state_->editor.session.redo() : state_->editor.session.undo()); return;
  }
  QWidget::keyPressEvent(event);
}
void TimelineClipRange::contextMenuEvent(QContextMenuEvent* event) {
  QMenu menu(this); append_clip_render_range_action(menu, this, state_->editor, state_->command);
  append_attribute_help(menu, this); menu.exec(event->globalPos());
}
void TimelineClipRange::hideEvent(QHideEvent*) { cancel(); }
bool TimelineClipRange::event(QEvent* event) {
  if (event->type() == QEvent::WindowDeactivate || event->type() == QEvent::UngrabMouse) cancel();
  if (event->type() == QEvent::ShortcutOverride) {
    const auto* key = static_cast<QKeyEvent*>(event);
    if (key->key() == Qt::Key_Escape || key->matches(QKeySequence::Undo) || key->matches(QKeySequence::Redo)) { event->accept(); return true; }
  }
  return QWidget::event(event);
}
} // namespace vecto::ui::windows
