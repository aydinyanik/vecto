#include "xsheet_note_column.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/timeline_commands.hpp"

#include <QtGui/QKeyEvent>
#include <QtGui/QPainter>
#include <QtWidgets/QLineEdit>
#include <algorithm>
#include <utility>

namespace vecto::ui::windows {

XsheetNoteColumn::XsheetNoteColumn(core::EditorServices& editor, Host host, QWidget* viewport)
    : QObject(viewport), editor_(editor), host_(std::move(host)) {
  editor_widget_ = new QLineEdit(viewport);
  editor_widget_->setObjectName(QStringLiteral("xsheetNoteEditor"));
  editor_widget_->setAccessibleName(QStringLiteral("Note"));
  editor_widget_->hide();
  editor_widget_->installEventFilter(this);
}

const core::EditorialMarker* XsheetNoteColumn::note_at(std::int32_t frame) const {
  const auto* board = editor_.session.document().find_artboard(editor_.session.active_artboard_id());
  if (!board) return nullptr;
  const auto fps = editor_.timeline.active_timeline().fps;
  // A marker starting on this row is the one its label shows; otherwise the note spanning it.
  const core::EditorialMarker* spanning = nullptr;
  for (const auto& marker : board->markers) {
    const auto start = core::editorial_frame(marker.start, fps);
    if (start == frame) return &marker;
    if (!spanning && start < frame && frame < start + std::max(1, core::editorial_frame(marker.duration, fps))) spanning = &marker;
  }
  return spanning;
}

bool XsheetNoteColumn::editing() const noexcept { return edit_.has_value(); }

void XsheetNoteColumn::open(std::int32_t first, std::int32_t last, const QString& text, bool select_all) {
  const auto* existing = first == last ? note_at(first) : nullptr;
  edit_ = Edit{existing ? std::optional(*existing) : std::nullopt, first, last};
  editor_widget_->setText(text);
  place();
  if (!edit_) return;
  editor_widget_->show();
  editor_widget_->setFocus(Qt::OtherFocusReason);
  if (select_all) editor_widget_->selectAll();
  else editor_widget_->end(false);
}

void XsheetNoteColumn::place() {
  if (!edit_) return;
  if (const auto cell = host_.cell(edit_->first)) editor_widget_->setGeometry(*cell);
  else cancel();
}

void XsheetNoteColumn::commit() {
  const auto edit = std::exchange(edit_, std::nullopt);
  if (!edit) return;
  editor_widget_->hide();
  const auto name = editor_widget_->text().trimmed().toStdString();
  auto marker = edit->marker.value_or(core::EditorialMarker{});
  if (!edit->marker) {
    if (name.empty()) return;
    const auto fps = editor_.timeline.active_timeline().fps;
    marker.start = {double(edit->first), fps};
    marker.duration = {edit->first == edit->last ? 0.0 : double(edit->last - edit->first + 1), fps};
  } else if (marker.name == name) {
    return;
  }
  marker.name = name;
  host_.command(editor_.timeline.set_marker(std::move(marker)));
}

void XsheetNoteColumn::cancel() {
  edit_.reset();
  editor_widget_->hide();
}

bool XsheetNoteColumn::eventFilter(QObject* watched, QEvent* event) {
  if (watched != editor_widget_) return QObject::eventFilter(watched, event);
  if (event->type() == QEvent::FocusOut) commit();
  if (event->type() != QEvent::KeyPress) return QObject::eventFilter(watched, event);
  int frames = 0, columns = 0;
  switch (static_cast<QKeyEvent*>(event)->key()) {
    case Qt::Key_Return: case Qt::Key_Enter: case Qt::Key_Down: frames = 1; break;
    case Qt::Key_Up: frames = -1; break;
    case Qt::Key_Tab: columns = 1; break;
    case Qt::Key_Backtab: columns = -1; break;
    case Qt::Key_Escape:
      cancel();
      host_.leave(0, 0);
      return true;
    default: return QObject::eventFilter(watched, event);
  }
  commit();
  host_.leave(frames, columns);
  return true;
}

void XsheetNoteColumn::paint(QPainter& painter, QColor color, double left, int width, std::int32_t first, std::int32_t last,
                             const std::function<double(double)>& row_y, int row) const {
  const auto* board = editor_.session.document().find_artboard(editor_.session.active_artboard_id());
  if (!board) return;
  const auto fps = editor_.timeline.active_timeline().fps;
  painter.setPen(color);
  std::optional<std::int32_t> labelled;
  for (const auto& note : board->markers) {
    const auto start = core::editorial_frame(note.start, fps);
    const auto end = start + std::max(1, core::editorial_frame(note.duration, fps));
    if (start > last || end <= first) continue;
    if (end - 1 > start && end - 1 >= first)
      painter.drawLine(QPointF(left + 6, row_y(std::max(start + 1, first))), QPointF(left + 6, row_y(std::min(end - 1, last) + 1)));
    if (start >= first && std::exchange(labelled, start) != start)
      painter.drawText(QRectF(left + 4, row_y(start), width - 8, row), Qt::AlignVCenter | Qt::AlignLeft,
                       painter.fontMetrics().elidedText(note.name.empty() ? QStringLiteral("▾") : QString::fromStdString(note.name),
                                                        Qt::ElideRight, width - 8));
  }
}

}  // namespace vecto::ui::windows
