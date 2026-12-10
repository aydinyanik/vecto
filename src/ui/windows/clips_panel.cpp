#include "vecto/core/video_time_map.hpp"
#include "vecto/core/artboard_commands.hpp"
#include "vecto/core/editorial_commands.hpp"
#include "vecto/core/published_frame.hpp"
#include "vecto/core/timeline_commands.hpp"
#include "clips_panel.hpp"
#include "ui_theme_colors.hpp"
#include <QtWidgets/QApplication>
#include <QtWidgets/QVBoxLayout>

namespace vecto::ui::windows {

ClipsCanvas::ClipsCanvas(core::EditorServices& editor, std::function<void()> changed, std::function<void()> preview,
            std::function<void(QString)> error, QWidget* parent)
  : QAbstractScrollArea(parent), editor_(editor), changed_(std::move(changed)), preview_(std::move(preview)), error_(std::move(error)),
      pointer_(this, [this](QPointF p) { apply(p); }) {
  setObjectName("timelineClipsCanvas"); setAccessibleName("Editorial clips; drag body to move, edges to trim; Escape cancels");
  setFocusPolicy(Qt::StrongFocus); viewport()->setMouseTracking(true);
  connect(horizontalScrollBar(), &QScrollBar::valueChanged, this, [this] { viewport()->update(); });
  connect(verticalScrollBar(), &QScrollBar::valueChanged, this, [this] { viewport()->update(); });
}

ClipsCanvas::~ClipsCanvas() { cancel(false); }

void ClipsCanvas::refresh() {
  if (dragging_ && board_ != editor_.session.active_artboard_id()) cancel(false);
  board_ = editor_.session.active_artboard_id(); lanes_.clear();
  const auto* board = editor_.session.document().find_artboard(board_);
  if (!board) return;
  begin_ = board->timeline.playback_start / board->timeline.fps;
  end_ = (board->timeline.playback_end + 1.) / board->timeline.fps;
  for (const auto& id : board->children) {
    const auto* group = editor_.session.document().find_group(id);
    if (group && group->editorial) { lanes_.push_back({group->name, {}}); collect(id, lanes_.back().clips); }
    else {
      std::vector<core::Uuid> clips; collect(id,clips);
      for(const auto& clip:clips)lanes_.push_back({editor_.session.document().object_of(clip)->name,{clip}});
    }
  }
  if (lanes_.empty()) {
    lanes_.push_back({"Video", {}});
    for (const auto& id : board->children) collect(id, lanes_.back().clips);
  }
  for (const auto& lane : lanes_) for (const auto& id : lane.clips) {
    const auto video = timing(id);
    begin_ = std::min(begin_, video.start_seconds);
    end_ = std::max(end_, video.start_seconds + clip_length(id));
  }
  animation_.collect(board_);
  if (const auto span = animation_.span_seconds(board->timeline.fps)) {
    begin_ = std::min(begin_, span->first);
    end_ = std::max(end_, span->second);
  }
  horizontalScrollBar()->setRange(0, static_cast<int>(std::clamp((end_-begin_)*scale_ - viewport()->width()+label_width_, 0., 100000000.)));
  horizontalScrollBar()->setPageStep(std::max(1, viewport()->width()-label_width_));
  const auto lane_count = static_cast<int>(lanes_.size() + animation_.lanes().size());
  verticalScrollBar()->setRange(0, std::max(0, lane_count*lane_height_+ruler_height_-viewport()->height()));
  verticalScrollBar()->setPageStep(viewport()->height()); viewport()->update();
}

void ClipsCanvas::cancel(bool notify) {
  pointer_.discard();
  if (!dragging_) return;
  dragging_ = false;
  (void)animation_.end_drag();
  if (editor_.session.transaction_active()) (void)editor_.session.cancel_transaction();
  viewport()->releaseMouse(); if (notify) changed_();
}

void ClipsCanvas::paintEvent(QPaintEvent*) {
  QPainter p(viewport());
  p.fillRect(viewport()->rect(), theme_color(QColor("#171717"), this));
  const double left = seconds(label_width_), right = seconds(viewport()->width());
  const double tick = std::max(1., std::ceil(70./scale_));
  for (double t = std::ceil(left/tick)*tick; t <= right; t += tick) {
    const auto x = position(t);
    p.setPen(theme_color(QColor("#555555"), this));
    p.drawLine(QPointF(x,ruler_height_), QPointF(x,viewport()->height()));
    p.setPen(theme_color(QColor("#CCCCCC"), this));
    p.drawText(QRectF(x+3,0,70,ruler_height_), QString::number(t,'g',6));
  }
  for (std::size_t row = 0; row < lanes_.size(); ++row) {
    const auto y = ruler_height_ + static_cast<int>(row)*lane_height_ - verticalScrollBar()->value();
    if (y + lane_height_ < ruler_height_ || y > viewport()->height()) continue;
    p.setClipRect(QRect(label_width_, ruler_height_, viewport()->width()-label_width_, viewport()->height()-ruler_height_));
    for (const auto& id : lanes_[row].clips) {
      const auto* node = editor_.session.document().object_of(id); if (!node) continue;
      const auto* image = editor_.session.document().raster.find_image(id);
      const auto rect = clip_rect(id, static_cast<int>(row));
      const bool selected = std::ranges::find(editor_.session.selection().ordered, id) != editor_.session.selection().ordered.end();
      // Clip-kind colors retain their paired light labels in every interface theme.
      p.setBrush(!image ? QColor("#4f486c") : image->video_source || image->audio_source ? QColor("#345367") : QColor("#663b3b"));
      p.setPen(theme_color(QColor(selected ? "#d89545" : "#777777"), this));
      p.drawRoundedRect(rect, ui_corner_radius(3, this), ui_corner_radius(3, this));
      p.setPen(QColor("#eeeeee"));
      p.drawText(rect.adjusted(8,0,-8,0), Qt::AlignVCenter, QString::fromStdString(node->name));
      p.drawLine(rect.topLeft()+QPointF(5,5), rect.bottomLeft()+QPointF(5,-5));
      p.drawLine(rect.topRight()+QPointF(-5,5), rect.bottomRight()+QPointF(-5,-5));
      if (image && image->video && image->video->editorial) for (const auto& m : image->video->editorial->markers) {
        const double t = image->video->start_seconds + m.start.seconds() - image->video->editorial->origin.seconds() - image->video->source_in;
        const auto x = position(t); if (x >= rect.left() && x <= rect.right()) { p.setPen(QColor("#e2bb68")); p.drawLine(QPointF(x,rect.top()),QPointF(x,rect.top()+8)); }
      }
    }
    p.setClipping(false);
    p.fillRect(QRectF(0,y,label_width_,lane_height_), theme_color(QColor("#202020"), this));
    p.setPen(theme_color(QColor("#dddddd"), this));
    p.drawText(QRectF(8,y,label_width_-12,lane_height_), Qt::AlignVCenter,
               QString::fromStdString(lanes_[row].name));
  }
  // Animation clip lanes follow the media lanes.
  if (!animation_.lanes().empty()) {
    p.setClipRect(QRect(label_width_, ruler_height_, viewport()->width()-label_width_, viewport()->height()-ruler_height_));
    animation_.paint(p, *this, animation_geometry());
    p.setClipping(false);
    for (std::size_t index = 0; index < animation_.lanes().size(); ++index) {
      const auto y = ruler_height_ + static_cast<int>(lanes_.size() + index)*lane_height_ - verticalScrollBar()->value();
      if (y + lane_height_ < ruler_height_ || y > viewport()->height()) continue;
      p.fillRect(QRectF(0,y,label_width_,lane_height_), theme_color(QColor("#202020"), this));
      p.setPen(theme_color(QColor("#dddddd"), this));
      p.drawText(QRectF(8,y,label_width_-12,lane_height_), Qt::AlignVCenter,
                 QString::fromStdString(animation_.lanes()[index].name));
    }
  }
  const auto playhead = position(editor_.timeline.current_frame()/editor_.timeline.active_timeline().fps);
  if (playhead >= label_width_) {
    p.setPen(theme_color(QColor("#df9c47"), this));
    p.drawLine(QPointF(playhead,0),QPointF(playhead,viewport()->height()));
  }
  if (const auto* board = editor_.session.document().find_artboard(board_)) {
    for (const auto& m : board->markers) {
      const auto x = position(m.start.seconds());
      if (x >= label_width_ && x <= viewport()->width()) {
        p.setPen(theme_color(QColor("#e2bb68"), this));
        p.drawLine(QPointF(x,0),QPointF(x,ruler_height_));
      }
    }
  }
}

void ClipsCanvas::resizeEvent(QResizeEvent* e) { QAbstractScrollArea::resizeEvent(e); refresh(); }

void ClipsCanvas::hideEvent(QHideEvent* e) { cancel(); QAbstractScrollArea::hideEvent(e); }

void ClipsCanvas::mousePressEvent(QMouseEvent* e) {
  if (e->button() != Qt::LeftButton) return;
  setFocus();
  if (e->position().y() < ruler_height_ && e->position().x() >= label_width_) {
    (void)editor_.timeline.set_current_frame(static_cast<std::int32_t>(std::clamp(std::round(seconds(e->position().x())*editor_.timeline.active_timeline().fps),-1000000.,1000000.))); changed_(); return;
  }
  if (press_animation_clip(e)) return;
  for (std::size_t row=0; row<lanes_.size(); ++row) for (const auto& id : lanes_[row].clips) {
    const auto rect = clip_rect(id, static_cast<int>(row));
    if (!rect.contains(e->position()) || e->position().x() < label_width_) continue;
    const bool selected = std::ranges::find(editor_.session.selection().ordered,id) != editor_.session.selection().ordered.end();
    if (e->modifiers().testFlag(Qt::ControlModifier)) { (void)editor_.session.select(id,core::SelectionGesture::toggle); changed_(); return; }
    if (!selected) { (void)editor_.session.select(id,e->modifiers().testFlag(Qt::ShiftModifier) ? core::SelectionGesture::add : core::SelectionGesture::replace); changed_(); }
    original_.clear(); compositions_.clear();
    for (const auto& target : editor_.session.selection().ordered) {
      const auto* clip=editor_.session.document().raster.find_image(target);
      if (clip && clip->video) original_.push_back({target,*clip->video});
      const auto* sampled=editor_.frame.sampled_document();
      const auto* group=(sampled?*sampled:editor_.session.document()).find_group(target);
      if(group&&group->composition)compositions_.push_back({target,*group->composition});
    }
    if ((original_.empty() && compositions_.empty()) || editor_.session.transaction_active()) return;
    const auto result=editor_.session.begin_transaction("Edit Clips"); if (!result.ok) { error_(QString::fromStdString(result.message)); return; }
    edit_=std::abs(e->position().x()-rect.left())<8 ? core::ClipEdit::trim_in : std::abs(e->position().x()-rect.right())<8 ? core::ClipEdit::trim_out : core::ClipEdit::move;
    press_=e->position(); gesture_begin_=begin_; gesture_scroll_=horizontalScrollBar()->value(); dragging_=true;
    pointer_.begin_gesture(); viewport()->grabMouse(); return;
  }
  (void)editor_.session.clear_selection(); (void)editor_.timeline.select_animation_clips({}); changed_();
}

ClipsAnimationLanes::Geometry ClipsCanvas::animation_geometry() const {
  return {[this](double t) { return position(t); },
          [this](int lane) {
            const auto y = ruler_height_ + static_cast<int>(lanes_.size() + static_cast<std::size_t>(lane))*lane_height_ -
                verticalScrollBar()->value();
            return QRectF(label_width_, y, viewport()->width()-label_width_, lane_height_);
          },
          editor_.timeline.active_timeline().fps};
}

bool ClipsCanvas::press_animation_clip(QMouseEvent* e) {
  if (e->position().x() < label_width_) return false;
  const auto hit = animation_.hit(e->position(), animation_geometry());
  if (!hit) return false;
  auto clips = editor_.timeline.selected_animation_clips();
  const bool selected = std::ranges::find(clips, hit->clip) != clips.end();
  // Ctrl on an edge stretches when it drags; a Ctrl-click without a drag still toggles the clip
  // on release.
  const bool stretch = e->modifiers().testFlag(Qt::ControlModifier) && hit->part != ClipsAnimationLanes::Part::body;
  ctrl_toggle_.reset();
  if (stretch) {
    ctrl_toggle_ = hit->clip;
  } else if (e->modifiers().testFlag(Qt::ControlModifier)) {
    if (selected) std::erase(clips, hit->clip); else clips.push_back(hit->clip);
  } else if (e->modifiers().testFlag(Qt::ShiftModifier)) {
    if (!selected) clips.push_back(hit->clip);
  } else if (!selected) {
    clips = {hit->clip};
  }
  // Clips are Timeline items: their selection replaces the layer row selection in Attributes.
  (void)editor_.timeline.select_animation_layers({});
  const bool toggled = e->modifiers().testFlag(Qt::ControlModifier) && !stretch;
  (void)editor_.timeline.select_animation_clips(std::move(clips));
  if (toggled || editor_.session.transaction_active()) {
    changed_();
    viewport()->update();
    return true;
  }
  // Body drags move (Alt drops copies), edges trim (Ctrl stretches). One transaction, Escape rolls back.
  const auto begun = editor_.session.begin_artboard_transaction("Edit Clips");
  if (!begun.ok) { error_(QString::fromStdString(begun.message)); return true; }
  const double fps = editor_.timeline.active_timeline().fps;
  animation_press_frame_ = seconds(e->position().x()) * fps;
  if (const auto started = animation_.begin_drag(*hit, e->modifiers().testFlag(Qt::AltModifier), stretch,
                                                 animation_press_frame_);
      !started.ok) {
    (void)editor_.session.cancel_transaction();
    error_(QString::fromStdString(started.message));
    changed_();
    return true;
  }
  press_=e->position(); gesture_begin_=begin_; gesture_scroll_=horizontalScrollBar()->value(); dragging_=true;
  pointer_.begin_gesture(); viewport()->grabMouse();
  changed_();
  viewport()->update();
  return true;
}

bool ClipsCanvas::event(QEvent* e) {
  // Ctrl+D and Delete act on selected animation clips here, before the window's shortcuts.
  if (e->type() == QEvent::ShortcutOverride && !editor_.timeline.selected_animation_clips().empty()) {
    auto* key = static_cast<QKeyEvent*>(e);
    if (key->key() == Qt::Key_Delete || key->key() == Qt::Key_Backspace ||
        (key->key() == Qt::Key_D && key->modifiers() == Qt::ControlModifier)) {
      e->accept();
      return true;
    }
  }
  return QAbstractScrollArea::event(e);
}

void ClipsCanvas::mouseDoubleClickEvent(QMouseEvent* e) {
  if (e->button() != Qt::LeftButton || e->position().x() < label_width_) return;
  const auto hit = animation_.hit(e->position(), animation_geometry());
  if (!hit) return;
  const auto result = editor_.timeline.edit_animation_source(hit->clip);
  if (!result.ok) { error_(QString::fromStdString(result.message)); return; }
  changed_();
  if (sourceOpened) sourceOpened();
}

void ClipsCanvas::mouseMoveEvent(QMouseEvent* e) { if (dragging_) pointer_.offer(e->position()); }

void ClipsCanvas::mouseReleaseEvent(QMouseEvent* e) {
  if (!dragging_ || e->button()!=Qt::LeftButton) return;
  pointer_.flush(e->position()); if (!dragging_) return;
  dragging_=false; viewport()->releaseMouse();
  if (const auto toggle = std::exchange(ctrl_toggle_, std::nullopt);
      toggle && (e->position() - press_).manhattanLength() < QApplication::startDragDistance()) {
    // A Ctrl-click on an edge that never dragged toggles the clip instead of stretching it.
    (void)animation_.end_drag();
    (void)editor_.session.cancel_transaction();
    auto clips = editor_.timeline.selected_animation_clips();
    if (std::ranges::find(clips, *toggle) != clips.end()) std::erase(clips, *toggle);
    else clips.push_back(*toggle);
    (void)editor_.timeline.select_animation_clips(std::move(clips));
    changed_();
    viewport()->update();
    return;
  }
  const auto refusal = animation_.end_drag();
  const auto result=editor_.session.commit_transaction();
  if (!result.ok) error_(QString::fromStdString(result.message));
  else if (!refusal.isEmpty()) error_(refusal);
  changed_();
}

void ClipsCanvas::keyPressEvent(QKeyEvent* e) {
  if (e->key()==Qt::Key_Escape && dragging_) { cancel(); e->accept(); return; }
  if (const auto clips = editor_.timeline.selected_animation_clips(); !clips.empty() && !dragging_) {
    core::ActionResult result{true, {}};
    bool handled = true;
    if (e->key() == Qt::Key_Delete || e->key() == Qt::Key_Backspace) result = editor_.timeline.delete_animation_clips(clips);
    else if (e->key() == Qt::Key_D && e->modifiers() == Qt::ControlModifier)
      result = editor_.timeline.duplicate_animation_clips(clips, std::nullopt);
    else handled = false;
    if (handled) {
      if (!result.ok) error_(QString::fromStdString(result.message));
      changed_();
      e->accept();
      return;
    }
  }
  QAbstractScrollArea::keyPressEvent(e);
}

void ClipsCanvas::collect(const core::Uuid& id,std::vector<core::Uuid>& clips) {
  if (const auto* image=editor_.session.document().raster.find_image(id); image && image->video) clips.push_back(id);
  else if (const auto* group=editor_.session.document().find_group(id)) {
    if(group->composition)clips.push_back(id);else for (const auto& child:group->children) collect(child,clips);
  }
}

core::VideoIntent ClipsCanvas::timing(const core::Uuid& id) const {
  if(const auto* image=editor_.session.document().raster.find_image(id);image&&image->video)return *image->video;
  const auto* sampled=editor_.frame.sampled_document();
  const auto& c=*(sampled?*sampled:editor_.session.document()).find_group(id)->composition;
  core::VideoIntent v;v.start_seconds=c.in_seconds;v.source_in=0;v.source_out=std::max(0.,c.out_seconds-c.in_seconds);return v;
}

double ClipsCanvas::position(double t) const { return label_width_+(t-begin_)*scale_-horizontalScrollBar()->value(); }

double ClipsCanvas::seconds(double x) const { return begin_+(x-label_width_+horizontalScrollBar()->value())/scale_; }

double ClipsCanvas::clip_length(const core::Uuid& id) const {
  const auto& document=editor_.session.document();
  if(const auto* image=document.raster.find_image(id);image&&image->video)
    return core::video_clip_end(document,*image)-image->video->start_seconds;
  const auto v=timing(id); return core::video_source_out(v)-v.source_in;
}

QRectF ClipsCanvas::clip_rect(const core::Uuid& id,int row) const {
  return {position(timing(id).start_seconds),double(ruler_height_+row*lane_height_+6-verticalScrollBar()->value()),
      std::max(3.,clip_length(id)*scale_),double(lane_height_-12)};
}

void ClipsCanvas::apply(QPointF pointer) {
  if (!dragging_) return;
  double delta=(pointer.x()-press_.x()+horizontalScrollBar()->value()-gesture_scroll_)/scale_ + begin_-gesture_begin_;
  if (animation_.dragging()) {
    // Animation clips are timed in frames; snap within 8 pixels.
    const double fps = editor_.timeline.active_timeline().fps;
    animation_.drag_to(animation_press_frame_ + delta * fps, 8.0 / scale_ * fps);
    preview_();
    viewport()->update();
    return;
  }
  double lo=-1000000,hi=1000000;
  // Trims move source edges; retimed Speed clips convert timeline seconds at the base rate.
  const auto rate=[](const core::VideoIntent& v){
    return v.retime.mode==core::VideoRetimeMode::speed?v.retime.speed/100:1.;
  };
  for (const auto& item:original_) {
    const auto& v=item.timing; const auto out=core::video_source_out(v); const auto r=rate(v);
    if (edit_==core::ClipEdit::trim_in) { lo=std::max(lo,-v.source_in/r); hi=std::min(hi,(out-v.source_in-1e-9)/r); }
    if (edit_==core::ClipEdit::trim_out) { lo=std::max(lo,(v.source_in-out+1e-9)/r); hi=std::min(hi,(v.duration_seconds-out)/r); }
  }
  delta=std::clamp(delta,lo,hi);
  for(const auto& item:compositions_) {
    if(edit_==core::ClipEdit::trim_in)hi=std::min(hi,item.timing.out_seconds-item.timing.in_seconds-1/editor_.timeline.active_timeline().fps);
    if(edit_==core::ClipEdit::trim_out)lo=std::max(lo,item.timing.in_seconds-item.timing.out_seconds+1/editor_.timeline.active_timeline().fps);
  }
  delta=std::clamp(delta,lo,std::max(lo,hi));
  auto edits=original_;
  for (auto& item:edits) {
    if (edit_!=core::ClipEdit::trim_out) item.timing.start_seconds+=delta;
    if (edit_==core::ClipEdit::trim_in) item.timing.source_in+=delta*rate(item.timing);
    if (edit_==core::ClipEdit::trim_out) item.timing.source_out=core::video_source_out(item.timing)+delta*rate(item.timing);
  }
  auto result=edits.empty()?core::ActionResult{true,{}}:editor_.editorial.stream_clip_timing(edits);
  auto compositions=compositions_;
  for(auto& item:compositions) {
    const auto in=item.timing.in_seconds;
    if(edit_!=core::ClipEdit::trim_out)item.timing.in_seconds+=delta;
    if(edit_!=core::ClipEdit::trim_in)item.timing.out_seconds+=delta;
    if(edit_==core::ClipEdit::trim_in)item.timing.source_offset_seconds+=core::composition_elapsed_seconds(editor_.session.document(),item.id,in,in+delta,item.timing.speed);
  }
  if(result.ok&&!compositions.empty())result=editor_.artboards.stream_composition_timing(compositions);
  if (!result.ok) { cancel(); error_(QString::fromStdString(result.message)); return; }
  preview_();
}

ClipsPanel::ClipsPanel(core::EditorServices& editor,std::function<void()> changed,std::function<void()> preview,
           std::function<void(QString)> error,QWidget* parent)
  : QWidget(parent), editor_(editor) {
  setObjectName("timelineClipsPanel");
  auto* outer=new QVBoxLayout(this); outer->setContentsMargins(0,0,0,0); outer->setSpacing(2);
  timeline_=new QWidget(this); auto* layout=new QHBoxLayout(timeline_); layout->setContentsMargins(0,0,0,0);
  canvas_=new ClipsCanvas(editor,changed,preview,error,timeline_); layout->addWidget(canvas_,1);
  timing_=new VideoTimingControls(editor,changed,std::move(preview),error); timing_->setMaximumWidth(260);
  layout->addWidget(timing_,0,Qt::AlignTop); outer->addWidget(timeline_,1);
}

void ClipsPanel::refresh() {
  canvas_->refresh(); timing_->refresh();
  timing_->setVisible(std::ranges::any_of(editor_.session.selection().ordered,[&](const auto& id) {
    const auto* image=editor_.session.document().raster.find_image(id);return image&&image->video;
  }));
}

void ClipsPanel::cancel() { canvas_->cancel(); }

}  // namespace vecto::ui::windows
