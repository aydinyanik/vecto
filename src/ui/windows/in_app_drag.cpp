#include "in_app_drag.hpp"

#include "../tablet_input.hpp"

#include <QtCore/QEventLoop>
#include <QtGui/QDrag>
#include <QtGui/QGuiApplication>
#include <QtGui/QKeyEvent>
#include <QtGui/QMouseEvent>
#include <QtGui/QTabletEvent>
#include <QtGui/private/qdnd_p.h>
#include <QtGui/qpa/qplatformdrag.h>
#include <QtWidgets/QApplication>


namespace vecto::ui::windows {
namespace {
// QDragManager exposes no setter for its platform drag; an explicit instantiation
// may name the private member. This stays inside this Qt input adapter.
QPlatformDrag*& platform_drag(QDragManager& manager);
template <QPlatformDrag* QDragManager::*Member> struct PlatformDragAccess {
  friend QPlatformDrag*& platform_drag(QDragManager& manager) { return manager.*Member; }
};
template struct PlatformDragAccess<&QDragManager::m_platformDrag>;

// Every QDrag::exec reaches this. A held pen drags in-app; anything else keeps the
// platform drag, including drags arriving from other applications.
class PenDragRouter final : public QPlatformDrag {
 public:
  explicit PenDragRouter(QPlatformDrag& platform) : platform_(platform) {}
  Qt::DropAction drag(QDrag* drag) override {
    auto* source = qobject_cast<QWidget*>(drag->source());
    in_app_ = source && vecto::ui::TabletInput::tablet_buttons() != Qt::NoButton;
    if (!in_app_) return platform_.drag(drag);
    auto preferred = drag->defaultAction();
    if (preferred == Qt::IgnoreAction)
      preferred = platform_.defaultAction(drag->supportedActions(), QGuiApplication::keyboardModifiers());
    return InAppDrag::run(source, drag->mimeData(), drag->supportedActions(), preferred);
  }
  void cancelDrag() override { if (!in_app_) platform_.cancelDrag(); }
  Qt::DropAction defaultAction(Qt::DropActions actions, Qt::KeyboardModifiers modifiers) const override {
    return platform_.defaultAction(actions, modifiers);
  }
  // Read after drag() returns; an in-app drag leaves the QDrag to the drag manager.
  bool ownsDragObject() const override { return !in_app_ && platform_.ownsDragObject(); }

 private:
  QPlatformDrag& platform_;
  bool in_app_{};
};
}  // namespace

void InAppDrag::install_for_wayland() {
  if (!QGuiApplication::platformName().startsWith(QLatin1String("wayland"))) return;
  auto* manager = QDragManager::self();
  if (!manager) return;
  auto& platform = platform_drag(*manager);
  if (!platform || dynamic_cast<PenDragRouter*>(platform)) return;
  static PenDragRouter router(*platform);
  platform = &router;
}

InAppDrag::InAppDrag(QWidget* source, QMimeData* mime, Qt::DropActions actions, Qt::DropAction preferred)
    : source_(source), mime_(mime), actions_(actions), preferred_(preferred) {}

Qt::DropAction InAppDrag::run(QWidget* source, QMimeData* mime, Qt::DropActions actions, Qt::DropAction preferred) {
  InAppDrag drag(source, mime, actions, preferred);
  QEventLoop loop;
  drag.loop_ = &loop;
  qApp->installEventFilter(&drag);
  QApplication::setOverrideCursor(Qt::ClosedHandCursor);
  source->grabMouse();
  loop.exec();  // the filter ends it on release or Escape
  if (drag.source_) drag.source_->releaseMouse();
  QApplication::restoreOverrideCursor();
  qApp->removeEventFilter(&drag);
  return drag.result_;
}

void InAppDrag::leave() {
  if (target_) {
    QDragLeaveEvent left;
    QApplication::sendEvent(target_, &left);
  }
  target_ = nullptr;
  accepted_ = false;
  QDragManager::self()->setCurrentTarget(nullptr);
}

void InAppDrag::track(QWidget* receiver, QPointF position, Qt::MouseButtons buttons, Qt::KeyboardModifiers modifiers) {
  auto* window = receiver->window();
  const QPoint in_window = receiver->mapTo(window, position.toPoint());
  // The deepest widget under the pointer that accepts drops, as a platform drag finds it.
  QWidget* target = window->childAt(in_window);
  while (target && !target->acceptDrops()) target = target->parentWidget();
  if (!target && window->acceptDrops()) target = window;
  if (target != target_) {
    leave();
    target_ = target;
    QDragManager::self()->setCurrentTarget(target_);
    if (target_) {
      QDragEnterEvent enter(target_->mapFrom(window, in_window), actions_, mime_, buttons, modifiers);
      enter.setDropAction(preferred_);
      enter.setAccepted(false);
      QApplication::sendEvent(target_, &enter);
      accepted_ = enter.isAccepted();
    }
  }
  if (!target_) return;
  target_position_ = target_->mapFrom(window, in_window);
  QDragMoveEvent move(target_position_.toPoint(), actions_, mime_, buttons, modifiers);
  move.setDropAction(preferred_);
  move.setAccepted(accepted_);
  QApplication::sendEvent(target_, &move);
  accepted_ = move.isAccepted();
  QApplication::changeOverrideCursor(accepted_ ? Qt::DragCopyCursor : Qt::ClosedHandCursor);
}

void InAppDrag::finish(bool drop, Qt::MouseButtons buttons, Qt::KeyboardModifiers modifiers) {
  if (done_) return;
  done_ = true;
  if (drop && target_ && accepted_) {
    QDropEvent dropped(target_position_, actions_, mime_, buttons, modifiers);
    dropped.setDropAction(preferred_);
    dropped.setAccepted(false);
    QApplication::sendEvent(target_, &dropped);
    if (dropped.isAccepted()) result_ = dropped.dropAction();
    QDragManager::self()->setCurrentTarget(target_, true);
  } else {
    leave();
  }
  if (loop_) loop_->quit();
}

bool InAppDrag::eventFilter(QObject* watched, QEvent* event) {
  if (done_) return false;
  auto* receiver = qobject_cast<QWidget*>(watched);
  switch (event->type()) {
    case QEvent::MouseMove:
    case QEvent::MouseButtonRelease: {
      if (!receiver) return false;  // window-level delivery reaches the widgets next
      const auto* mouse = static_cast<QMouseEvent*>(event);
      track(receiver, mouse->position(), mouse->buttons(), mouse->modifiers());
      if (event->type() == QEvent::MouseButtonRelease) finish(true, mouse->buttons(), mouse->modifiers());
      return true;
    }
    case QEvent::TabletMove:
    case QEvent::TabletRelease: {
      if (!receiver) return false;  // window-level delivery reaches the widgets next
      auto* tablet = static_cast<QTabletEvent*>(event);
      tablet->accept();  // unaccepted tablet events are replayed as mouse events
      track(receiver, tablet->position(), tablet->buttons(), tablet->modifiers());
      if (event->type() == QEvent::TabletRelease) finish(true, tablet->buttons(), tablet->modifiers());
      return true;
    }
    case QEvent::MouseButtonPress:
    case QEvent::MouseButtonDblClick:
      return true;
    case QEvent::TabletPress:
      event->accept();
      return true;
    case QEvent::KeyPress:
      if (static_cast<QKeyEvent*>(event)->key() == Qt::Key_Escape) {
        finish(false, Qt::NoButton, Qt::NoModifier);
        return true;
      }
      return false;
    default:
      return false;
  }
}

}  // namespace vecto::ui::windows
