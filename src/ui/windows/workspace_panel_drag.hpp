#pragma once

#include <QtCore/QObject>
#include <QtCore/QPoint>
#include <QtCore/QPointer>
#include <QtCore/QRect>

class QDockWidget;
class QMouseEvent;
class QPointingDevice;
class QWindow;
class QRubberBand;
class QTabBar;

namespace vecto::ui::windows {

class WorkspaceDocks;

// Moves workspace panels inside the main window on Wayland.
//
// Qt 6.8.4 drags docks there through a platform drag (`QMainWindowLayout::
// performPlatformWidgetDrag`): the panel is unplugged into a floating toplevel
// on the first move, KWin refuses a pen-started `wl_data_device.start_drag`, the
// release is ignored while that drag is pending, and `grabMouse()` (unsupported
// for non-popups) still records the dock as Qt's mouse grabber, so the whole
// application stops taking clicks. This filter owns panel title/tab drags
// instead: a preview shows the drop (tab into a panel, split above/below it, or
// a new left/right column, or floating over the canvas middle/outside the window)
// and the drop uses QMainWindow's public dock API.
// The preview lives in a transparent popup surface so it also shows above the
// native canvas surface.
// A mouse drag on a floating panel title starts a platform drag with the panel
// window attached (`xdg_toplevel_drag_v1`, as Qt's own dock drag does): the
// window follows the pointer and the main window docks it on drop. KWin refuses
// pen-started platform drags (6.3), so a pen drag hides the floating window
// instead: the compositor then hands the held pen to the main window, where the
// pen carries the panel with the same preview and drops it on release (or on a
// tap if the pen arrives hovering). Double-clicking a floating title docks it
// again with either device.
class WorkspacePanelDrag final : public QObject {
 public:
  explicit WorkspacePanelDrag(WorkspaceDocks& docks);
  ~WorkspacePanelDrag() override;
  // Installs the application filter on Wayland only; other platforms keep Qt's drag.
  static void install(WorkspaceDocks& docks);

 protected:
  bool eventFilter(QObject* watched, QEvent* event) override;

 private:
  enum class Drop { none, tab, above, below, left_column, right_column, floating };
  struct Target {
    Drop drop{Drop::none};
    QPointer<QDockWidget> dock;
    QRect preview;
  };
  QDockWidget* titleDock(QObject* watched) const;
  QDockWidget* tabDock(QObject* watched, const QPoint& local, QTabBar** bar) const;
  [[nodiscard]] Target targetAt(const QPoint& global) const;
  [[nodiscard]] Target targetAtLocal(const QPoint& pos) const;
  void showPreview(const Target& target);
  void finish(bool commit);
  void apply(QDockWidget* dragged, Target target);
  void startWindowDrag(QDockWidget& dock);
  bool windowDragEvent(QObject* watched, QEvent* event);
  void startPenCarry(QDockWidget& dock, const QPointingDevice* device);
  bool penCarryEvent(QObject* watched, QEvent* event);
  void endPenCarry(bool commit);
  // `watched` if it is the main window's QWindow or one of its native children.
  QWindow* mainWindowSurface(QObject* watched) const;

  WorkspaceDocks& docks_;
  QWidget* preview_window_{};
  QRubberBand* preview_{};
  QPointer<QDockWidget> pending_;
  QPointer<QTabBar> pending_bar_;
  // The floating panel carried by a platform window drag, and its drop.
  QPointer<QDockWidget> window_drag_;
  Target window_drop_;
  // The hidden floating panel a pen carries inside the main window.
  QPointer<QDockWidget> carry_;
  QPointer<const QPointingDevice> carry_device_;
  Target carry_target_;
  bool carry_contact_{};
  QPoint press_global_;
  QPoint press_in_window_;
  QPoint last_global_;
  bool active_{};
  bool from_title_{};
};

}  // namespace vecto::ui::windows
