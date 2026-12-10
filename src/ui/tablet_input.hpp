#pragma once

#include <QtCore/QEvent>
#include <QtCore/QHash>
#include <QtCore/QList>
#include <QtCore/QObject>
#include <QtCore/QPointF>
#include <QtCore/QPointer>

#include <optional>

class QSinglePointEvent;
class QPointingDevice;
class QTabletEvent;
class QWidget;
class QWindow;

namespace vecto::ui {

// Retains mouse-only widget gestures without taking over native drawing input.
class TabletInput final : public QObject {
 public:
  explicit TabletInput(QObject* parent = nullptr);
  ~TabletInput() override;

  static void install_for_wayland();
  // Windows: read pens through Wintab until a Windows Ink pen appears. A Wacom with
  // "Use Windows Ink" off reaches Qt's Windows Ink path as a mouse without pressure.
  static void install_for_windows();
  // True while Windows pens arrive through Wintab. The tablet driver then sends its own
  // mouse press for every pen contact, beside the tablet press: a widget that acts on
  // both would act twice.
  [[nodiscard]] static bool driver_sends_pen_mouse();
  static void enable_mouse_capture(QWidget& surface);
  // Keep the physical pen state intact while the compositor owns movement;
  // finish widget capture only when the pen actually releases.
  static void begin_system_move(QWidget& window);
  // Ends the current widget capture as if the pen had lifted (synthesized mouse
  // release), without sending Escape. For a captured surface that is about to
  // unmap under a held pen, so the compositor can hand the pen to another surface.
  static void end_capture();
  // Records the held buttons of a tablet tool whose events a caller consumed
  // before this filter saw them, keeping tablet_buttons() current.
  static void note_tablet_buttons(const QPointingDevice* device, Qt::MouseButtons buttons);
  [[nodiscard]] static Qt::MouseButtons buttons();
  // Buttons held on tablet tools only (pen tip and side buttons).
  [[nodiscard]] static Qt::MouseButtons tablet_buttons();
  // Global pointer position for code without an event at hand. Use it instead of
  // QCursor::pos(): on Wayland that follows only the mouse, never the pen.
  [[nodiscard]] static QPoint cursor_position();
  // True for a mouse or enter event replaying the pointer that the pen left parked:
  // on Wayland stylus side buttons, and widgets or surfaces appearing under it,
  // report that old position.
  [[nodiscard]] static bool parked_pointer(const QSinglePointEvent& event);

 protected:
  bool eventFilter(QObject* watched, QEvent* event) override;

 private:
  void note_pointer(const QEvent& event);
  void update_buttons(const QPointingDevice* device, Qt::MouseButtons buttons);
  void retain_popup_surface(QWindow& popup);
  void restore_popup_surfaces();
  void route(QTabletEvent& event, Qt::MouseButtons held_buttons, QPointF global);
  void cancel_capture(bool escape = true);

  // KWin has no implicit grab between the surfaces of one window: a held mouse
  // or pen is handed to whichever native layer (canvas, flyout, bar) it crosses,
  // and Qt then reports the button as released. These keep the gesture on the
  // widget that was pressed until the button or tip really lifts.
  bool continue_pointer_drag(QWindow& window, QEvent& event);
  bool continue_contact(QWindow& window, QTabletEvent& event, Qt::MouseButtons& held_buttons);
  void forward_contact(QEvent::Type type, const QTabletEvent* source, QPointF global,
                       Qt::MouseButtons buttons);
  void end_contact(const QTabletEvent* lift = nullptr);

  QHash<const QPointingDevice*, Qt::MouseButtons> tablet_buttons_;
  QPointer<QWidget> origin_;
  QPointer<QWindow> window_;
  QPointer<const QPointingDevice> device_;
  QPointer<const QPointingDevice> system_move_device_;
  Qt::MouseButtons captured_buttons_{};
  bool tip_proximity_reentered_{};
  bool system_move_{};
  QPointF last_global_;
  // Capture crossing onto a window Qt cannot place relative to the pressed one:
  // the root last routed from (compared only) and the shift keeping it continuous.
  const QWindow* routed_root_{};
  QPointF foreign_offset_;
  Qt::KeyboardModifiers last_modifiers_{};
  ulong last_timestamp_{};
  QList<QPointer<QWindow>> captured_popups_;
  std::optional<QPointF> pointer_;
  std::optional<QPointF> mouse_;

  // Mouse buttons held according to real press and release events.
  Qt::MouseButtons pointer_held_{};
  // A corrected event this filter is delivering itself; it passes unfiltered.
  const QEvent* forwarded_{};

  // Pen tip contact that began on a widget handling native tablet input.
  QPointer<QWindow> contact_window_;
  QPointer<const QPointingDevice> contact_device_;
  // The compositor moved the pen to another surface and dropped its tip state.
  bool contact_broken_{};
  bool contact_reentered_{};
  QPointF contact_global_;
  Qt::KeyboardModifiers contact_modifiers_{};
  ulong contact_timestamp_{};
};

}  // namespace vecto::ui
