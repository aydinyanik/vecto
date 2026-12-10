#pragma once
// Drag-and-drop inside the application without the platform drag. KWin (Wayland)
// before Plasma 6.5 cannot drag with a tablet pen (KDE bug 488317): it ignores the
// drag request and Qt then waits for another press. While the pen is held, every
// QDrag::exec runs here instead: the pointer is tracked in-app and the widgets under
// it receive ordinary drag enter/move/leave/drop events. QDrag keeps its source,
// target and ownership semantics, so drag sources and drop targets need no changes.
#include <QtCore/QEventLoop>
#include <QtCore/QMimeData>
#include <QtCore/QObject>
#include <QtCore/QPointer>
#include <QtGui/QMouseEvent>
#include <QtWidgets/QWidget>

namespace vecto::ui::windows {

class InAppDrag final : public QObject {
 public:
  // Routes pen-held QDrag::exec calls through the in-app drag on Wayland.
  static void install_for_wayland();
  // Runs the drag until release or Escape; `mime` stays owned by the QDrag.
  static Qt::DropAction run(QWidget* source, QMimeData* mime, Qt::DropActions actions, Qt::DropAction preferred);

 private:
  InAppDrag(QWidget* source, QMimeData* mime, Qt::DropActions actions, Qt::DropAction preferred);
  bool eventFilter(QObject* watched, QEvent* event) override;
  void track(QWidget* receiver, QPointF position, Qt::MouseButtons buttons, Qt::KeyboardModifiers modifiers);
  void leave();
  void finish(bool drop, Qt::MouseButtons buttons, Qt::KeyboardModifiers modifiers);

  QPointer<QWidget> source_;
  QMimeData* mime_{};
  Qt::DropActions actions_;
  Qt::DropAction preferred_;
  QPointer<QWidget> target_;
  QPointF target_position_;
  bool accepted_{}, done_{};
  QEventLoop* loop_{};
  Qt::DropAction result_{Qt::IgnoreAction};
};

}  // namespace vecto::ui::windows
