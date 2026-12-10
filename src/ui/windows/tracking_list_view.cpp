#include "tracking_list_view.hpp"
#include "animation_field_surface.hpp"
#include "tracking_list_model.hpp"
#include "ui_theme_colors.hpp"
#include <QtGui/QMouseEvent>
#include <QtGui/QPainter>
#include <QtWidgets/QStyledItemDelegate>
#include <QtGui/QContextMenuEvent>
#include <QtGui/QFocusEvent>
#include <QtGui/QKeyEvent>
#include <QtWidgets/QApplication>
#include <QtWidgets/QHeaderView>
namespace vecto::ui::windows {
namespace {
// Enabled cells: the default checkbox plus the shared animation field feedback, and Alt-click keying.
class EnabledDelegate final : public QStyledItemDelegate {
 public:
  explicit EnabledDelegate(TrackingListView& view) : QStyledItemDelegate(&view), view_(view) {}
  void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override {
    QStyledItemDelegate::paint(painter, option, index);
    const auto state = static_cast<TrackingListModel::KeyState>(index.data(TrackingListModel::kKeyStateRole).toInt());
    if (state == TrackingListModel::KeyState::none) return;
    painter->save();
    const auto box = option.rect.adjusted(2, 2, -2, -2);
    if (state == TrackingListModel::KeyState::current) painter->fillRect(box, animation_key_fill());
    QPen pen(animation_key_color(state == TrackingListModel::KeyState::disabled ? 120 : 225), 1.5);
    if (state == TrackingListModel::KeyState::disabled) pen.setStyle(Qt::DashLine);
    painter->setPen(pen); painter->setBrush(Qt::NoBrush);
    const qreal radius = ui_corner_radius(3, option.widget);
    painter->drawRoundedRect(QRectF(box).adjusted(.5, .5, -.5, -.5), radius, radius);
    painter->restore();
  }
  bool editorEvent(QEvent* event, QAbstractItemModel* model, const QStyleOptionViewItem& option, const QModelIndex& index) override {
    if ((event->type() == QEvent::MouseButtonPress || event->type() == QEvent::MouseButtonRelease || event->type() == QEvent::MouseButtonDblClick) &&
        static_cast<QMouseEvent*>(event)->modifiers().testFlag(Qt::AltModifier) && static_cast<QMouseEvent*>(event)->button() == Qt::LeftButton) {
      if (event->type() == QEvent::MouseButtonRelease && view_.key_enabled) view_.key_enabled(index.row());
      return true;
    }
    return QStyledItemDelegate::editorEvent(event, model, option, index);
  }
 private:
  TrackingListView& view_;
};
} // namespace
// Installed on the application only while the list has keyboard focus. Installed last,
// it runs before the desktop key filter and the hotkey command surface, so the list's own
// keys (Delete, Space, Enter, F2, Escape) act on tracks, never on objects or playback.
class TrackingListView::KeyClaim final : public QObject {
 public:
  explicit KeyClaim(TrackingListView& view) : QObject(&view), view_(view) {}
  bool eventFilter(QObject*, QEvent* event) override {
    if (event->type() != QEvent::ShortcutOverride && event->type() != QEvent::KeyPress) return false;
    auto* key = static_cast<QKeyEvent*>(event);
    if (QApplication::focusWidget() != &view_ || view_.state() == QAbstractItemView::EditingState ||
        QApplication::activePopupWidget() || !list_key(*key)) return false;
    event->accept();
    if (event->type() == QEvent::KeyPress) view_.keyPressEvent(key);
    return true;
  }
 private:
  TrackingListView& view_;
};
TrackingListView::TrackingListView(QWidget* parent) : QTreeView(parent), claim_(new KeyClaim(*this)) {
  setRootIsDecorated(false); setItemsExpandable(false); setUniformRowHeights(true); setAllColumnsShowFocus(true);
  setSelectionMode(QAbstractItemView::ExtendedSelection); setSelectionBehavior(QAbstractItemView::SelectRows);
  setEditTriggers(QAbstractItemView::DoubleClicked | QAbstractItemView::EditKeyPressed);
  setSortingEnabled(true); header()->setSortIndicatorShown(true); header()->setSectionsMovable(false);
  setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel); setVerticalScrollMode(QAbstractItemView::ScrollPerItem);
  setFocusPolicy(Qt::StrongFocus);
  // Rows drag into the node graph (Track Sample) and onto track pickers.
  setDragEnabled(true); setDragDropMode(QAbstractItemView::DragOnly); setDefaultDropAction(Qt::CopyAction);
  setItemDelegateForColumn(TrackingListModel::enabled_column, new EnabledDelegate(*this));
}
TrackingListView::~TrackingListView() { claim(false); }
void TrackingListView::mousePressEvent(QMouseEvent* event) {
  // Rows drag only from the selection; elsewhere a press-drag extends the selection over rows.
  const auto index = indexAt(event->position().toPoint());
  setDragEnabled(event->button() == Qt::LeftButton && event->modifiers() == Qt::NoModifier && index.isValid() &&
                 selectionModel() && selectionModel()->isRowSelected(index.row(), index.parent()));
  QTreeView::mousePressEvent(event);
}
bool TrackingListView::list_key(const QKeyEvent& key) {
  if (key.modifiers() != Qt::NoModifier && key.modifiers() != Qt::KeypadModifier) return false;
  switch (key.key()) {
    case Qt::Key_Return: case Qt::Key_Enter: case Qt::Key_F2: case Qt::Key_Space: case Qt::Key_Delete:
    case Qt::Key_Backspace: case Qt::Key_Escape: case Qt::Key_G: return true;
    default: return false;
  }
}
void TrackingListView::claim(bool on) {
  if (on == claiming_) return;
  claiming_ = on;
  if (on) qApp->installEventFilter(claim_); else qApp->removeEventFilter(claim_);
}
void TrackingListView::focusInEvent(QFocusEvent* event) { claim(true); QTreeView::focusInEvent(event); }
void TrackingListView::focusOutEvent(QFocusEvent* event) { claim(false); QTreeView::focusOutEvent(event); }
void TrackingListView::keyPressEvent(QKeyEvent* event) {
  if (state() == QAbstractItemView::EditingState) return QTreeView::keyPressEvent(event);
  const auto run = [&](const std::function<void()>& action) { if (action) action(); event->accept(); };
  if (list_key(*event)) switch (event->key()) {
    case Qt::Key_Return: case Qt::Key_Enter: case Qt::Key_F2: return run(rename);
    case Qt::Key_Space: return run(toggle_enabled);
    case Qt::Key_Delete: case Qt::Key_Backspace: return run(erase);
    case Qt::Key_Escape: return run(clear_selection);
    case Qt::Key_G: return run(go_to_problem);
    default: break;
  }
  QTreeView::keyPressEvent(event);
}
void TrackingListView::contextMenuEvent(QContextMenuEvent* event) {
  // The keyboard menu key opens it at the current row.
  auto at = event->globalPos();
  if (event->reason() == QContextMenuEvent::Keyboard && currentIndex().isValid())
    at = viewport()->mapToGlobal(visualRect(currentIndex()).center());
  if (context_menu) context_menu(at);
  event->accept();
}
}
