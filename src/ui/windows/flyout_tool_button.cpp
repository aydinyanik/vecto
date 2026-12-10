#include "flyout_tool_button.hpp"
#include "../tablet_input.hpp"
#ifdef __linux__
#include "../linux/wayland_popup_serial.hpp"
#endif

#include <QtGui/QCursor>
#include <QtGui/QHelpEvent>
#include <QtGui/QScreen>
#include <QtWidgets/QApplication>
#include <QtWidgets/QMenu>
#include <QtWidgets/QStyle>
#include <QtWidgets/QToolTip>

#include <algorithm>

namespace vecto::ui::windows {

namespace {

// QToolTip::hideText() keeps the tip up for another 300 ms, long enough for the
// pointer to land on it on the way into the catalog; close it at once instead.
void close_tooltip_now() {
  for (auto* widget : QApplication::topLevelWidgets()) {
    if (widget->isVisible() && widget->inherits("QTipLabel")) widget->close();
  }
}

}  // namespace

FlyoutToolButton::FlyoutToolButton(QWidget* parent)
  : QToolButton(parent), hold_timer_(this), close_timer_(this), tooltip_timer_(this) {
  setStyleSheet(QStringLiteral(
      "QToolButton::menu-indicator{image:none;width:0px;height:0px;}"));
  hold_timer_.setSingleShot(true);
  hold_timer_.setInterval(140);
  connect(&hold_timer_, &QTimer::timeout, this, [this] { openCatalog(); });
  close_timer_.setSingleShot(true);
  close_timer_.setInterval(250);
  connect(&close_timer_, &QTimer::timeout, this, [this] {
    if (hover_popup_) hover_popup_->close();
  });
  tooltip_timer_.setSingleShot(true);
  connect(&tooltip_timer_, &QTimer::timeout, this, [this] {
    // The open catalog receives every pointer event, so Qt never wakes the
    // button's own tooltip; deliver it through the normal help event instead.
    QHelpEvent help(QEvent::ToolTip, mapFromGlobal(tooltip_position_), tooltip_position_);
    QApplication::sendEvent(this, &help);
  });
  // A held pen must stay on this surface while the catalog popup opens under it.
  vecto::ui::TabletInput::enable_mouse_capture(*this);
}

void FlyoutToolButton::setCatalogPopup(std::function<void()> popup) { popup_ = std::move(popup); }

void FlyoutToolButton::setActivationCallback(std::function<void(QAction*, Qt::KeyboardModifiers)> callback) {
  activated_ = std::move(callback);
}

void FlyoutToolButton::popupMenuBeside(QMenu* menu) {
  menu->ensurePolished();
  const auto size = menu->sizeHint();
  QPoint position = mapToGlobal(QPoint(width() + 5, 0));
  if (auto* screen = QApplication::screenAt(mapToGlobal(rect().center()))) {
    const auto available = screen->availableGeometry();
    position.setX(std::clamp(position.x(), available.left(),
        std::max(available.left(), available.right() - size.width() + 1)));
    position.setY(std::clamp(position.y(), available.top(),
        std::max(available.top(), available.bottom() - size.height() + 1)));
  }
  menu->popup(position);
  menu->setActiveAction(defaultAction());
}

void FlyoutToolButton::catalogClosed() {
  hold_timer_.stop();
  stopHoverTracking();
  catalog_open_ = false;
  press_active_ = false;
  hover_suppressed_ = containsGlobal(QCursor::pos());
  releaseMouse();
  setDown(false);
  update();
}

void FlyoutToolButton::keyPressEvent(QKeyEvent* event) {
  if (activated_ && (event->key() == Qt::Key_Space ||
      event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter)) {
    if (!event->isAutoRepeat()) activated_(defaultAction(), event->modifiers());
    event->accept();
    return;
  }
  if (popup_ && (event->key() == Qt::Key_Down || event->key() == Qt::Key_Right ||
                 event->key() == Qt::Key_Menu)) {
    openCatalog();
    event->accept();
    return;
  }
  if (event->key() == Qt::Key_Escape && press_active_ && !catalog_open_) {
    hold_timer_.stop();
    press_active_ = false;
    setDown(false);
    event->accept();
    return;
  }
  QToolButton::keyPressEvent(event);
}

void FlyoutToolButton::mousePressEvent(QMouseEvent* event) {
  if (event->button() != Qt::LeftButton || !popup_) {
    QToolButton::mousePressEvent(event);
    return;
  }
  catalog_open_ = false;
  press_active_ = true;
  setDown(true);
  event->accept();
  if (event->position().x() >= width() - menu_zone_width_) openCatalog();
  else hold_timer_.start();
}

void FlyoutToolButton::mouseReleaseEvent(QMouseEvent* event) {
  hold_timer_.stop();
  if (event->button() != Qt::LeftButton || !press_active_) {
    QToolButton::mouseReleaseEvent(event);
    return;
  }
  if (catalog_open_) {
    event->accept();
    return;
  }
  press_active_ = false;
  setDown(false);
  if (rect().contains(event->position().toPoint())) activateDefault(event->modifiers());
  event->accept();
}

void FlyoutToolButton::enterEvent(QEnterEvent* event) {
  QToolButton::enterEvent(event);
  openFromHover();
}

void FlyoutToolButton::leaveEvent(QEvent* event) {
  QToolButton::leaveEvent(event);
  hover_suppressed_ = false;
}

bool FlyoutToolButton::eventFilter(QObject* watched, QEvent* event) {
  if (!hover_popup_) return QToolButton::eventFilter(watched, event);
  switch (event->type()) {
    case QEvent::MouseMove: {
      const auto* mouse = static_cast<QMouseEvent*>(event);
      const QPoint global = mouse->globalPosition().toPoint();
      if (mouse->buttons() != Qt::NoButton) {
        close_timer_.stop();
        tooltip_timer_.stop();
        break;
      }
      if (auto* sibling = siblingFlyoutAt(global)) {
        // Moving straight onto another flyout swaps catalogs without the grace period.
        hover_popup_->close();
        QTimer::singleShot(0, sibling, [sibling] { sibling->openFromHover(); });
        break;
      }
      const bool over_button = containsGlobal(global);
      const bool over_popup = hover_popup_->rect().contains(hover_popup_->mapFromGlobal(global));
      if (over_button || over_popup) close_timer_.stop();
      else if (!close_timer_.isActive()) close_timer_.start();
      if (over_button) {
        tooltip_position_ = global;
        if (!tooltip_timer_.isActive() && !QToolTip::isVisible()) {
          tooltip_timer_.start(style()->styleHint(QStyle::SH_ToolTip_WakeUpDelay, nullptr, this));
        }
      } else {
        // The tooltip sits over the catalog; leaving the button must not land
        // the pointer on it.
        tooltip_timer_.stop();
        if (QToolTip::isVisible()) close_tooltip_now();
      }
      break;
    }
    case QEvent::MouseButtonPress: {
      const auto* mouse = static_cast<QMouseEvent*>(event);
      if (mouse->button() != Qt::LeftButton || !containsGlobal(mouse->globalPosition().toPoint())) break;
      // A click on the button itself still arms the remembered tool.
      const auto modifiers = mouse->modifiers();
      hover_popup_->close();
      activateDefault(modifiers);
      return true;
    }
    case QEvent::Leave: {
      // A pointer leaving the application sends no further moves. A closing
      // tooltip can also send a Leave while the pointer is still over the catalog.
      if (watched != hover_popup_ || close_timer_.isActive()) break;
      const QPoint global = QCursor::pos();
      const bool over_popup = hover_popup_->rect().contains(hover_popup_->mapFromGlobal(global));
      if (!containsGlobal(global) && !over_popup) close_timer_.start();
      break;
    }
    default:
      break;
  }
  return QToolButton::eventFilter(watched, event);
}

void paint_flyout_indicator(QPainter& painter, const QWidget& button) {
  painter.save();
  painter.setRenderHint(QPainter::Antialiasing, false);
  painter.setPen(Qt::NoPen);
  painter.setBrush(button.palette().color(QPalette::ButtonText));
  const int right = button.width() - 1;
  const int bottom = button.height() - 1;
  painter.drawPolygon(QPolygon{{right - 4, bottom},
                               {right, bottom},
                               {right, bottom - 4}});
  painter.restore();
}

void FlyoutToolButton::paintEvent(QPaintEvent* event) {
  QToolButton::paintEvent(event);
  QPainter painter(this);
  paint_flyout_indicator(painter, *this);
}

void FlyoutToolButton::openCatalog() {
  if (catalog_open_ || !popup_) return;
  hold_timer_.stop();
  catalog_open_ = true;
  popup_();
}

void FlyoutToolButton::openFromHover() {
  if (!popup_ || catalog_open_ || hover_suppressed_ || !isEnabled() || !isVisible()) return;
  // Never open under a drag, or over another popup the pointer already belongs to.
  if (vecto::ui::TabletInput::buttons() != Qt::NoButton || QApplication::activePopupWidget()) return;
#ifdef __linux__
  // Qt Wayland maps a popup as a floating window until it has a serial to anchor
  // its grab; before the first click, lend it the hover's own serial.
  if (!ensure_wayland_popup_serial(*this)) return;
#endif
  openCatalog();
  hover_popup_ = QApplication::activePopupWidget();
  if (!hover_popup_) return;
  qApp->installEventFilter(this);
  tooltip_position_ = QCursor::pos();
  tooltip_timer_.start(style()->styleHint(QStyle::SH_ToolTip_WakeUpDelay, nullptr, this));
}

void FlyoutToolButton::stopHoverTracking() {
  close_timer_.stop();
  tooltip_timer_.stop();
  if (!hover_popup_) return;
  hover_popup_ = nullptr;
  qApp->removeEventFilter(this);
}

void FlyoutToolButton::activateDefault(Qt::KeyboardModifiers modifiers) {
  if (activated_) activated_(defaultAction(), modifiers);
  else if (auto* action = defaultAction()) action->trigger();
  else click();
}

bool FlyoutToolButton::containsGlobal(QPoint global) const {
  return rect().contains(mapFromGlobal(global));
}

FlyoutToolButton* FlyoutToolButton::siblingFlyoutAt(QPoint global) const {
  if (!parentWidget()) return nullptr;
  for (auto* child : parentWidget()->findChildren<QToolButton*>(Qt::FindDirectChildrenOnly)) {
    auto* sibling = dynamic_cast<FlyoutToolButton*>(child);
    if (!sibling || sibling == this || !sibling->isVisible() || !sibling->isEnabled()) continue;
    if (sibling->containsGlobal(global)) return sibling;
  }
  return nullptr;
}

}  // namespace vecto::ui::windows
