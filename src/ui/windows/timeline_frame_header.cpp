#include "timeline_frame_header.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/text_commands.hpp"
#include "vecto/core/timeline_commands.hpp"

namespace vecto::ui::windows {

TimelineFrameHeader::TimelineFrameHeader(core::EditorServices& editor, QWidget* parent)
  : QHeaderView(Qt::Horizontal, parent), editor_(editor) {}

double TimelineFrameHeader::frameWidth() const { return frame_width_; }

double TimelineFrameHeader::frameOffset() const { return frame_offset_; }

void TimelineFrameHeader::setFrameGeometry(double width, double offset) {
  frame_width_ = width; frame_offset_ = offset; viewport()->update();
}

double TimelineFrameHeader::frameAt(double x) const {
  return editor_.timeline.active_timeline().playback_start + (x + frame_offset_) / frame_width_ - .5;
}

double TimelineFrameHeader::frameX(double frame) const {
  return (frame - editor_.timeline.active_timeline().playback_start + .5) * frame_width_ - frame_offset_;
}

double TimelineFrameHeader::labelStep() const {
  double step = timeline_frame_interval(editor_.timeline.active_timeline().fps);
  // Double the interval at each density threshold, dropping every other label.
  while (step * frame_width_ < std::max(66.0, labelMargin() * 2 + 12)) step *= 2;
  return step;
}

void TimelineFrameHeader::paintEvent(QPaintEvent*) {
  QPainter painter(viewport());
  QStyleOptionHeader option;
  initStyleOption(&option); option.rect = viewport()->rect(); option.text.clear();
  // Common-style CE_Header restores painter.clipRegion(), which is empty when
  // no clip was set and would clip every later label; isolate its state.
  painter.save();
  style()->drawControl(QStyle::CE_Header, &option, &painter, this);
  painter.restore();
  if (!count()) return;
  // Frame geometry remains fractional; native table sections only index keys.
  const auto& timeline = editor_.timeline.active_timeline();
  const double width = std::min(double(viewport()->width()), std::max(0.0, count() * frame_width_ - frame_offset_));
  const double margin = labelMargin();
  paint_timeline_ruler_numbers(painter, frameAt(0), width / frame_width_, width, timeline.fps,
      [&](double frame) {
        return std::clamp(frameX(frame), margin, std::max(margin, width - margin));
      }, height() - 24.0, false, labelStep());
}

double TimelineFrameHeader::labelMargin() const {
  const auto& timeline = editor_.timeline.active_timeline();
  return (std::max(fontMetrics().horizontalAdvance(QString::number(timeline.playback_start)),
      fontMetrics().horizontalAdvance(QString::number(timeline.playback_end))) + 4) / 2.0;
}

}  // namespace vecto::ui::windows
