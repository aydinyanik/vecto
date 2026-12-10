#include "xsheet_view.hpp"
#include "drawing_cel_label.hpp"
#include "timeline_tween_marks.hpp"
#include "ui_icons.hpp"
#include "animation_field_surface.hpp"
#include "timeline_label_colors.hpp"
#include "ui_theme_colors.hpp"
#include "xsheet_cell_editor.hpp"
#include "xsheet_header.hpp"
#include "xsheet_layout.hpp"
#include "xsheet_selection_bar.hpp"
#include "xsheet_note_column.hpp"
#include "../system_cursor.hpp"
#include "vecto/core/animation_clip_sheets.hpp"
#include "vecto/core/drawing_layer_commands.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/timeline_commands.hpp"

#include <QtGui/QContextMenuEvent>
#include <QtGui/QKeyEvent>
#include <QtGui/QMouseEvent>
#include <QtGui/QPainter>
#include <QtWidgets/QApplication>
#include <QtWidgets/QMenu>
#include <QtWidgets/QScrollBar>
#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

namespace vecto::ui::windows {
namespace {
constexpr int kGutter = 46, kTitle = 22, kHeader = 80, kRow = 18, kEdge = 4;

bool contains(const std::vector<core::Uuid>& ids, const core::Uuid& id) { return std::ranges::find(ids, id) != ids.end(); }

// Rule weight under `frame`: 2 at each second, 1 at each quarter of it, measured
// from the second's start so quarters never drift at frame rates not divisible by 4.
int rule_after(std::int32_t frame, int second) {
  const auto offset = int(((std::int64_t(frame) + 1) % second + second) % second);
  if (offset == 0) return 2;
  for (int quarter = 1; quarter < 4; ++quarter)
    if (offset == int(std::lround(quarter * second / 4.0))) return 1;
  return 0;
}
}  // namespace

struct XsheetView::Palette {
  QColor background = neutral_theme_color(QColor(QStringLiteral("#1E2125")));
  QColor header = neutral_theme_color(QColor(QStringLiteral("#15191C")));
  QColor text = neutral_theme_color(QColor(QStringLiteral("#d6d6d6")));
  QColor faint = neutral_theme_color(QColor(QStringLiteral("#8a8d92")));
  // Orange belongs to animation keys, as on authored fields; the rest stays neutral.
  QColor key = animation_key_color(), key_fill = animation_key_fill(), key_disabled = animation_key_color(85);
  QColor selection = neutral_theme_color(QColor(QStringLiteral("#3d434c")));
  QColor current = neutral_theme_color(QColor(QStringLiteral("#272b31")));
  std::array<QColor, 3> rules{neutral_theme_color(QColor(QStringLiteral("#272a2e"))),
                              neutral_theme_color(QColor(QStringLiteral("#3d4045"))),
                              neutral_theme_color(QColor(QStringLiteral("#62656b")))};
};

XsheetView::XsheetView(core::EditorServices& editor, Actions actions, QWidget* parent)
    : QAbstractScrollArea(parent), editor_(editor), actions_(std::move(actions)),
      waveform_(editor, [this](double y) { return frame_at(y); }), thumbnails_(editor, this) {
  thumbnails_.updated = [this] {
    viewport()->update();
    preview_.refresh();
  };
  waveform_.updated = [this] { viewport()->update(); };
  setObjectName(QStringLiteral("timelineXsheet"));
  setAccessibleName(QStringLiteral("Exposure sheet"));
  setFocusPolicy(Qt::StrongFocus);
  verticalScrollBar()->setSingleStep(kRow);
  viewport()->setMouseTracking(true);
  cell_editor_ = new XsheetCellEditor(editor_, {actions_.command, [this](QKeyEvent& event) { return field_key(&event); },
      [this](QWheelEvent& event) { QApplication::sendEvent(verticalScrollBar(), &event); },
      [this] {
        press_ = cursor_;
        press_selection_ = editor_.timeline.timeline_selection().exposures;
      },
      [this](QPointF point, Qt::KeyboardModifiers modifiers) { drag_select(point, modifiers); },
      [this] { press_.reset(); }, [this] { setFocus(Qt::OtherFocusReason); }}, viewport());
  bar_ = new XsheetSelectionBar(editor_, actions_.command, viewport());
  notes_ = new XsheetNoteColumn(editor_, {actions_.command, [this](std::int32_t frame) -> std::optional<QRect> {
    const auto column = std::ranges::find(columns_, Kind::notes, &Column::kind);
    if (column == columns_.end()) return std::nullopt;
    return QRect(kGutter + column->x - horizontalScrollBar()->value(), int(row_y(frame)), column->width, kRow);
  }, [this](std::int32_t frames, int columns) {
    setFocus(Qt::OtherFocusReason);
    if (frames || columns) move_cursor(frames, columns);
  }}, viewport());
}

double XsheetView::row_y(double frame) const {
  return kHeader + (frame - editor_.timeline.active_timeline().playback_start) * kRow - verticalScrollBar()->value();
}

double XsheetView::frame_at(double y) const {
  return editor_.timeline.active_timeline().playback_start + (y - kHeader + verticalScrollBar()->value()) / kRow;
}

XsheetView::Cell XsheetView::cell(std::size_t column, std::int32_t frame) const {
  return {column, frame, columns_[column].kind, columns_[column].owner};
}

QRectF XsheetView::cell_rect(const Cell& target) const {
  const auto& column = columns_[target.column];
  return {double(kGutter + column.x - horizontalScrollBar()->value()), row_y(target.frame), double(column.width), double(kRow)};
}

std::optional<core::DrawingExposure> XsheetView::exposure_at(const Cell& target) const {
  const auto* layer = target.kind == Kind::drawing ? drawing_layer(editor_.session.document(), target.owner) : nullptr;
  if (!layer) return std::nullopt;
  const auto sheet = *core::drawing_sheet_for_edit(editor_.session.document(), target.owner);
  const auto index = core::drawing_exposure_at(sheet, target.frame);
  return index ? std::optional(sheet.exposures[*index]) : std::nullopt;
}

bool XsheetView::selected(const Cell& target) const {
  const auto exposure = exposure_at(target);
  const auto& selection = editor_.timeline.timeline_selection().exposures;
  return exposure && std::ranges::find(selection, core::DrawingExposureRef{target.owner, exposure->start}) != selection.end();
}

bool XsheetView::grip_at(const Cell& target, QPointF point) const {
  const auto box = cell_rect(target);
  return exposure_at(target) && point.x() < box.left() + kRow && point.y() < box.bottom() - kEdge &&
         ((cursor_ && cursor_->column == target.column && cursor_->frame == target.frame) || selected(target));
}

bool XsheetView::edge_at(const Cell& target, QPointF point) const {
  const auto exposure = exposure_at(target);
  return exposure && exposure->end - 1 == target.frame && point.y() >= cell_rect(target).bottom() - kEdge;
}

void XsheetView::select_exposure_at(const Cell& target) {
  if (const auto exposure = exposure_at(target); exposure && !selected(target))
    actions_.command(editor_.drawing_layers.select_drawing_exposure({target.owner, exposure->start}));
}

void XsheetView::refresh() {
  if (const auto& built = column_cache_.get(editor_); column_cache_.generation() != columns_generation_) {
    columns_ = built;
    columns_generation_ = column_cache_.generation();
  }
  // A rebuilt sheet without the dragged column or its target ends the header drag.
  if (column_drag_ && (std::ranges::find(columns_, column_drag_->layer, &Column::owner) == columns_.end() ||
                       (column_drag_->target && std::ranges::find(columns_, *column_drag_->target, &Column::owner) == columns_.end())))
    column_drag_.reset();
  const auto resolve = [&](std::optional<Cell>& held) {
    if (!held) return;
    const auto found = std::ranges::find_if(columns_, [&](const Column& c) { return c.kind == held->kind && c.owner == held->owner; });
    if (found == columns_.end()) held.reset();
    else held->column = std::size_t(found - columns_.begin());
  };
  update_scroll_ranges();
  resolve(press_);
  resolve(hover_);
  // A gesture whose column went away ends; a moving grip gives back its transaction.
  if (grip_) {
    std::optional<Cell> held = grip_->cell;
    resolve(held);
    if (held) {
      grip_->cell = *held;
    } else if (std::exchange(grip_, std::nullopt)->started) {
      QMetaObject::invokeMethod(this, [this] {
        if (editor_.session.transaction_active()) actions_.command(editor_.session.cancel_transaction());
      }, Qt::QueuedConnection);
    }
  }
  if (edge_) {
    std::optional<Cell> held = edge_->cell;
    resolve(held);
    if (held) edge_->cell = *held;
    else edge_.reset();
  }
  auto cursor = cursor_;
  resolve(cursor);
  // In Edit Source the sheet shows the clip's own frames, so its current row does too.
  const auto current = editor_.timeline.current_edit_frame();
  const bool moved = current != shown_frame_;
  // Typing and scrubbing keep their cell while the playhead moves.
  const bool follow = moved && !cell_editor_->busy();
  if (cursor && follow) cursor->frame = current;
  // Typing works as soon as the sheet opens.
  if (const auto drawing = std::ranges::find(columns_, Kind::drawing, &Column::kind); !cursor && drawing != columns_.end())
    cursor = cell(std::size_t(drawing - columns_.begin()), current);
  if (!cursor || follow || !cursor_) set_cursor(cursor);
  else cursor_ = cursor;
  if (moved) {
    shown_frame_ = current;
    const double y = row_y(current);
    if (y < kHeader || y + kRow > viewport()->height()) {
      const auto& timeline = editor_.timeline.active_timeline();
      verticalScrollBar()->setValue(int((current - timeline.playback_start) * kRow - (viewport()->height() - kHeader) / 2));
    }
  }
  place_editors();
  viewport()->update();
}

void XsheetView::update_scroll_ranges() {
  const auto& timeline = editor_.timeline.active_timeline();
  const int frames = std::max(1, timeline.playback_end - timeline.playback_start + 1);
  const int visible = std::max(0, viewport()->height() - kHeader);
  verticalScrollBar()->setRange(0, std::max(0, frames * kRow - visible));
  verticalScrollBar()->setPageStep(visible);
  const int width = columns_.empty() ? 0 : columns_.back().x + columns_.back().width;
  horizontalScrollBar()->setRange(0, std::max(0, kGutter + width - viewport()->width()));
  horizontalScrollBar()->setPageStep(viewport()->width());
}

void XsheetView::show_column(std::size_t column) {
  const auto& c = columns_[column];
  auto* bar = horizontalScrollBar();
  const int visible = viewport()->width() - kGutter;
  if (c.x < bar->value()) bar->setValue(c.x);
  else if (c.x + c.width > bar->value() + visible) bar->setValue(c.x + c.width - visible);
}

void XsheetView::resizeEvent(QResizeEvent* event) {
  QAbstractScrollArea::resizeEvent(event);
  update_scroll_ranges();
  place_editors();
}

void XsheetView::showEvent(QShowEvent* event) {
  column_cache_.invalidate();
  QAbstractScrollArea::showEvent(event);
}

void XsheetView::scrollContentsBy(int, int) {
  preview_.hide();
  place_editors();
  viewport()->update();
}

std::optional<std::size_t> XsheetView::column_at_x(double x) const {
  if (x < kGutter) return std::nullopt;
  x += horizontalScrollBar()->value() - kGutter;
  const auto found = std::ranges::find_if(columns_, [&](const Column& c) { return x >= c.x && x < c.x + c.width; });
  return found == columns_.end() ? std::nullopt : std::optional(std::size_t(found - columns_.begin()));
}

void XsheetView::finish_column_drag() {
  const auto drag = *std::exchange(column_drag_, std::nullopt);
  viewport()->update();
  if (drag.started && drag.target && *drag.target != drag.layer) actions_.command(move_xsheet_column(editor_, drag.layer, *drag.target));
}

std::optional<XsheetView::Cell> XsheetView::cell_at(QPointF point) const {
  if (point.y() < kHeader || point.x() < kGutter) return std::nullopt;
  const auto& timeline = editor_.timeline.active_timeline();
  const auto frame = std::int32_t(std::floor(frame_at(point.y())));
  if (frame < timeline.playback_start || frame > timeline.playback_end) return std::nullopt;
  const double x = point.x() - kGutter + horizontalScrollBar()->value();
  for (std::size_t i = 0; i < columns_.size(); ++i)
    if (x >= columns_[i].x && x < columns_[i].x + columns_[i].width) return cell(i, frame);
  return std::nullopt;
}

void XsheetView::place_editors() {
  std::optional<XsheetCellEditor::Target> target;
  QRect box;
  if (cursor_ && cursor_->kind == Kind::drawing && !columns_.empty()) {
    target = XsheetCellEditor::Target{cursor_->owner, cursor_->frame};
    box = cell_rect(*cursor_).toRect();
  }
  cell_editor_->place(target, QRect(box.left() + kRow, box.top() + 1, box.width() - kRow - 1, kRow - kEdge),
                      box.top() >= kHeader && box.bottom() <= viewport()->height() && box.left() >= kGutter);
  notes_->place();
  QRectF selected;
  const auto& exposures = editor_.timeline.timeline_selection().exposures;
  for (const auto& column : columns_) {
    const auto* layer = column.kind == Kind::drawing ? drawing_layer(editor_.session.document(), column.owner) : nullptr;
    const double left = kGutter + column.x - horizontalScrollBar()->value();
    if (!layer) continue;
    const auto sheet = *core::drawing_sheet_for_edit(editor_.session.document(), column.owner);
    for (const auto& ref : exposures)
      if (const auto index = ref.layer == column.owner ? core::drawing_exposure_at(sheet, ref.start) : std::nullopt)
        selected |= QRectF(left, row_y(ref.start), column.width, (sheet.exposures[*index].end - ref.start) * kRow);
  }
  bar_->place(grip_ || edge_ ? QRectF{} : selected.intersected(QRectF(kGutter, kHeader, viewport()->width(), viewport()->height())), kHeader);
}

bool XsheetView::field_key(QKeyEvent* event) {
  const bool typing = cell_editor_->typing();
  const auto step = std::max(1, editor_.drawing_layers.drawing_session().exposure);
  if (event->modifiers() & (Qt::ControlModifier | Qt::MetaModifier)) {
    if (typing) return false;
    forward_key(this, *event);
    return true;
  }
  switch (event->key()) {
    case Qt::Key_Return: case Qt::Key_Enter:
      if (cell_editor_->commit()) move_cursor(step, 0);
      return true;
    case Qt::Key_Tab: case Qt::Key_Backtab:
      cell_editor_->commit();
      move_cursor(0, event->key() == Qt::Key_Tab ? 1 : -1);
      return true;
    case Qt::Key_Up: case Qt::Key_Down: {
      const std::int32_t direction = event->key() == Qt::Key_Up ? -1 : 1;
      if (event->modifiers().testFlag(Qt::AltModifier)) actions_.move_selection(direction);
      else if (cell_editor_->commit()) move_cursor(direction, 0);
      return true;
    }
    case Qt::Key_Left: case Qt::Key_Right:
      if (typing) return false;
      move_cursor(0, event->key() == Qt::Key_Left ? -1 : 1);
      return true;
    case Qt::Key_Escape:
      if (!typing) return false;
      cell_editor_->cancel();
      place_editors();
      return true;
    case Qt::Key_PageUp: case Qt::Key_PageDown:
      if (!typing) forward_key(this, *event);
      return true;
    case Qt::Key_Delete: case Qt::Key_Backspace:
      if (typing) return false;
      actions_.command(editor_.drawing_layers.close_selected_exposures());
      return true;
    case Qt::Key_Space: {
      if (typing) return false;
      forward_key(this, *event);
      return true;
    }
    default: return false;
  }
}

void XsheetView::paint_grip(QPainter& painter, const Palette& colors, const Cell& target) {
  if (grip_color_ != colors.faint || grip_icon_.isNull()) {
    grip_color_ = colors.faint;
    grip_icon_ = ui_icon_pixmap(u"grip-vertical", QSize(12, 12), colors.faint.name().toLatin1(), devicePixelRatioF());
  }
  const auto box = cell_rect(target);
  painter.drawPixmap(QPointF(box.left() + (kRow - 12) / 2.0, box.top() + (kRow - 12) / 2.0), grip_icon_);
}

void XsheetView::paint_cells(QPainter& painter, const Palette& colors, std::int32_t first, std::int32_t last) {
  const auto& document = editor_.session.document();
  const auto& selection = editor_.timeline.timeline_selection().exposures;
  const int width = viewport()->width(), height = viewport()->height();
  const double bottom = std::min<double>(height, row_y(editor_.timeline.active_timeline().playback_end + 1));
  for (const auto& column : columns_) {
    const double left = kGutter + column.x - horizontalScrollBar()->value();
    if (left > width || left + column.width < kGutter) continue;
    if (column.kind == Kind::notes) {
      if (press_ && cursor_ && press_->kind == Kind::notes && cursor_->kind == Kind::notes) {
        const auto top = std::min(press_->frame, cursor_->frame), end = std::max(press_->frame, cursor_->frame) + 1;
        painter.fillRect(QRectF(left, row_y(top), column.width, (end - top) * kRow), colors.selection);
      }
      notes_->paint(painter, colors.text, left, column.width, first, last, [this](double frame) { return row_y(frame); }, kRow);
    } else if (column.kind == Kind::dialogue) {
      const QRectF strip(left, kHeader, column.width, std::max(0.0, bottom - kHeader));
      painter.save();
      painter.setClipRect(strip, Qt::IntersectClip);
      waveform_.paint(painter, column.source, strip.adjusted(4, 0, -4, 0), theme_color(QColor(QStringLiteral("#5b8fc0"))), Qt::Vertical);
      painter.restore();
    } else if (column.kind == Kind::camera) {
      painter.setPen(Qt::NoPen);
      for (const auto* keys : {&column.disabled_keys, &column.keys}) {
        painter.setBrush(keys == &column.keys ? colors.key : colors.key_disabled);
        for (auto key = keys->lower_bound(first); key != keys->end() && *key <= last; ++key) {
          const QPointF centre(left + column.width / 2.0, row_y(*key) + kRow / 2.0);
          painter.drawPolygon(QPolygonF({centre + QPointF(0, -4), centre + QPointF(4, 0), centre + QPointF(0, 4), centre + QPointF(-4, 0)}));
        }
      }
      painter.setBrush(Qt::NoBrush);
    } else if (const auto* layer = drawing_layer(document, column.owner)) {
      // Only keys draw borders; label colors are fills.
      auto tint = column.color;
      tint.setAlpha(26);
      painter.fillRect(QRectF(left, kHeader, column.width, std::max(0.0, bottom - kHeader)), tint);
      // Exposures as they play: composed where a clip plays them, the source's in Edit Source.
      const auto sheet = *core::drawing_sheet_for_edit(document, column.owner);
      for (std::int32_t frame = first; frame <= last; ++frame) {
        const auto index = core::drawing_exposure_at(sheet, frame);
        if (!index) continue;
        const auto& exposure = sheet.exposures[*index];
        const QRectF box(left, row_y(frame), column.width, kRow);
        if (std::ranges::find(selection, core::DrawingExposureRef{column.owner, exposure.start}) != selection.end())
          painter.fillRect(box, colors.selection);
        // The active cell's field shows its drawing.
        if (cell_editor_->visible() && cursor_ && cursor_->column == std::size_t(&column - columns_.data()) && cursor_->frame == frame) continue;
        painter.setPen(exposure.drawing.text().empty() ? colors.faint : colors.text);
        if (frame != exposure.start) {
          painter.drawLine(QPointF(left + kRow + 6, box.top()), QPointF(left + kRow + 6, box.bottom()));
          continue;
        }
        const auto label = exposure.drawing.text().empty() ? QStringLiteral("×") : drawing_cel_label(*layer, exposure.drawing, true, true);
        painter.drawText(box.adjusted(kRow + 2, 0, -4, 0), Qt::AlignVCenter | Qt::AlignLeft,
                         painter.fontMetrics().elidedText(label, Qt::ElideRight, column.width - kRow - 6));
      }
      // Where a clip plays the layer's drawings its cells are read-only and dimmed; Edit Source shows
      // the source's own cells instead.
      if (!core::drawing_sheet_edits_source(document, column.owner)) {
        auto dim = neutral_theme_color(QColor(QStringLiteral("#1b1d21")));
        dim.setAlpha(150);
        for (const auto& [start, end] : core::animation_clip_sheet_spans(document, column.owner)) {
          const double from = std::max<double>(start, first);
          const double to = std::min<double>(end, double(last) + 1.0);
          if (to > from) painter.fillRect(QRectF(left, row_y(from), column.width, row_y(to) - row_y(from)), dim);
        }
      }
      for (std::size_t i = 0; i < sheet.exposures.size(); ++i)
        if (const auto& e = sheet.exposures[i]; e.tween && core::drawing_tween_end(sheet, i) > first && e.start <= last)
          paint_tween_span(painter, sheet, i, QRectF(left, row_y(e.start), column.width, row_y(core::drawing_tween_end(sheet, i)) - row_y(e.start)), [this](double f) { return row_y(f); }, true, &editor_.session.document());
      // A keyed frame looks like an authored field keyed on the current frame; disabled keys are dashed.
      for (const auto* keys : {&column.disabled_keys, &column.keys})
        for (auto key = keys->lower_bound(first); key != keys->end() && *key <= last; ++key) {
          const QRectF box(left + 1, row_y(*key) + 1, column.width - 2, kRow - 2);
          const bool enabled = keys == &column.keys;
          if (enabled) painter.fillRect(box, colors.key_fill);
          painter.setPen(QPen(enabled ? colors.key : colors.key_disabled, 1.5, enabled ? Qt::SolidLine : Qt::DashLine));
          painter.drawRect(box);
        }
    }
    painter.setPen(colors.rules[1]);
    painter.drawLine(QPointF(left + column.width - 0.5, kHeader), QPointF(left + column.width - 0.5, height));
  }
}

void XsheetView::paint_frame_labels(QPainter& painter, const Palette& colors, int second, std::int32_t first, std::int32_t last) {
  const auto& document = editor_.session.document();
  const auto font = painter.font();
  painter.fillRect(QRect(0, kHeader, kGutter, viewport()->height() - kHeader), colors.header);
  for (std::int32_t frame = first; frame <= last; ++frame) {
    QFont number = font;
    number.setBold(rule_after(frame - 1, second) == 2);
    painter.setFont(number);
    painter.setPen(frame == editor_.timeline.current_edit_frame() ? colors.text : colors.faint);
    painter.drawText(QRectF(0, row_y(frame), kGutter - 6, kRow), Qt::AlignVCenter | Qt::AlignRight, QString::number(frame));
  }
  painter.setFont(font);
  painter.fillRect(QRect(0, 0, viewport()->width(), kHeader), colors.header);
  painter.save();
  painter.setClipRect(QRect(kGutter, 0, viewport()->width() - kGutter, kHeader));
  std::optional<std::pair<core::Uuid, core::Uuid>> drop;
  if (column_drag_ && column_drag_->target) drop.emplace(column_drag_->layer, *column_drag_->target);
  paint_xsheet_header(painter, {columns_, double(kGutter - horizontalScrollBar()->value()), kTitle, kHeader, colors.header, colors.text, drop},
                      editor_.session.document(), thumbnails_, devicePixelRatioF());
  painter.restore();
}

void XsheetView::paintEvent(QPaintEvent*) {
  waveform_.prune();
  QPainter painter(viewport());
  const auto& timeline = editor_.timeline.active_timeline();
  const int width = viewport()->width(), height = viewport()->height();
  const Palette colors;
  painter.fillRect(viewport()->rect(), colors.background);
  QFont font = painter.font();
  font.setPixelSize(11);
  painter.setFont(font);
  const auto first = std::max(timeline.playback_start, std::int32_t(std::floor(frame_at(kHeader))));
  const auto last = std::min(timeline.playback_end, std::int32_t(std::ceil(frame_at(height))));
  const auto current = editor_.timeline.current_edit_frame();
  painter.save();
  painter.setClipRect(QRect(kGutter, kHeader, width - kGutter, height - kHeader));
  if (current >= first && current <= last)
    painter.fillRect(QRectF(kGutter, row_y(current), width - kGutter, kRow), colors.current);
  paint_cells(painter, colors, first, last);
  const int second = std::max(1, int(std::lround(timeline.fps)));
  for (std::int32_t frame = first; frame <= last; ++frame) {
    painter.setPen(colors.rules[std::size_t(rule_after(frame, second))]);
    const double y = row_y(frame) + kRow - 0.5;
    painter.drawLine(QPointF(kGutter, y), QPointF(width, y));
  }
  if (cursor_) {
    const auto box = cell_rect(*cursor_);
    if (cursor_->kind == Kind::drawing && exposure_at(*cursor_)) paint_grip(painter, colors, *cursor_);
    painter.setPen(QPen(colors.text, hasFocus() || isAncestorOf(QApplication::focusWidget()) ? 2 : 1));
    painter.drawRect(box.adjusted(1, 1, -1, -1));
  }
  if (hover_ && hover_->kind == Kind::drawing && selected(*hover_) &&
      !(cursor_ && cursor_->column == hover_->column && cursor_->frame == hover_->frame))
    paint_grip(painter, colors, *hover_);
  if (edge_) {
    const auto box = cell_rect(edge_->cell);
    const double y = row_y(edge_->end + edge_->delta);
    painter.setPen(QPen(colors.text, 2));
    painter.drawLine(QPointF(box.left(), y), QPointF(box.right(), y));
  }
  painter.restore();
  paint_frame_labels(painter, colors, second, first, last);
  if (std::ranges::none_of(columns_, [](const Column& c) { return c.kind == Kind::drawing; })) {
    const int left = kGutter + (columns_.empty() ? 0 : columns_.back().x + columns_.back().width) - horizontalScrollBar()->value();
    painter.setPen(colors.faint);
    painter.drawText(QRect(left, kHeader, width - left, height - kHeader), Qt::AlignCenter | Qt::TextWordWrap,
                     QStringLiteral("Select Drawing Layers, or show the whole document, to fill the Xsheet"));
  }
}

void XsheetView::set_cursor(std::optional<Cell> target) {
  const bool other_column = !cursor_ || !target || cursor_->column != target->column;
  const bool focused = hasFocus() || isAncestorOf(QApplication::focusWidget());
  cell_editor_->cancel();
  cursor_ = target;
  // The window then treats the view as text entry, so letters reach the cell, not tools.
  setProperty("vectoTextEntry", cursor_ && (cursor_->kind == Kind::drawing || cursor_->kind == Kind::notes));
  if (cursor_ && other_column) show_column(cursor_->column);
  place_editors();
  if (focused && cursor_ && cursor_->kind == Kind::drawing && cell_editor_->visible() && !notes_->editing()) cell_editor_->focus();
  else if (focused && !notes_->editing() && !hasFocus()) setFocus(Qt::OtherFocusReason);
  viewport()->update();
}

void XsheetView::jump(std::int32_t frame) {
  // In Edit Source the sheet shows the clip's own frames; the scene playhead goes where that frame plays.
  frame = editor_.timeline.scene_frame_for_edit(frame);
  if (frame != editor_.timeline.current_frame()) actions_.command(editor_.timeline.set_current_frame(frame));
}

void XsheetView::focus_layer(const core::Uuid& layer, std::int32_t frame) {
  // An already selected layer keeps the object selection, and with it the other columns.
  if (contains(editor_.drawing_layers.selected_drawing_layers(), layer)) return;
  const auto sheet = *core::drawing_sheet_for_edit(editor_.session.document(), layer);
  const auto drawing = core::exposed_drawing(sheet, frame);
  actions_.command(editor_.session.set_selection(drawing.text().empty() ? layer : drawing));
}

void XsheetView::press_cell(Cell target, Qt::KeyboardModifiers modifiers) {
  set_cursor(target);
  if (target.kind == Kind::drawing) {
    // An in-between cell of a tween span (in a gap too) opens the Tween bar instead of selecting.
    const auto sheet = core::drawing_sheet_for_edit(editor_.session.document(), target.owner);
    const auto span = sheet ? core::drawing_tween_span_at(*sheet, target.frame) : std::nullopt;
    if (const auto exposure = exposure_at(target); span && target.frame > sheet->exposures[*span].start && !modifiers) {
      jump(target.frame);
      editor_.drawing_layers.open_tween_bar(target.owner);
      return actions_.command({true, {}});
    } else if (exposure) {
      const auto gesture = modifiers.testFlag(Qt::ControlModifier) ? core::SelectionGesture::toggle
          : modifiers.testFlag(Qt::ShiftModifier) ? core::SelectionGesture::add : core::SelectionGesture::replace;
      actions_.command(editor_.drawing_layers.select_drawing_exposure({target.owner, exposure->start}, gesture));
    } else if (!(modifiers & (Qt::ControlModifier | Qt::ShiftModifier))) {
      actions_.command(editor_.timeline.select_timeline_keys({}, {}));
    }
    focus_layer(target.owner, target.frame);
  }
  jump(target.frame);
}

void XsheetView::select_rectangle(Cell a, Cell b, bool add) {
  const auto& document = editor_.session.document();
  auto refs = add ? press_selection_ : std::vector<core::DrawingExposureRef>{};
  for (auto c = std::min(a.column, b.column); c <= std::max(a.column, b.column); ++c) {
    if (columns_[c].kind != Kind::drawing) continue;
    const auto sheet = *core::drawing_sheet_for_edit(document, columns_[c].owner);
    for (const auto& exposure : sheet.exposures)
      if (exposure.start <= std::max(a.frame, b.frame) && exposure.end > std::min(a.frame, b.frame) &&
          std::ranges::find(refs, core::DrawingExposureRef{columns_[c].owner, exposure.start}) == refs.end())
        refs.push_back({columns_[c].owner, exposure.start});
  }
  actions_.command(editor_.timeline.select_timeline_keys({}, refs));
}

void XsheetView::mousePressEvent(QMouseEvent* event) {
  setFocus(Qt::MouseFocusReason);
  preview_.hide();
  if (event->button() == Qt::LeftButton && event->position().y() < kHeader) {
    if (const auto column = column_at_x(event->position().x()); column && columns_[*column].kind == Kind::drawing)
      column_drag_ = XsheetColumnDrag{columns_[*column].owner, event->position().x()};
    return;
  }
  const auto target = cell_at(event->position());
  if (!target || event->button() != Qt::LeftButton) return;
  if (grip_at(*target, event->position())) {
    select_exposure_at(*target);
    grip_ = Grip{*target};
    place_editors();
    return;
  }
  if (edge_at(*target, event->position())) {
    select_exposure_at(*target);
    const auto exposure = *exposure_at(*target);
    edge_ = Edge{*target, exposure.start, exposure.end, 0};
    place_editors();
    return;
  }
  press_ = target;
  press_selection_ = editor_.timeline.timeline_selection().exposures;
  press_cell(*target, event->modifiers());
}

void XsheetView::mouseMoveEvent(QMouseEvent* event) {
  if (column_drag_) {
    const auto column = column_at_x(event->position().x());
    if (column_drag_->follow(event->position().x(), column ? &columns_[*column] : nullptr, editor_.session.document())) viewport()->update();
    return;
  }
  const auto delta = [&](const Cell& from) {
    return std::int32_t(std::floor(frame_at(event->position().y()))) - from.frame;
  };
  if (grip_) {
    if (!grip_->started) {
      if (std::abs(event->position().y() - (cell_rect(grip_->cell).center().y())) < QApplication::startDragDistance()) return;
      grip_->copy = event->modifiers().testFlag(Qt::AltModifier);
      const auto begun = editor_.timeline.begin_key_transaction(grip_->copy ? "Reuse Drawings" : "Move Exposures");
      if (!begun.ok) {
        grip_.reset();
        actions_.command(begun);
        return;
      }
      grip_->started = true;
    }
    grip_->delta = delta(grip_->cell);
    actions_.command(grip_->copy
        ? editor_.timeline.stream_selected_key_transform(grip_->delta, 0, true)
        : editor_.drawing_layers.stream_roll_selected_exposures(grip_->delta));
    return;
  }
  if (edge_) {
    const auto end = std::max(edge_->start + 1, std::int32_t(std::lround(frame_at(event->position().y()))));
    edge_->delta = end - edge_->end;
    viewport()->update();
    return;
  }
  if (!(event->buttons() & Qt::LeftButton)) {
    const auto target = cell_at(event->position());
    const bool changed = target.has_value() != hover_.has_value() ||
        (target && hover_ && (target->column != hover_->column || target->frame != hover_->frame));
    hover_ = target;
    std::optional<core::Uuid> shown;
    if (const auto exposure = target ? exposure_at(*target) : std::nullopt; exposure && !exposure->drawing.text().empty()) shown = exposure->drawing;
    if (const auto column = event->position().y() >= kTitle && event->position().y() < kHeader ? column_at_x(event->position().x()) : std::nullopt;
        column && columns_[*column].kind == Kind::drawing) {
      const auto* layer = drawing_layer(editor_.session.document(), columns_[*column].owner);
      if (layer && !layer->children.empty()) shown = layer->children.front();
    }
    if (shown) preview_.show(*shown, viewport()->mapToGlobal(event->position().toPoint()));
    else preview_.hide();
    viewport()->setCursor(system_cursor(target && target->kind == Kind::drawing && edge_at(*target, event->position())
        ? Qt::SizeVerCursor : Qt::ArrowCursor));
    if (changed) viewport()->update();
    return;
  }
  drag_select(event->position(), event->modifiers());
}

void XsheetView::drag_select(QPointF point, Qt::KeyboardModifiers modifiers) {
  if (!press_ || !cursor_) return;
  if (const auto target = cell_at(point); target && (target->column != cursor_->column || target->frame != cursor_->frame)) {
    set_cursor(target);
    if (press_->kind == Kind::notes) viewport()->update();
    else select_rectangle(*press_, *target, modifiers.testFlag(Qt::ShiftModifier));
  }
}

void XsheetView::mouseReleaseEvent(QMouseEvent* event) {
  if (column_drag_) {
    finish_column_drag();
    return;
  }
  if (const auto grip = std::exchange(grip_, std::nullopt)) {
    if (!grip->started) {
      press_cell(grip->cell, event->modifiers());
    } else {
      actions_.command(editor_.session.commit_transaction());
      set_cursor(cell(grip->cell.column, grip->cell.frame + grip->delta));
      jump(grip->cell.frame + grip->delta);
    }
    return;
  }
  if (const auto edge = std::exchange(edge_, std::nullopt)) {
    if (edge->delta) actions_.command(editor_.drawing_layers.roll_hold_end(edge->cell.owner, edge->start, edge->end + edge->delta));
    else place_editors();
    viewport()->update();
    return;
  }
  const auto press = std::exchange(press_, std::nullopt);
  if (press && cursor_ && press->kind == Kind::notes && cursor_->column == press->column && cursor_->frame != press->frame)
    notes_->open(std::min(press->frame, cursor_->frame), std::max(press->frame, cursor_->frame), {}, false);
}

void XsheetView::mouseDoubleClickEvent(QMouseEvent* event) {
  const auto target = cell_at(event->position());
  if (!target || event->button() != Qt::LeftButton || target->kind != Kind::notes) return;
  const auto* note = notes_->note_at(target->frame);
  notes_->open(target->frame, target->frame, note ? QString::fromStdString(note->name) : QString{}, true);
}

void XsheetView::leaveEvent(QEvent* event) {
  preview_.hide();
  if (std::exchange(hover_, std::nullopt)) viewport()->update();
  QAbstractScrollArea::leaveEvent(event);
}

void XsheetView::contextMenuEvent(QContextMenuEvent* event) {
  // A drawing layer's header and thumbnail carry its label color.
  if (event->pos().y() < kHeader) {
    if (const auto column = column_at_x(event->pos().x()); column && columns_[*column].kind == Kind::drawing) {
      const auto layer = columns_[*column].owner;
      auto targets = editor_.drawing_layers.selected_drawing_layers();
      if (!contains(targets, layer)) targets = {layer};
      exec_label_color_menu(this, event->globalPos(), targets, [this, targets](QColor color) {
        column_cache_.invalidate();
        actions_.label_color(targets, color);
        refresh();
      });
    }
    event->accept();
    return;
  }
  const auto target = cell_at(QPointF(event->pos()));
  if (target && target->kind == Kind::notes) {
    set_cursor(target);
    QMenu menu(this);
    const auto* note = notes_->note_at(target->frame);
    const auto text = note ? QString::fromStdString(note->name) : QString{};
    menu.addAction(note ? QStringLiteral("Edit Note") : QStringLiteral("Add Note"), this,
                   [this, frame = target->frame, text] { notes_->open(frame, frame, text, true); });
    if (note) menu.addAction(QStringLiteral("Delete Note"), this, [this, id = note->id] { actions_.command(editor_.timeline.delete_marker(id)); });
    menu.exec(event->globalPos());
    event->accept();
    return;
  }
  if (!target || target->kind != Kind::drawing) return;
  set_cursor(target);
  select_exposure_at(*target);
  focus_layer(target->owner, target->frame);
  jump(target->frame);
  QMenu menu(this);
  actions_.drawing_menu(menu);
  if (auto* drawing = menu.findChild<QMenu*>(QStringLiteral("timelineDrawingMenu"))) drawing->exec(event->globalPos());
  event->accept();
}

bool XsheetView::event(QEvent* event) {
  // Tab moves between columns, and leaves the view only past the last or first one.
  if (event->type() == QEvent::KeyPress && cursor_) {
    const auto key = static_cast<QKeyEvent*>(event)->key();
    if ((key == Qt::Key_Tab && cursor_->column + 1 < columns_.size()) || (key == Qt::Key_Backtab && cursor_->column > 0)) {
      keyPressEvent(static_cast<QKeyEvent*>(event));
      return true;
    }
  }
  return QAbstractScrollArea::event(event);
}

void XsheetView::move_cursor(std::int32_t frames, int columns) {
  if (columns_.empty()) return;
  auto target = cursor_ ? *cursor_ : cell(0, editor_.timeline.current_edit_frame());
  const auto& timeline = editor_.timeline.active_timeline();
  target = cell(std::size_t(std::clamp<int>(int(target.column) + columns, 0, int(columns_.size()) - 1)),
                std::clamp<std::int32_t>(target.frame + frames, timeline.playback_start, timeline.playback_end));
  set_cursor(target);
  if (frames) jump(target.frame);
}

void XsheetView::keyPressEvent(QKeyEvent* event) {
  // Ctrl chords are timeline-wide navigation (drawings, markers).
  if (event->modifiers().testFlag(Qt::ControlModifier)) { event->ignore(); return; }
  if (grip_ && event->key() == Qt::Key_Escape) {
    if (std::exchange(grip_, std::nullopt)->started) actions_.command(editor_.session.cancel_transaction());
    else place_editors();
    return;
  }
  if (column_drag_ && event->key() == Qt::Key_Escape) {
    column_drag_.reset();
    viewport()->update();
    return;
  }
  if (edge_ && event->key() == Qt::Key_Escape) {
    edge_.reset();
    place_editors();
    viewport()->update();
    return;
  }
  const bool alt = event->modifiers().testFlag(Qt::AltModifier);
  const bool notes = cursor_ && cursor_->kind == Kind::notes;
  if (notes) {
    const auto* note = notes_->note_at(cursor_->frame);
    if (event->key() == Qt::Key_Delete || event->key() == Qt::Key_Backspace) {
      if (note) {
        const auto id = note->id;
        actions_.command(editor_.timeline.delete_marker(id));
      }
      return;
    }
    if (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter || event->key() == Qt::Key_F2) {
      notes_->open(cursor_->frame, cursor_->frame, note ? QString::fromStdString(note->name) : QString{}, true);
      return;
    }
    // Typing on a Notes cell starts its note, replacing any text, as in a spreadsheet.
    const auto text = event->text();
    if (!alt && text.size() == 1 && text[0].isPrint() && !text[0].isSpace()) {
      notes_->open(cursor_->frame, cursor_->frame, text, false);
      return;
    }
  }
  if (cursor_ && cursor_->kind == Kind::drawing && cell_editor_->visible() && !alt && event->text().size() == 1 &&
      event->text()[0].isPrint() && !event->text()[0].isSpace()) {
    cell_editor_->type(*event);
    return;
  }
  switch (event->key()) {
    case Qt::Key_Up: case Qt::Key_Down: {
      const std::int32_t direction = event->key() == Qt::Key_Up ? -1 : 1;
      if (alt) actions_.move_selection(direction);
      else move_cursor(direction, 0);
      return;
    }
    case Qt::Key_Left: move_cursor(0, -1); return;
    case Qt::Key_Right: case Qt::Key_Tab: move_cursor(0, 1); return;
    case Qt::Key_Backtab: move_cursor(0, -1); return;
    case Qt::Key_Return: case Qt::Key_Enter: move_cursor(std::max(1, editor_.drawing_layers.drawing_session().exposure), 0); return;
    case Qt::Key_Backspace: case Qt::Key_Delete: actions_.command(editor_.drawing_layers.close_selected_exposures()); return;
    default: break;
  }
  QAbstractScrollArea::keyPressEvent(event);
}

}  // namespace vecto::ui::windows
