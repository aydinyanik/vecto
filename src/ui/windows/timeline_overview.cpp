#include "timeline_overview.hpp"
#include "timeline_clip_range.hpp"
#include "timeline_key_selection_bar.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/timeline_commands.hpp"
#include "vecto/core/motion_commands.hpp"
#include "visible_timer.hpp"
#include "ui_icons.hpp"
#include "../system_cursor.hpp"
#include "../tablet_input.hpp"
#include <QtGui/QContextMenuEvent>

namespace vecto::ui::windows {

TimelineOverview::TimelineOverview(core::EditorServices& editor, Command command, QWidget* parent)
  : QWidget(parent), editor_(editor), command_(std::move(command)),
      scrub_updates_(this, [this](QPointF point) {
        if (gesture_ == Gesture::scrub) scrub(point);
      }, false), motion_gesture_(this, editor, [this](const auto& result) {
        command_(result); refresh();
      }) {
  ui::TabletInput::enable_mouse_capture(*this);
  setObjectName(QStringLiteral("timelineOverview"));
  setAccessibleName(QStringLiteral("Timeline ruler and selected object keys"));
  // The ruler, playhead and keys never show hover help, including help inherited from an ancestor.
  setProperty("attributeHelpExcluded", true);
  setAccessibleDescription(QStringLiteral("Upper ruler scrubs time. Lower strip selects and moves keys; drag empty space to select a range. Drag range ends to scale. Ctrl duplicates, Alt scales both ends, Shift moves only the selection region. Escape cancels."));
  setFixedHeight(66); setFocusPolicy(Qt::StrongFocus); setMouseTracking(true);
  selection_bar_ = new TimelineKeySelectionBar(editor_, command_, this);
  clip_range_ = new TimelineClipRange(editor_, command_, [this](double frame) { return frameX(frame); },
      [this](double x) { return frameAt(x); }, this);
  clip_range_->hide();
  auto* cache_timer = new QTimer(this); cache_timer->setInterval(250);
  connect(cache_timer, &QTimer::timeout, this, [this] { update(QRect(0, height()-3, width(), 3)); });
  run_while_visible(cache_timer, this);
}

void TimelineOverview::refresh(bool position_tangent_preview) {
  if (gesture_ == Gesture::none && display_range_ != editor_.motion.motion_path_range()) {
    if (!selection_bar_->editing()) range_selected_here_ = false;
    display_range_ = editor_.motion.motion_path_range();
    region_ = display_range_ ? std::optional{std::pair{display_range_->first, display_range_->last}} : std::nullopt;
    dirty_ = true;
  }
  const bool same_owners = owners_ == editor_.session.selection().ordered &&
      artboard_ == editor_.session.active_artboard_id();
  // The transport admits this only for a captured position-tangent stream with
  // unchanged track/key selection and filtering. Key frames/colors stay fixed;
  // marker shapes may change, including the next key's incoming interpolation.
  const bool retain_keys = position_tangent_preview && builds_ != 0 && same_owners &&
      selection_ == editor_.timeline.timeline_selection().keys && refresh_key_markers();
  // Keep the last full-model revision so release/history still fully resync.
  const bool model = !retain_keys &&
      (position_tangent_preview || revision_ != editor_.session.document().mutation_revision() || !same_owners);
  if (model) {
    ++builds_; std::vector<Entry> entries;
    for (const auto* track : editor_.timeline.visible_animation_tracks()) {
      const auto owners = core::animation_affected_owners(editor_.session.document(), track->owner);
      if (!std::ranges::any_of(owners, [&](const core::Uuid& owner) {
        return std::ranges::find(editor_.session.selection().ordered, owner) != editor_.session.selection().ordered.end();
      })) continue;
      for (std::size_t i = 0; i < track->keys.size(); ++i) {
        const auto& key = track->keys[i];
        entries.push_back({{track->id,key.id}, key.frame, keyframe_marker(*track,i),
            animation_channel_color(track->property)});
      }
    }
    revision_ = editor_.session.document().mutation_revision(); owners_ = editor_.session.selection().ordered; artboard_ = editor_.session.active_artboard_id();
    if (entries != entries_) { entries_ = std::move(entries); dirty_ = true; }
  }
  const auto preview = editor_.timeline.preview_timeline();
  if (preview != preview_) { preview_ = preview; dirty_ = ruler_dirty_ = true; }
  (void)clip_range_->refresh();
  clip_range_->setGeometry(0, 50, width(), 13);
  const auto selected = editor_.timeline.timeline_selection().keys;
  if (!same_owners || (selected != selection_ && gesture_ == Gesture::none && !selection_bar_->editing())) range_selected_here_ = false;
  if (selected != selection_ || model) {
    motion_controls_ = motion_profile_controls(editor_);
  }
  if (selected != selection_ || model) {
    if (selection_ != selected) { selection_ = selected; dirty_ = true; }
    if (gesture_ == Gesture::none) {
      const auto before = region_; sync_region(); dirty_ |= region_ != before;
    }
  }
  setAccessibleDescription(QStringLiteral("Current frame %1. Upper ruler scrubs; key strip selects and moves keys. Hollow motion handles in the key strip drag left or right. Circles edit amplitude or rebound; triangles edit timing. Right-click or press Menu for reset.").arg(editor_.timeline.current_frame()));
  update_selection_bar();
  const double x = frameX(editor_.timeline.current_edit_frame());
  const QRect current_damage = x >= 0 && x <= width()
      ? playheadLabelRect().united(QRectF(x - 2, 29, 4, 21)).toAlignedRect().adjusted(-2, -2, 2, 2)
      : QRect{};
  // A frame-only refresh changes the playhead and cache coverage, not the keys
  // or ruler. Keep both old and new damage when several refreshes precede paint.
  if (!dirty_ && !ruler_dirty_ && !model && same_owners && !playhead_damage_.isEmpty() &&
      motion_controls_.empty() && !selected_sound_beat_grid(editor_) &&
      (gesture_ == Gesture::none || gesture_ == Gesture::scrub))
    update(QRegion(playhead_damage_) | QRegion(current_damage) | QRegion(0, height()-3, width(), 3));
  else update();
  playhead_damage_ = current_damage;
}

void TimelineOverview::update_selection_bar() {
  if (!range_selected_here_ || gesture_ != Gesture::none || motion_gesture_.active()) { selection_bar_->hide(); return; }
  std::optional<std::pair<double, double>> span;
  for (const auto& entry : entries_) if (std::ranges::find(selection_, entry.ref) != selection_.end()) {
    if (!span) span = std::pair{entry.frame, entry.frame};
    else { span->first = std::min(span->first, entry.frame); span->second = std::max(span->second, entry.frame); }
  }
  if (!span) { selection_bar_->hide(); return; }
  selection_bar_->place((frameX(span->first) + frameX(span->second)) / 2);
}

double TimelineOverview::frameX(double frame) const {
  return 14 + (frame - preview_.playback_start) /
      std::max(1.0, double(preview_.playback_end) - preview_.playback_start) * std::max(1, width() - 28);
}

double TimelineOverview::frameAt(double x) const {
  return preview_.playback_start + (x - 14) / std::max(1, width() - 28) *
      std::max(1.0, double(preview_.playback_end) - preview_.playback_start);
}

QRectF TimelineOverview::playheadLabelRect() const {
  const double x = frameX(editor_.timeline.current_edit_frame());
  if (x < 0 || x > width()) return {};
  const double w = std::max(30, fontMetrics().horizontalAdvance(QString::number(editor_.timeline.current_edit_frame())) + 12);
  return QRectF(std::clamp(x-w/2, 0.0, std::max(0.0, width()-w)), 3, w, 24);
}

std::uint64_t TimelineOverview::keyBuildCount() const { return builds_; }

std::size_t TimelineOverview::displayedKeyCount() const { return entries_.size(); }

std::optional<QPointF> TimelineOverview::selectionHandle(bool end) const {
  if (!region_) return {}; return QPointF(frameX(end ? region_->second : region_->first), 40);
}

void TimelineOverview::cancel() {
  clip_range_->cancel();
  if (motion_gesture_.active()) { motion_gesture_.cancel(); return; }
  scrub_updates_.discard();
  if (gesture_ == Gesture::none) {
    range_selected_here_ = false; selection_bar_->hide();
    region_.reset(); command_(editor_.motion.set_motion_path_range(std::nullopt));
    dirty_ = true; update(); return;
  }
  const auto old = gesture_; const bool edit = editing_;
  gesture_ = Gesture::none; editing_ = false;
  if (mouseGrabber() == this) releaseMouse();
  if (edit && editor_.session.transaction_active()) command_(editor_.session.cancel_transaction());
  else if (old == Gesture::marquee) command_(editor_.timeline.select_timeline_keys(before_selection_));
  if (old == Gesture::scrub) command_(editor_.timeline.set_current_frame(before_frame_));
  region_ = before_region_;
  range_selected_here_ = before_range_selected_here_;
  if (old != Gesture::none) command_(editor_.motion.set_motion_path_range(before_display_range_));
  dirty_ = true; update_selection_bar(); update();
}

void TimelineOverview::paintEvent(QPaintEvent*) {
  MotionPathUiStageScope stage("overview.layer");
  const auto pixels = size() * devicePixelRatioF();
  if (dirty_ || layer_.size() != pixels || layer_.devicePixelRatioF() != devicePixelRatioF()) {
    if (layer_.size() != pixels) layer_ = QPixmap(pixels);
    layer_.setDevicePixelRatio(devicePixelRatioF());
    QPainter p(&layer_); p.fillRect(rect(), neutral_theme_color(QColor("#1E2125")));
    p.fillRect(QRect(0, 30, width(), 20), neutral_theme_color(QColor("#15191C")));
    p.setPen(neutral_theme_color(QColor("#323539"))); p.drawLine(0, 29, width(), 29);
    const double span = std::max(1.0, double(preview_.playback_end)-preview_.playback_start);
    const double step = timeline_grid_step(preview_.fps, span, width()-28);
    for (double frame = std::ceil(preview_.playback_start / step) * step; frame <= preview_.playback_end; frame += step) {
      const double x = frameX(frame);
      p.setPen(neutral_theme_color(QColor("#323539"))); p.drawLine(QPointF(x, 30), QPointF(x, 49));
      p.setPen(theme_color(QColor("#77736f"))); p.drawLine(QPointF(x, 26), QPointF(x, 29));
    }
    if (region_) {
      QRectF box(frameX(region_->first), 31, std::max(1.0, frameX(region_->second) - frameX(region_->first)), 17);
      p.setPen(theme_color(QColor("#A8784F"))); p.setBrush(theme_color(QColor(168,120,79,45))); p.drawRect(box);
    }
    // Keep coincident keys editable as a group without disguising mixed tracks
    // or mixed interpolation as a single channel/type. Drawing stays pixel-bounded.
    struct Bucket { const Entry* first{}; KeyframeMarker marker; bool selected{}, mixed_tracks{}; };
    std::vector<Bucket> buckets(width());
    for (const auto& entry : entries_) {
      const double x = frameX(entry.frame);
      if (x < 0 || x >= width()) continue;
      const bool selected = std::ranges::find(selection_, entry.ref) != selection_.end();
      auto& bucket = buckets[static_cast<std::size_t>(x)];
      if (!bucket.first) { bucket.first = &entry; bucket.marker = entry.marker; }
      else {
        bucket.mixed_tracks |= bucket.first->ref.track != entry.ref.track;
        if (bucket.marker != entry.marker)
          bucket.marker = {KeyframeShape::mixed,KeyframeShape::mixed};
      }
      bucket.selected |= selected;
    }
    for (int x = 0; x < width(); ++x) if (const auto& bucket = buckets[x]; bucket.first) {
      marker_sprites_.paint(p, QPointF(x,40), bucket.marker,
          bucket.mixed_tracks ? theme_color(QColor("#c8beb0")) : bucket.first->color, bucket.selected);
    }
    if (region_ && region_->second - region_->first >= 1) {
      p.setBrush(Qt::NoBrush); p.setPen(QPen(theme_color(QColor("#dfb58e")),1.5));
      for (bool end : {false, true}) {
        const auto h = *selectionHandle(end);
        p.drawLine(QPointF(h.x()-5,32),QPointF(h.x()+5,32));
        p.drawLine(QPointF(h.x()-5,48),QPointF(h.x()+5,48));
      }
    }
    dirty_ = false;
  }
  QPainter p(this); p.drawPixmap(0, 0, layer_);
  stage.next("overview.cache_coverage");
  cache_coverage_.paint(p, editor_, QRect(14, height()-3, std::max(1, width()-28), 3), *this, particleReplay ? particleReplay() : std::pair<std::uint64_t,std::uint64_t>{});
  setAccessibleDescription(QStringLiteral("Current frame %1. Upper ruler scrubs; lower strip selects keys and contains hollow motion handles. Drag handles left or right. %2").arg(editor_.timeline.current_frame()).arg(cache_coverage_.description()));
  stage.next("overview.ruler");
  paint_sound_beat_grid(p, editor_, preview_.playback_start, preview_.playback_end, QRectF(14, 0, width() - 28, 29));
  const auto ruler_pixels = QSize(width(), 30) * devicePixelRatioF();
  if (ruler_dirty_ || ruler_.size() != ruler_pixels || ruler_.devicePixelRatioF() != devicePixelRatioF()) {
    if (ruler_.size() != ruler_pixels) ruler_ = QPixmap(ruler_pixels);
    ruler_.setDevicePixelRatio(devicePixelRatioF()); ruler_.fill(Qt::transparent);
    QPainter labels(&ruler_); labels.setFont(font());
    paint_timeline_ruler_numbers(labels, preview_.playback_start,
        std::max(1.0, double(preview_.playback_end)-preview_.playback_start), width()-28, preview_.fps,
        [this](double frame) { return frameX(frame); });
    ruler_dirty_ = false;
  }
  p.drawPixmap(0, 0, ruler_);
  const double x = frameX(editor_.timeline.current_edit_frame());
  if (x >= 0 && x <= width()) {
    paint_timeline_playhead_label(p, playheadLabelRect(), editor_.timeline.current_edit_frame());
    paint_timeline_playhead_line(p, QPointF(x, 30), QPointF(x, 49));
  }
  for (const auto& h : motionControls()) paint_motion_profile_control(p, h);
}

void TimelineOverview::mousePressEvent(QMouseEvent* e) {
  if (e->button() != Qt::LeftButton) return;
  selection_bar_->hide();
  before_range_selected_here_ = range_selected_here_;
  const auto controls = motionControls();
  if (const auto hit = motionHit(controls, e->position())) {
    setFocus(); (void)motion_gesture_.begin(controls[*hit], e->position()); e->accept(); return;
  }
  if (e->position().y() >= 50) return;
  scrub_updates_.begin_gesture();
  scrub_modifiers_ = e->modifiers();
  setFocus(); origin_ = e->position(); before_frame_ = editor_.timeline.current_frame();
  before_selection_ = editor_.timeline.timeline_selection().keys; before_region_ = region_;
  before_display_range_ = editor_.motion.motion_path_range();
  moved_ = editing_ = false; selection_only_ = e->modifiers().testFlag(Qt::ShiftModifier);
  if (origin_.y() < 30) { gesture_ = Gesture::scrub; grabMouse(); scrub(origin_); return; }
  const auto key = std::abs(origin_.y() - 40) <= 6 ? hit(origin_.x()) : std::nullopt;
  // Keys move even on marquee edges; the handle caps above/below still scale.
  if (key) {
    const bool already = std::ranges::any_of(entries_, [&](const Entry& entry) {
      return entry.frame == *key && std::ranges::find(selection_, entry.ref) != selection_.end();
    });
    if (!already) {
      range_selected_here_ = false;
      std::vector<core::TrackKeyRef> refs;
      for (const auto& entry : entries_) if (entry.frame == *key) refs.push_back(entry.ref);
      command_(editor_.timeline.select_timeline_keys(refs)); sync_region();
    }
    gesture_ = Gesture::move;
  } else if (region_ && region_->second - region_->first >= 1 && std::abs(origin_.x() - frameX(region_->first)) <= 6) gesture_ = Gesture::scale_left;
  else if (region_ && region_->second - region_->first >= 1 && std::abs(origin_.x() - frameX(region_->second)) <= 6) gesture_ = Gesture::scale_right;
  else if (region_ && frameAt(origin_.x()) >= region_->first && frameAt(origin_.x()) <= region_->second)
    gesture_ = Gesture::move;
  else gesture_ = Gesture::marquee;
  drag_region_ = region_; grabMouse();
}

void TimelineOverview::mouseMoveEvent(QMouseEvent* e) {
  if (motion_gesture_.active()) { motion_gesture_.move(e->position()); return; }
  const auto controls = motionControls();
  if (const auto hit = gesture_ == Gesture::none ? motionHit(controls, e->position()) : std::nullopt) {
    setCursor(system_cursor(Qt::SizeHorCursor)); return;
  }
  if (gesture_ == Gesture::none) { setCursor(system_cursor(e->position().y() < 30 ? Qt::SizeHorCursor : Qt::ArrowCursor)); return; }
  if (gesture_ == Gesture::scrub) {
    scrub_modifiers_ = e->modifiers();
    scrub_updates_.offer(e->position());
    return;
  }
  if (!moved_ && (e->position() - origin_).manhattanLength() < QApplication::startDragDistance()) return;
  moved_ = true;
  // Selection edits use the authored time domain, independently of playback.
  const double start = std::clamp(frameAt(origin_.x()), -1e9, 1e9);
  const double now = std::clamp(frameAt(e->position().x()), -1e9, 1e9);
  if (gesture_ == Gesture::marquee) {
    region_ = std::pair{std::min(start, now), std::max(start, now)};
    std::vector<core::TrackKeyRef> refs;
    for (const auto& entry : entries_) if (entry.frame >= region_->first && entry.frame <= region_->second) refs.push_back(entry.ref);
    (void)editor_.motion.set_motion_path_range(core::MotionPathRange{region_->first, region_->second});
    command_(editor_.timeline.select_timeline_keys(refs)); dirty_ = true; update(); return;
  }
  if (!drag_region_) return;
  double a = drag_region_->first, b = drag_region_->second;
  double delta = std::round(now - start), pivot = a, scale = 1, offset = 0;
  if (gesture_ == Gesture::move) {
    delta = std::clamp(delta, -1e9-a, 1e9-b);
    offset = delta; a += delta; b += delta;
  } else {
    const bool left = gesture_ == Gesture::scale_left, symmetric = e->modifiers().testFlag(Qt::AltModifier);
    if (symmetric) {
      pivot = (a+b)/2;
      const double half = std::clamp((b-a)/2 + (left ? -delta : delta), 0.5,
          std::max(0.5, std::min(pivot+1e9, 1e9-pivot)));
      a = pivot-half; b = pivot+half;
    } else if (left) { pivot = b; a = std::clamp(a+delta, -1e9, b-1); }
    else { pivot = a; b = std::clamp(b+delta, a+1, 1e9); }
    scale = (b-a)/(drag_region_->second-drag_region_->first);
  }
  if (!selection_only_ && !selection_.empty()) {
    if (!editing_) {
      const auto result = editor_.timeline.begin_key_transaction("Retime Selected Keys");
      if (!result.ok) { command_(result); return; } editing_ = true;
    }
    const auto result = editor_.timeline.stream_selected_key_retime(pivot, scale, offset, e->modifiers().testFlag(Qt::ControlModifier));
    if (!result.ok) return;
    region_ = std::pair{a,b};
  } else region_ = std::pair{a,b};
  command_(editor_.motion.set_motion_path_range(core::MotionPathRange{a,b}));
  dirty_ = true; update();
}

void TimelineOverview::mouseReleaseEvent(QMouseEvent* e) {
  if (e->button() == Qt::LeftButton && motion_gesture_.active()) { motion_gesture_.finish(e->position()); return; }
  if (e->button() != Qt::LeftButton || gesture_ == Gesture::none) return;
  if (gesture_ == Gesture::scrub) {
    const QPointer<TimelineOverview> guard(this);
    scrub_modifiers_ = e->modifiers();
    scrub_updates_.flush(e->position());
    if (!guard) return;
  }
  scrub_updates_.discard();
  const auto old = gesture_; const bool commit = editing_;
  editing_ = false; releaseMouse();
  if (commit) command_(editor_.session.commit_transaction());
  else if (!moved_ && old == Gesture::marquee) { region_.reset(); command_(editor_.timeline.select_timeline_keys({})); }
  if (old != Gesture::scrub && (moved_ || old == Gesture::marquee))
    command_(editor_.motion.set_motion_path_range(region_
        ? std::optional{core::MotionPathRange{region_->first, region_->second}} : std::nullopt));
  gesture_ = Gesture::none;
  display_range_ = editor_.motion.motion_path_range();
  if (old == Gesture::marquee) range_selected_here_ = moved_ && !editor_.timeline.timeline_selection().keys.empty();
  dirty_ = true; update_selection_bar(); update();
}

void TimelineOverview::keyPressEvent(QKeyEvent* e) {
  if (e->key() == Qt::Key_Escape) { cancel(); return; }
  if (motion_gesture_.active()) {
    if (e->matches(QKeySequence::Undo) || e->matches(QKeySequence::Redo)) motion_gesture_.cancel();
    else { e->accept(); return; }
  }
  if (gesture_ != Gesture::none) { e->accept(); return; }
  if (e->key() == Qt::Key_Menu || (e->key() == Qt::Key_F10 && e->modifiers().testFlag(Qt::ShiftModifier))) {
    QContextMenuEvent menu(QContextMenuEvent::Keyboard, rect().center(), mapToGlobal(rect().center()));
    contextMenuEvent(&menu); return;
  }
  if (e->matches(QKeySequence::SelectAll)) {
    range_selected_here_ = false; selection_bar_->hide();
    std::vector<core::TrackKeyRef> refs; for (const auto& entry : entries_) refs.push_back(entry.ref);
    command_(editor_.timeline.select_timeline_keys(refs)); return;
  }
  if (e->key() == Qt::Key_A && e->modifiers() == (Qt::ControlModifier | Qt::ShiftModifier)) {
    region_.reset(); (void)editor_.motion.set_motion_path_range(std::nullopt);
    command_(editor_.timeline.select_timeline_keys({})); return;
  }
  if (e->matches(QKeySequence::Undo)) { command_(editor_.session.undo()); return; }
  if (e->matches(QKeySequence::Redo)) { command_(editor_.session.redo()); return; }
  if (e->key() == Qt::Key_Delete || e->key() == Qt::Key_Backspace) { command_(editor_.timeline.delete_selected_keys()); return; }
  QWidget::keyPressEvent(e);
}

bool TimelineOverview::event(QEvent* e) {
  if (e->type() == QEvent::Resize && selection_bar_) {
    playhead_damage_ = {}; update_selection_bar();
    if (clip_range_) clip_range_->setGeometry(0, 50, width(), 13);
  }
  if (e->type() == QEvent::PaletteChange || e->type() == QEvent::FontChange || e->type() == QEvent::StyleChange) {
    dirty_ = ruler_dirty_ = true; update();
  }
  if ((e->type() == QEvent::WindowDeactivate || e->type() == QEvent::UngrabMouse) && motion_gesture_.active()) motion_gesture_.cancel();
  if (e->type() == QEvent::WindowDeactivate && gesture_ == Gesture::scrub) cancel();
  if (e->type() == QEvent::ShortcutOverride) {
    const auto* key = static_cast<QKeyEvent*>(e);
    if (key->key() == Qt::Key_Escape || key->key() == Qt::Key_Delete || key->key() == Qt::Key_Backspace ||
        key->matches(QKeySequence::SelectAll) || key->matches(QKeySequence::Undo) || key->matches(QKeySequence::Redo) ||
        (key->key() == Qt::Key_A && key->modifiers() == (Qt::ControlModifier | Qt::ShiftModifier))) {
      e->accept(); return true;
    }
  }
  return QWidget::event(e);
}

void TimelineOverview::hideEvent(QHideEvent*) { if (motion_gesture_.active() || gesture_ != Gesture::none) cancel(); }

std::vector<MotionProfileControl> TimelineOverview::motionControls() const {
  auto controls = motion_controls_;
  for (auto& h : controls) {
    const double y = 40;
    // Circles expose amount over the interval's width; timing grips use frame positions.
    const double frame = h.kind == 2 ? std::lerp(h.first,h.last,h.targets.front().procedure.amount/3) : h.frame;
    h.point = {frameX(frame), y};
    h.pixels_per_frame = frameX(h.first+1)-frameX(h.first);
    h.pixels_per_amount = std::max(1.0,(frameX(h.last)-frameX(h.first))/3);
  }
  std::erase_if(controls, [this](const auto& h) { return h.point.x() < 6 || h.point.x() > width()-6; });
  return controls;
}

std::optional<std::size_t> TimelineOverview::motionHit(const std::vector<MotionProfileControl>& controls, QPointF point) const {
  if (point.y() < 30 || point.y() >= 49) return {};
  const auto control = motion_profile_control_at(controls,point);
  if (!control) return {};
  const double distance = QLineF(point,controls[*control].point).length();
  if (distance > 7) return {};
  // A handle beside a key must never steal a click on the key itself.
  if (const auto key = hit(point.x()); key && QLineF(point,QPointF(frameX(*key),40)).length() < distance) return {};
  return control;
}

void TimelineOverview::contextMenuEvent(QContextMenuEvent* e) {
  QMenu menu(this);
  append_clip_render_range_action(menu, this, editor_, command_);
  menu.addSeparator();
  auto* mirror = menu.addAction(ui_icon(u"square-centerline-dashed-horizontal"),
      QStringLiteral("Mirror Selected Keyframes"), [this] { command_(editor_.timeline.mirror_selected_keys()); });
  mirror->setObjectName(QStringLiteral("timelineOverviewMirrorKeysAction"));
  mirror->setEnabled(!editor_.session.transaction_active() && editor_.timeline.timeline_selection().keys.size() > 1);
  auto* trim = menu.addAction(QStringLiteral("Trim Preview Range to Cached Frames"), [this] {
    command_(trim_preview_range_to_cache(editor_)); });
  trim->setObjectName(QStringLiteral("timelineOverviewTrimPreviewToCache"));
  trim->setEnabled(can_trim_preview_range_to_cache(editor_));
  const auto controls = motionControls();
  motion_gesture_.append_menu(menu, controls, e->reason() == QContextMenuEvent::Mouse
      ? motionHit(controls, e->pos()) : std::nullopt);
  if (!menu.isEmpty()) menu.exec(e->globalPos());
}

bool TimelineOverview::refresh_key_markers() {
  const core::AnimationTrack* track{};
  std::size_t index{};
  for (auto& entry : entries_) {
    if (!track || track->id != entry.ref.track) {
      if (track && index != track->keys.size()) return false;
      track = editor_.session.document().find_container_animation_track(entry.ref.track);
      index = 0;
    }
    if (!track || index >= track->keys.size() ||
        track->keys[index].id != entry.ref.key || track->keys[index].frame != entry.frame)
      return false;
    const auto marker = keyframe_marker(*track, index++);
    if (entry.marker != marker) { entry.marker = marker; dirty_ = true; }
  }
  return !track || index == track->keys.size();
}

std::optional<double> TimelineOverview::hit(double x) const {
  std::optional<double> result; double distance = 8;
  for (const auto& entry : entries_) if (std::abs(frameX(entry.frame)-x) < distance) {
    result = entry.frame; distance = std::abs(frameX(entry.frame)-x);
  }
  return result;
}

void TimelineOverview::sync_region() {
  if (const auto range = editor_.motion.motion_path_range()) {
    region_ = std::pair{range->first,range->last}; return;
  }
  std::optional<std::pair<double,double>> extent;
  for (const auto& entry : entries_) if (std::ranges::find(selection_, entry.ref) != selection_.end()) {
    if (!extent) extent = {entry.frame, entry.frame};
    else { extent->first = std::min(extent->first, double(entry.frame)); extent->second = std::max(extent->second, double(entry.frame)); }
  }
  region_ = extent;
}

void TimelineOverview::scrub(QPointF point) {
  auto frame = std::round(frameAt(point.x()));
  if (scrub_modifiers_.testFlag(Qt::ShiftModifier) && !entries_.empty()) {
    frame = std::ranges::min_element(entries_, {}, [&](const Entry& entry) { return std::abs(entry.frame-frame); })->frame;
  }
  // In Edit Source the strip shows the clip's own frames; the scene playhead goes where that frame plays.
  const auto target = editor_.timeline.scene_frame_for_edit(static_cast<std::int32_t>(frame));
  if (target == editor_.timeline.current_frame()) return;
  if (scrubFrame) scrubFrame(target);
  else command_(editor_.timeline.set_current_frame(target));
}

}  // namespace vecto::ui::windows
