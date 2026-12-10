#include "appearance_settings_popover.hpp"
#include "../system_cursor.hpp"
#include "idle_prebuilder.hpp"

namespace vecto::ui::windows {

AppearanceDragScrollArea::AppearanceDragScrollArea(QWidget* parent)
  : QScrollArea(parent) {
  qApp->installEventFilter(this);
  viewport()->setMouseTracking(true);
}

void AppearanceDragScrollArea::setDragSurface(QWidget* surface) {
  if (drag_surface_) drag_surface_->removeEventFilter(this);
  drag_surface_ = surface;
  if (drag_surface_) {
    drag_surface_->setMouseTracking(true);
    drag_surface_->installEventFilter(this);
  }
  viewport()->installEventFilter(this);
}

bool AppearanceDragScrollArea::eventFilter(QObject* watched, QEvent* event) {
  const bool empty_surface = watched == viewport() || watched == drag_surface_;
  if (!dragging_ && (event->type() == QEvent::Enter || event->type() == QEvent::MouseMove))
    setDragCursor(empty_surface, false);
  else if (!dragging_ && (event->type() == QEvent::Leave || event->type() == QEvent::Hide) &&
           empty_surface)
    setDragCursor(false, false);
  if (!empty_surface) return QScrollArea::eventFilter(watched, event);
  if (event->type() == QEvent::MouseButtonPress) {
    auto* mouse = static_cast<QMouseEvent*>(event);
    if (mouse->button() == Qt::LeftButton) {
      dragging_ = true;
      setDragCursor(true, true);
      press_y_ = mouse->globalPosition().y();
      initial_scroll_ = verticalScrollBar()->value();
      if (auto* widget = qobject_cast<QWidget*>(watched)) widget->grabMouse();
      return true;
    }
  } else if (event->type() == QEvent::MouseMove && dragging_) {
    const auto* mouse = static_cast<QMouseEvent*>(event);
    verticalScrollBar()->setValue(initial_scroll_ +
        static_cast<int>(std::lround(press_y_ - mouse->globalPosition().y())));
    return true;
  } else if (event->type() == QEvent::MouseButtonRelease && dragging_) {
    dragging_ = false;
    if (auto* widget = qobject_cast<QWidget*>(watched)) widget->releaseMouse();
    const auto* hovered = QApplication::widgetAt(mouseGlobalPosition(event));
    setDragCursor(hovered == viewport() || hovered == drag_surface_, false);
    return true;
  }
  return QScrollArea::eventFilter(watched, event);
}

QPoint AppearanceDragScrollArea::mouseGlobalPosition(QEvent* event) {
  return static_cast<QMouseEvent*>(event)->globalPosition().toPoint();
}

void AppearanceDragScrollArea::setDragCursor(bool visible, bool closed) {
  if (visible) {
    const auto shape = closed ? Qt::ClosedHandCursor : Qt::OpenHandCursor;
    if (drag_surface_) drag_surface_->setCursor(system_cursor(shape));
    viewport()->setCursor(system_cursor(shape));
    drag_cursor_visible_ = true;
  } else if (drag_cursor_visible_) {
    if (drag_surface_) drag_surface_->unsetCursor();
    viewport()->unsetCursor();
    drag_cursor_visible_ = false;
  }
}

AppearanceSettingsPopover::AppearanceSettingsPopover(core::EditorServices& editor, std::function<void()> changed,
                           std::function<void()> preview,
                           std::function<void(QString)> failed,
                           Slice005Controls::GradientSampleRequest gradient_sample,
                           QWidget* parent,
                           Slice005Controls::ObjectReferenceLookup object_reference_lookup,
                           const std::function<void(const QString&)>&)
  : QFrame(parent), editor_(editor), changed_(std::move(changed)), preview_(std::move(preview)),
    failed_(std::move(failed)), gradient_sample_(std::move(gradient_sample)),
    object_reference_lookup_(std::move(object_reference_lookup)) {
  setObjectName(QStringLiteral("AppearanceSettingsPopover"));
  setAccessibleName(QStringLiteral("Appearance settings"));
  setAttribute(Qt::WA_DeleteOnClose, false);
  // This child is created before the application window is shown. Mark it
  // explicitly hidden so showing the parent does not expose it at (0, 0).
  hide();
  // The canvas is native while the shell stays raster-only for fast resizing.
  // Give this overlay its own native layer so raise() can put it above the
  // canvas, without promoting its ancestors or the shell's other widgets.
  setAttribute(Qt::WA_DontCreateNativeAncestors);
  setAttribute(Qt::WA_NativeWindow);
  qApp->installEventFilter(this);
  setFixedWidth(360);
  setStyleSheet(QStringLiteral(
      "#AppearanceSettingsPopover{background:#20211E;border:1px solid #41433D;"
      "border-radius:10px;}"));
  auto* layout = new QVBoxLayout(this);
  layout->setContentsMargins(8, 8, 8, 8);
  scroll_ = new AppearanceDragScrollArea(this);
  scroll_->setObjectName(QStringLiteral("AppearanceSettingsScroll"));
  scroll_->setFrameShape(QFrame::NoFrame);
  scroll_->setWidgetResizable(true);
  scroll_->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
  scroll_->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
  scroll_->setStyleSheet(
      QStringLiteral("QScrollArea{background:transparent;border:0;}") +
      thin_appearance_scrollbar_theme());
  layout->addWidget(scroll_);
  IdlePrebuilder::shared().enqueue(this, [this] { (void)controls(); });
}

Slice005Controls& AppearanceSettingsPopover::controls() {
  if (controls_) return *controls_;
  // Built inside the viewport: setWidget() then skips a restyle of the whole tree.
  controls_ = new Slice005Controls(editor_, changed_, preview_, failed_, gradient_sample_,
                                   object_reference_lookup_, scroll_->viewport(), false);
  controls_->setMinimumWidth(310);
  scroll_->setWidget(controls_);
  scroll_->setDragSurface(controls_);
  if (inspect_requested_) set_inspect_requested(inspect_requested_);
  if (entry_selection_changed_) controls_->set_entry_selection_changed(entry_selection_changed_);
  return *controls_;
}

void AppearanceSettingsPopover::showBelow(QWidget& anchor, core::AppearanceEntryKind kind) {
  controls().refresh();
  controls_->select_kind(kind);
  fitToContent();
  if (!parentWidget()) return;
  const QPoint desired = parentWidget()->mapFromGlobal(
      anchor.mapToGlobal(QPoint(0, anchor.height() + 6)));
  const QRect available = parentWidget()->rect();
  const int x = std::clamp(desired.x(), available.left() + 8,
                           std::max(available.left() + 8, available.right() - width() - 8));
  const int y = std::clamp(desired.y(), available.top() + 8,
                           std::max(available.top() + 8, available.bottom() - height() - 8));
  move(x, y); show(); raise(); setFocus(Qt::OtherFocusReason);
}

void AppearanceSettingsPopover::refresh() {
  if (!isVisible()) return;
  controls_->refresh();
  fitToContent();
}

void AppearanceSettingsPopover::set_inspect_requested(std::function<void(core::Uuid)> callback) {
  inspect_requested_ = std::move(callback);
  if (!controls_) return;
  controls_->set_inspect_requested([this](core::Uuid style) {
    hide();
    inspect_requested_(style);
  }, false);
}

void AppearanceSettingsPopover::set_entry_selection_changed(Slice005Controls::EntrySelectionChanged callback) {
  entry_selection_changed_ = std::move(callback);
  if (controls_) controls_->set_entry_selection_changed(entry_selection_changed_);
}

bool AppearanceSettingsPopover::eventFilter(QObject* watched, QEvent* event) {
  if (!isVisible()) return QFrame::eventFilter(watched, event);
  if (watched == controls_ && event->type() == QEvent::LayoutRequest && !refit_pending_) {
    refit_pending_ = true;
    QTimer::singleShot(0, this, [this] {
      refit_pending_ = false;
      if (isVisible()) fitToContent();
    });
  }
  if (event->type() == QEvent::MouseButtonPress) {
    if (auto* target = qobject_cast<QWidget*>(watched)) {
      bool owned = target == this || isAncestorOf(target);
      for (QObject* parent = target; !owned && parent; parent = parent->parent())
        owned = parent == this;
      const bool dropdown_popup = target->window() &&
          target->window()->windowType() == Qt::Popup;
      if (!owned && !dropdown_popup) hide();
    }
  }
  return QFrame::eventFilter(watched, event);
}

void AppearanceSettingsPopover::keyPressEvent(QKeyEvent* event) {
  if (event->key() == Qt::Key_Escape) { hide(); event->accept(); return; }
  QFrame::keyPressEvent(event);
}

void AppearanceSettingsPopover::fitToContent() {
  if (!controls_) return;
  if (controls_->layout()) controls_->layout()->activate();
  const int content_height = controls_->sizeHint().height();
  const auto margins = layout()->contentsMargins();
  const auto* screen = this->screen();
  const int available_width = parentWidget() ? parentWidget()->width() - 16
      : screen ? screen->availableGeometry().width() - 40 : 700;
  setFixedWidth(std::min(std::max(360, controls_->minimumSizeHint().width() +
      margins.left() + margins.right() + scroll_->verticalScrollBar()->sizeHint().width()),
      std::max(120, available_width)));
  const int available = parentWidget() ? parentWidget()->height() - 16
      : screen ? screen->availableGeometry().height() - 40 : 700;
  const int viewport_height = std::min(content_height,
      std::max(120, available - margins.top() - margins.bottom()));
  scroll_->setFixedHeight(viewport_height);
  if (layout()) layout()->activate();
  setFixedHeight(viewport_height + margins.top() + margins.bottom());
  if (isVisible() && parentWidget()) {
    const auto available = parentWidget()->rect();
    move(std::clamp(x(), 8, std::max(8, available.width() - width() - 8)),
         std::clamp(y(), 8, std::max(8, available.height() - height() - 8)));
  }
}

}  // namespace vecto::ui::windows
