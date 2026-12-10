#include "timeline_marker_strip.hpp"
#include "timeline_visibility_table.hpp"
#include "ui_theme_colors.hpp"
#include "../system_cursor.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/timeline_commands.hpp"

#include <QtGui/QContextMenuEvent>
#include <QtGui/QKeyEvent>
#include <QtGui/QMouseEvent>
#include <QtGui/QPainter>
#include <QtWidgets/QHeaderView>
#include "product_dialog.hpp"
#include <QtWidgets/QMenu>
#include <QtWidgets/QToolTip>
#include <algorithm>
#include <cmath>
#include <utility>

namespace vecto::ui::windows {
namespace {
constexpr int kHeight = 17;
constexpr double kEdge = 5;
}  // namespace

bool edit_marker_note(QWidget* parent, core::EditorialMarker& marker) {
  const auto text = prompt_text(parent, QStringLiteral("Marker"), QStringLiteral("Bookmark name or dialogue note"),
                                QString::fromStdString(marker.name));
  if (text) marker.name = text->trimmed().toStdString();
  return text.has_value();
}

TimelineMarkerStrip::TimelineMarkerStrip(core::EditorServices& editor, TimelineVisibilityTable& table,
                                         std::function<void(core::ActionResult)> command, std::function<bool()> available,
                                         QWidget* parent)
    : QWidget(table.horizontalHeader()->viewport()), editor_(editor), table_(table), command_(std::move(command)), available_(std::move(available)) {
  (void)parent;
  setObjectName(QStringLiteral("timelineRulerMarkers"));
  setAccessibleName(QStringLiteral("Markers"));
  setFixedHeight(kHeight);
  setAttribute(Qt::WA_TransparentForMouseEvents);
  setAttribute(Qt::WA_NoSystemBackground);
  table_.horizontalHeader()->viewport()->setMouseTracking(true);
  table_.horizontalHeader()->viewport()->installEventFilter(this);
  table_.horizontalHeader()->installEventFilter(this);
  table_.installEventFilter(this);
  setGeometry(0, 0, parentWidget()->width(), kHeight);
}

const std::vector<core::EditorialMarker>* TimelineMarkerStrip::markers() const {
  const auto* board = editor_.session.document().find_artboard(editor_.session.active_artboard_id());
  return board ? &board->markers : nullptr;
}

void TimelineMarkerStrip::refresh() {
  setVisible(available_());
  raise();
  const auto* list = markers();
  const auto stored = [&](const core::Uuid& id) -> const core::EditorialMarker* {
    if (!list) return nullptr;
    const auto found = std::ranges::find(*list, id, &core::EditorialMarker::id);
    return found == list->end() ? nullptr : &*found;
  };
  if (selected_ && !stored(*selected_)) selected_.reset();
  // An undo during a drag changes the marker under it; releasing must not restore the old copy.
  if (const auto* marker = drag_ ? stored(drag_->marker.id) : nullptr; drag_ && (!marker || *marker != drag_->marker)) drag_.reset();
  update();
}

void TimelineMarkerStrip::hideEvent(QHideEvent* event) {
  drag_.reset();
  QWidget::hideEvent(event);
}

bool TimelineMarkerStrip::event(QEvent* event) {
  if (event->type() == QEvent::ToolTip) {
    const auto* help = static_cast<QHelpEvent*>(event);
    const auto* marker = marker_at(QPointF(help->pos()));
    // Only a marker's own name shows on hover; the ruler has no other hover help.
    if (marker && !marker->name.empty()) QToolTip::showText(help->globalPos(), QString::fromStdString(marker->name), this);
    else QToolTip::hideText();
    return true;
  }
  return QWidget::event(event);
}

bool TimelineMarkerStrip::eventFilter(QObject* watched, QEvent* event) {
  const bool ruler = watched == table_.horizontalHeader() || watched == table_.horizontalHeader()->viewport();
  if (ruler && event->type() == QEvent::Resize) setGeometry(0, 0, parentWidget()->width(), kHeight);
  if (!isVisible()) return false;
  if (event->type() == QEvent::ShortcutOverride && drag_ && static_cast<QKeyEvent*>(event)->key() == Qt::Key_Escape) {
    event->accept(); return true;
  }
  if (event->type() == QEvent::KeyPress && drag_ && static_cast<QKeyEvent*>(event)->key() == Qt::Key_Escape) {
    keyPressEvent(static_cast<QKeyEvent*>(event)); return true;
  }
  if (ruler && event->type() == QEvent::MouseButtonPress) {
    auto* mouse = static_cast<QMouseEvent*>(event);
    if (mouse->button() == Qt::MiddleButton && marker_at(mouse->position())) {
      table_.setFocus(Qt::MouseFocusReason); mousePressEvent(mouse); return true;
    }
  }
  if (ruler && event->type() == QEvent::MouseMove && drag_) { mouseMoveEvent(static_cast<QMouseEvent*>(event)); return true; }
  if (ruler && event->type() == QEvent::MouseButtonRelease && drag_ && static_cast<QMouseEvent*>(event)->button() == Qt::MiddleButton) {
    mouseMoveEvent(static_cast<QMouseEvent*>(event)); mouseReleaseEvent(static_cast<QMouseEvent*>(event)); return true;
  }
  if (ruler && event->type() == QEvent::ContextMenu) { contextMenuEvent(static_cast<QContextMenuEvent*>(event)); return true; }
  if (ruler && event->type() == QEvent::ToolTip && marker_at(static_cast<QHelpEvent*>(event)->pos())) return this->event(event);
  if (event->type() == QEvent::WindowDeactivate || event->type() == QEvent::Hide || event->type() == QEvent::UngrabMouse) {
    drag_.reset(); update();
  }
  return QWidget::eventFilter(watched, event);
}

bool TimelineMarkerStrip::takes_middle_press(QPointF global) const {
  return isVisible() && marker_at(mapFromGlobal(global)) != nullptr;
}

TimelineMarkerStrip::Span TimelineMarkerStrip::span(const core::EditorialMarker& marker) const {
  if (drag_ && drag_->marker.id == marker.id) return drag_->shown;
  const auto fps = editor_.timeline.active_timeline().fps;
  return {core::editorial_frame(marker.start, fps), std::max(0, core::editorial_frame(marker.duration, fps))};
}

double TimelineMarkerStrip::grid_left() const { return mapFromGlobal(table_.viewport()->mapToGlobal(QPointF())).x(); }

double TimelineMarkerStrip::frame_at(double x) const { return table_.frameAt(x - grid_left()); }

QRectF TimelineMarkerStrip::marker_rect(Span value, double left) const {
  const double width = table_.frameWidth(), x = left + table_.frameX(value.start);
  if (value.frames == 0) return {x - kEdge, 0, 2 * kEdge, double(kHeight)};
  return {x, 3, value.frames * width, height() - 6.0};
}

bool TimelineMarkerStrip::on_end(const core::EditorialMarker& marker, QPointF point) const {
  const auto value = span(marker);
  const auto box = marker_rect(value, grid_left());
  return value.frames > 0 && std::abs(point.x() - box.right()) <= kEdge && point.x() > box.left() + box.width() * 2 / 3;
}

const core::EditorialMarker* TimelineMarkerStrip::marker_at(QPointF point) const {
  const auto* list = markers();
  const double left = grid_left();
  if (!list || point.x() < left) return nullptr;
  for (auto m = list->rbegin(); m != list->rend(); ++m) {
    auto box = marker_rect(span(*m), left).adjusted(-1, 0, 1, 0);
    if (span(*m).frames == 0 && !m->name.empty()) box.setRight(box.right() + 4 + std::min(160, fontMetrics().horizontalAdvance(QString::fromStdString(m->name))));
    if (box.contains(point)) return &*m;
  }
  return nullptr;
}

void TimelineMarkerStrip::paintEvent(QPaintEvent*) {
  QPainter painter(this);
  painter.setRenderHint(QPainter::Antialiasing);
  const auto faint = neutral_theme_color(QColor(QStringLiteral("#8a8d92")));
  const auto text = neutral_theme_color(QColor(QStringLiteral("#d6d6d6")));
  const auto accent = theme_color(QColor(QStringLiteral("#dfb58e")));
  const double left = grid_left();
  QFont font = painter.font();
  font.setPixelSize(11);
  painter.setFont(font);
  painter.setClipRect(QRectF(left, 0, width() - left, height()));
  if (const auto* list = markers()) {
    for (const auto& marker : *list) {
      const auto value = span(marker);
      const auto box = marker_rect(value, left);
      if (box.left() > width() || box.right() < left - 200) continue;
      const bool selected = selected_ == marker.id;
      auto fill = accent;
      fill.setAlpha(selected ? 150 : 80);
      const auto name = QString::fromStdString(marker.name);
      if (value.frames == 0) {
        const QPointF tip(box.center().x(), height() - 3.0);
        painter.setPen(Qt::NoPen);
        painter.setBrush(selected ? text : accent);
        painter.drawPolygon(QPolygonF({tip, tip + QPointF(-kEdge, -kEdge - 4), tip + QPointF(kEdge, -kEdge - 4)}));
        painter.setPen(selected ? text : faint);
        painter.drawText(QRectF(box.right() + 2, 0, 160, height()), Qt::AlignVCenter | Qt::AlignLeft,
                         painter.fontMetrics().elidedText(name, Qt::ElideRight, 160));
      } else {
        painter.setPen(selected ? QPen(text, 1) : Qt::NoPen);
        painter.setBrush(fill);
        const qreal radius = ui_corner_radius(3, this);
        painter.drawRoundedRect(box.adjusted(0.5, 0.5, -0.5, -0.5), radius, radius);
        painter.setPen(text);
        painter.drawText(box.adjusted(4, 0, -4, 0), Qt::AlignVCenter | Qt::AlignLeft,
                         painter.fontMetrics().elidedText(name, Qt::ElideRight, int(box.width()) - 8));
      }
    }
  }
}

void TimelineMarkerStrip::commit(core::EditorialMarker marker, Span value) {
  const auto fps = editor_.timeline.active_timeline().fps;
  marker.start = {double(value.start), fps};
  marker.duration = {double(value.frames), fps};
  command_(editor_.timeline.set_marker(std::move(marker)));
}

void TimelineMarkerStrip::add_at_playhead() {
  add_at_frame(editor_.timeline.current_frame());
}

void TimelineMarkerStrip::add_at_frame(std::int32_t current) {
  const auto fps = editor_.timeline.active_timeline().fps;
  if (const auto* list = markers()) {
    const auto found = std::ranges::find_if(*list, [&](const core::EditorialMarker& m) { return core::editorial_frame(m.start, fps) == current; });
    if (found != list->end()) {
      selected_ = found->id;
      update();
      command_({false, "A marker already starts at this frame"});
      return;
    }
  }
  core::EditorialMarker marker;
  selected_ = marker.id;
  commit(std::move(marker), {current, 0});
}

void TimelineMarkerStrip::mousePressEvent(QMouseEvent* event) {
  drag_.reset();
  if (event->button() != Qt::MiddleButton || event->position().x() < grid_left()) return;
  const auto frame = std::int32_t(std::lround(frame_at(event->position().x())));
  const auto* marker = marker_at(event->position());
  if (!marker || editor_.session.transaction_active()) return;
  selected_ = marker->id;
  drag_ = Drag{*marker, frame, on_end(*marker, event->position()) || event->modifiers().testFlag(Qt::ShiftModifier), span(*marker)};
  update();
}

void TimelineMarkerStrip::mouseMoveEvent(QMouseEvent* event) {
  if (!drag_) {
    const auto* marker = marker_at(event->position());
    setCursor(system_cursor(marker && on_end(*marker, event->position()) ? Qt::SizeHorCursor : Qt::ArrowCursor));
    return;
  }
  const auto fps = editor_.timeline.active_timeline().fps;
  const Span origin{core::editorial_frame(drag_->marker.start, fps), std::max(0, core::editorial_frame(drag_->marker.duration, fps))};
  const auto delta = std::int32_t(std::lround(frame_at(event->position().x()))) - drag_->press_frame;
  drag_->shown = drag_->resize ? Span{origin.start, std::max(0, origin.frames + delta)} : Span{origin.start + delta, origin.frames};
  update();
}

void TimelineMarkerStrip::mouseReleaseEvent(QMouseEvent* event) {
  if (!drag_ || event->button() != Qt::MiddleButton) return;
  auto drag = std::exchange(drag_, std::nullopt);
  const auto fps = editor_.timeline.active_timeline().fps;
  if (drag->shown.start != core::editorial_frame(drag->marker.start, fps) ||
      drag->shown.frames != std::max(0, core::editorial_frame(drag->marker.duration, fps)))
    commit(std::move(drag->marker), drag->shown);
  update();
}

void TimelineMarkerStrip::contextMenuEvent(QContextMenuEvent* event) {
  drag_.reset();
  const auto* found = marker_at(QPointF(event->pos()));
  std::optional<core::EditorialMarker> marker;
  if (found) {
    marker = *found;
    selected_ = found->id;
    update();
  }
  QMenu menu(this);
  menu.setObjectName(QStringLiteral("timelineMarkerMenu"));
  const auto here = std::int32_t(std::lround(frame_at(event->pos().x())));
  menu.addAction(QStringLiteral("Add Marker Here"), this, [this, here] { add_at_frame(here); });
  menu.addAction(QStringLiteral("Add Marker at Playhead"), this, [this] { add_at_playhead(); });
  if (marker) {
    menu.addAction(QStringLiteral("Edit Name / Note…"), this, [this, marker]() mutable {
      if (edit_marker_note(this, *marker)) command_(editor_.timeline.set_marker(std::move(*marker)));
    });
    menu.addAction(QStringLiteral("Delete Marker"), this, [this, id = marker->id] { command_(editor_.timeline.delete_marker(id)); });
  }
  menu.addSeparator();
  menu.addAction(QStringLiteral("Previous Marker"), this, [this] { command_(editor_.timeline.step_to_marker(-1)); });
  menu.addAction(QStringLiteral("Next Marker"), this, [this] { command_(editor_.timeline.step_to_marker(1)); });
  menu.exec(event->globalPos());
  event->accept();
}

void TimelineMarkerStrip::keyPressEvent(QKeyEvent* event) {
  if (event->key() == Qt::Key_Escape && drag_) {
    drag_.reset();
    update();
    return;
  }
  QWidget::keyPressEvent(event);
}
}  // namespace vecto::ui::windows
