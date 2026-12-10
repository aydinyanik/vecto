#include "tablet_input.hpp"

#ifdef __linux__
#include "linux/wayland_pointer_position.hpp"
#endif
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <QtCore/QAbstractNativeEventFilter>
#endif

#include <QtCore/QAbstractEventDispatcher>
#include <QtCore/QDebug>
#include <QtCore/QVariant>
#include <QtGui/QCursor>
#include <QtGui/QKeyEvent>
#include <QtGui/QMouseEvent>
#include <QtGui/QPlatformSurfaceEvent>
#include <QtGui/QPointingDevice>
#include <QtGui/QTabletEvent>
#include <QtGui/QWindow>
#include <QtGui/private/qguiapplication_p.h>
#include <QtGui/qpa/qwindowsysteminterface_p.h>
#include <QtWidgets/QAbstractSlider>
#include <QtWidgets/QAbstractSpinBox>
#include <QtWidgets/QApplication>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QMenu>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QToolButton>

#include <chrono>
#include <utility>

namespace vecto::ui {
namespace {
constexpr auto installed_property = "vectoTabletInputInstalled";
constexpr auto buttons_property = "vectoTabletButtons";
constexpr auto capture_property = "vectoTabletMouseCapture";
TabletInput* active_input{};

bool from_stylus(const QPointerEvent& event) {
  const auto* device = event.pointingDevice();
  return device && (device->type() == QInputDevice::DeviceType::Stylus ||
      device->type() == QInputDevice::DeviceType::Airbrush || device->type() == QInputDevice::DeviceType::Puck);
}

bool mouse_control(QWidget* widget) {
  for (; widget; widget = widget->parentWidget()) {
    // Disabled children do not own a mouse gesture. Keep looking for an
    // enabled capture surface, such as the unused part of an editor header.
    // Returning here lets Qt's fallback tablet synthesis bypass that surface.
    if (!widget->isEnabled()) continue;
    if (widget->property(capture_property).toBool() ||
        qobject_cast<QAbstractSpinBox*>(widget) || qobject_cast<QComboBox*>(widget) ||
        qobject_cast<QAbstractSlider*>(widget) || qobject_cast<QMenu*>(widget)) return true;
    if (const auto* button = qobject_cast<QToolButton*>(widget); button && button->menu()) return true;
    if (const auto* button = qobject_cast<QPushButton*>(widget); button && button->menu()) return true;
  }
  return false;
}

using MouseEvents = QList<QWindowSystemInterfacePrivate::WindowSystemEvent*>;

void mouse_event(MouseEvents& events, QWindow* window, const QPointingDevice* device,
                 ulong timestamp, QPointF global, Qt::MouseButtons buttons,
                 Qt::MouseButton button, QEvent::Type type, Qt::KeyboardModifiers modifiers) {
  if (!device) return;
  // Window-system dispatch also maintains mouseButtons(), implicit grabs,
  // double-clicks and context menus, unlike sending events straight to widgets.
  // This private event uses logical coordinates, including on fractional-DPI screens.
  auto* event = new QWindowSystemInterfacePrivate::MouseEvent(
      window, timestamp, window ? window->mapFromGlobal(global) : global, global,
      buttons, modifiers, button, type, Qt::MouseEventSynthesizedByApplication, false, device);
  event->flags |= QWindowSystemInterfacePrivate::WindowSystemEvent::Synthetic;
  events.append(event);
}

void enqueue_mouse_events(const MouseEvents& events) {
  // Deliver immediately after the current tablet event, before any later native
  // samples. A synchronous menu press can enter exec() before Qt has finished
  // updating tablet state; appending instead can reorder a later canvas stroke.
  for (auto it = events.crbegin(); it != events.crend(); ++it)
    QWindowSystemInterfacePrivate::windowSystemEventQueue.prepend(*it);
  if (auto* dispatcher = QAbstractEventDispatcher::instance()) dispatcher->wakeUp();
}

// The window whose position on screen Qt can relate `window` to. Child windows
// and popups are placed relative to it; a separate top-level window is not, since
// Wayland never tells a client where its windows are.
const QWindow* surface_root(const QWindow* window) {
  while (window) {
    if (const auto* parent = window->parent()) {
      window = parent;
      continue;
    }
    const bool popup = window->type() == Qt::Popup || window->type() == Qt::ToolTip;
    if (!popup || !window->transientParent()) break;
    window = window->transientParent();
  }
  return window;
}

std::optional<QPointF> real_pointer_position([[maybe_unused]] const QWindow& window) {
#ifdef __linux__
  return wayland_pointer_position(window);
#else
  return std::nullopt;
#endif
}
}  // namespace

TabletInput::TabletInput(QObject* parent) : QObject(parent) {
  qApp->setProperty(installed_property, true);
  qApp->installEventFilter(this);
  active_input = this;
}

TabletInput::~TabletInput() {
  if (active_input == this) active_input = nullptr;
  restore_popup_surfaces();
  if (qApp) {
    qApp->removeEventFilter(this);
    qApp->setProperty(installed_property, false);
    qApp->setProperty(buttons_property, 0);
  }
}

void TabletInput::install_for_wayland() {
  if (QGuiApplication::platformName().startsWith(QStringLiteral("wayland")) &&
      !qApp->property(installed_property).toBool()) new TabletInput(qApp);
}

#ifdef _WIN32
namespace {
// Set while pens are read through Wintab; see TabletInput::driver_sends_pen_mouse().
bool wintab_pens = false;

// Qt 6 reads Windows pens only through Windows Ink (WM_POINTER). Tablet drivers with
// Windows Ink turned off send mouse messages instead, so pressure is lost; their Wintab
// interface still carries it. Wintab stays on until a Windows Ink pen message shows the
// driver uses Windows Ink, then hands pens back so no stroke arrives through both.
class WindowsInkPenWatch final : public QAbstractNativeEventFilter {
 public:
  bool nativeEventFilter(const QByteArray& type, void* message, qintptr*) override {
    if (handed_over_ || type != "windows_generic_MSG") return false;
    const auto* msg = static_cast<const MSG*>(message);
    if (msg->message != WM_POINTERENTER && msg->message != WM_POINTERDOWN &&
        msg->message != WM_POINTERUPDATE) return false;
    POINTER_INPUT_TYPE kind{};
    if (!GetPointerType(GET_POINTERID_WPARAM(msg->wParam), &kind) || kind != PT_PEN) return false;
    handed_over_ = true;
    wintab_pens = false;
    if (auto* windows = qGuiApp->nativeInterface<QNativeInterface::Private::QWindowsApplication>())
      windows->setWinTabEnabled(false);
    // Windows Ink sends no mouse messages for the pen: Qt synthesizes them again.
    QWindowSystemInterfacePrivate::TabletEvent::setPlatformSynthesizesMouse(false);
    return false;
  }

 private:
  bool handed_over_{};
};

// A pen press outside an open popup only closes it (as on Linux). Through Wintab the
// press reaches the popup as a tablet event that leaves it open; the driver's own mouse
// click for the same contact follows. Left to Qt, that click closes the popup and is
// replayed to the widget below, which then paints, clicks or drags. Instead the filter
// closes the popups itself and drops that click, its moves and its release.
class PopupDismissPenFilter final : public QObject {
 public:
  bool eventFilter(QObject*, QEvent* event) override {
    switch (event->type()) {
      case QEvent::TabletPress: {
        auto* popup = QApplication::activePopupWidget();
        const auto global = static_cast<QTabletEvent*>(event)->globalPosition().toPoint();
        if (popup && !popup->rect().contains(popup->mapFromGlobal(global)))
          dismissal_ = Dismissal{global, std::chrono::steady_clock::now()};
        return false;
      }
      case QEvent::MouseButtonPress:
      case QEvent::MouseButtonDblClick: {
        if (swallowing_) return true;
        if (!dismissal_) return false;
        const auto dismissal = *std::exchange(dismissal_, std::nullopt);
        const auto* mouse = static_cast<QMouseEvent*>(event);
        const bool same_contact =
            std::chrono::steady_clock::now() - dismissal.at < std::chrono::milliseconds(500) &&
            (mouse->globalPosition().toPoint() - dismissal.global).manhattanLength() <= 8;
        if (!same_contact || mouse->source() != Qt::MouseEventNotSynthesized) return false;
        // The tablet press does not close popups; this click would, but Qt then replays
        // it to the widget below. Close them here and keep the click from going further.
        close_popups();
        swallowing_ = true;
        return true;
      }
      case QEvent::MouseMove:
        return swallowing_;
      case QEvent::MouseButtonRelease:
        if (!swallowing_) return false;
        if (static_cast<QMouseEvent*>(event)->buttons() == Qt::NoButton) swallowing_ = false;
        return true;
      default:
        return false;
    }
  }

 private:
  static void close_popups() {
    QWidget* previous = nullptr;
    while (auto* popup = QApplication::activePopupWidget()) {
      if (popup == previous) break;
      previous = popup;
      popup->close();
    }
  }

  struct Dismissal {
    QPoint global;
    std::chrono::steady_clock::time_point at;
  };
  std::optional<Dismissal> dismissal_;
  bool swallowing_{};
};
}  // namespace
#endif

void TabletInput::install_for_windows() {
#ifdef _WIN32
  auto* windows = qGuiApp ? qGuiApp->nativeInterface<QNativeInterface::Private::QWindowsApplication>() : nullptr;
  if (!windows || qApp->property("vectoWindowsPenWatch").toBool()) return;
  // Without a Wintab driver this fails and pens keep using Windows Ink alone.
  if (!windows->setWinTabEnabled(true)) return;
  wintab_pens = true;
  // The driver also sends ordinary mouse messages for the pen while Wintab is in use.
  // Qt's Windows backend assumes it does not, and would synthesize a second click from
  // every unhandled tablet event: menus then close at once and context menus fail.
  QWindowSystemInterfacePrivate::TabletEvent::setPlatformSynthesizesMouse(true);
  static WindowsInkPenWatch watch;
  qApp->installNativeEventFilter(&watch);
  auto* dismissal = new PopupDismissPenFilter;
  dismissal->setParent(qApp);
  qApp->installEventFilter(dismissal);
  qApp->setProperty("vectoWindowsPenWatch", true);
#endif
}

bool TabletInput::driver_sends_pen_mouse() {
#ifdef _WIN32
  return wintab_pens;
#else
  return false;
#endif
}

void TabletInput::enable_mouse_capture(QWidget& surface) {
  surface.setProperty(capture_property, true);
}

void TabletInput::end_capture() {
  if (active_input) active_input->cancel_capture(false);
}

void TabletInput::note_tablet_buttons(const QPointingDevice* device, Qt::MouseButtons buttons) {
  if (active_input) active_input->update_buttons(device, buttons);
}

Qt::MouseButtons TabletInput::buttons() {
  return QApplication::mouseButtons() | tablet_buttons();
}

Qt::MouseButtons TabletInput::tablet_buttons() {
  return Qt::MouseButtons::fromInt(qApp->property(buttons_property).toInt());
}

QPoint TabletInput::cursor_position() {
  if (active_input && active_input->pointer_) return active_input->pointer_->toPoint();
  return QCursor::pos();
}

bool TabletInput::parked_pointer(const QSinglePointEvent& event) {
  return active_input && active_input->pointer_ && !from_stylus(event) &&
      (event.globalPosition() - *active_input->pointer_).manhattanLength() > 2.0;
}

void TabletInput::note_pointer(const QEvent& event) {
  switch (event.type()) {
    case QEvent::TabletPress: case QEvent::TabletMove: case QEvent::TabletRelease:
      pointer_ = static_cast<const QTabletEvent&>(event).globalPosition(); return;
    case QEvent::MouseMove: case QEvent::MouseButtonPress: case QEvent::MouseButtonRelease:
    case QEvent::MouseButtonDblClick: break;
    default: return;
  }
  const auto& mouse = static_cast<const QMouseEvent&>(event);
  const auto global = mouse.globalPosition();
  if (from_stylus(mouse)) { pointer_ = global; return; }
  // The pen leaves the mouse pointer parked. A surface appearing under it or a
  // stylus side button replays that parked position; only real motion counts.
  const bool moved = !mouse_ || (global - *mouse_).manhattanLength() > 2.0;
  if (moved || !pointer_) {
    mouse_ = global;
    pointer_ = global;
  }
}

void TabletInput::update_buttons(const QPointingDevice* device, Qt::MouseButtons buttons) {
  if (buttons == Qt::NoButton) tablet_buttons_.remove(device);
  else tablet_buttons_.insert(device, buttons);
  Qt::MouseButtons held;
  for (const auto value : tablet_buttons_) held |= value;
  if (qApp->property(buttons_property).toInt() != held.toInt())
    qApp->setProperty(buttons_property, held.toInt());
}

bool TabletInput::eventFilter(QObject* watched, QEvent* event) {
  if (event == forwarded_) return false;
  auto* window = qobject_cast<QWindow*>(watched);
  static const bool trace = qEnvironmentVariableIsSet("VECTO_TABLET_CAPTURE_TRACE");
  const bool is_tablet_event = event->type() == QEvent::TabletPress || event->type() == QEvent::TabletMove ||
      event->type() == QEvent::TabletRelease;
  const bool is_mouse_event = event->type() == QEvent::MouseMove || event->type() == QEvent::MouseButtonPress ||
      event->type() == QEvent::MouseButtonRelease || event->type() == QEvent::MouseButtonDblClick;
  if (trace && window && (is_tablet_event || is_mouse_event) &&
      (device_ || event->type() == QEvent::TabletPress || event->type() == QEvent::TabletRelease)) {
    const auto& pointer = *static_cast<QSinglePointEvent*>(event);
    qInfo() << "[tablet-capture]" << event->type() << watched << "position" << pointer.globalPosition()
            << "buttons" << pointer.buttons() << "device" << pointer.pointingDevice()
            << "pressure" << (is_tablet_event ? static_cast<QTabletEvent*>(event)->pressure() : -1.0)
            << "capture" << window_.data() << origin_.data() << captured_buttons_
            << "popup" << QApplication::activePopupWidget() << "grab" << QWidget::mouseGrabber();
  } else if (trace && (event->type() == QEvent::TabletEnterProximity || event->type() == QEvent::TabletLeaveProximity ||
      (device_ && (event->type() == QEvent::UngrabMouse || event->type() == QEvent::WindowDeactivate ||
       event->type() == QEvent::ApplicationStateChange || event->type() == QEvent::FocusOut || event->type() == QEvent::Hide)))) {
    qInfo() << "[tablet-capture]" << event->type() << watched << "capture" << window_.data() << origin_.data()
            << captured_buttons_ << "popup" << QApplication::activePopupWidget() << "grab" << QWidget::mouseGrabber();
  }
  if (window && device_ && captured_buttons_ != Qt::NoButton &&
      (event->type() == QEvent::MouseMove || event->type() == QEvent::MouseButtonPress ||
       event->type() == QEvent::MouseButtonRelease || event->type() == QEvent::MouseButtonDblClick) &&
      static_cast<QMouseEvent*>(event)->pointingDevice() != device_) {
    // A popup/native-surface transition can replay the parked mouse with no
    // buttons. Only the captured pen may update or finish its widget gesture.
    event->accept();
    return true;
  }
  if (window && (is_mouse_event || event->type() == QEvent::Leave) &&
      continue_pointer_drag(*window, *event)) return true;
  if (window) note_pointer(*event);
  if (window && (event->type() == QEvent::Show ||
      (event->type() == QEvent::PlatformSurface &&
       static_cast<QPlatformSurfaceEvent*>(event)->surfaceEventType() ==
           QPlatformSurfaceEvent::SurfaceCreated))) retain_popup_surface(*window);
  if (event->type() == QEvent::ApplicationStateChange &&
      QGuiApplication::applicationState() != Qt::ApplicationActive) {
    cancel_capture();
    end_contact();
    pointer_held_ = Qt::NoButton;
    tablet_buttons_.clear();
    qApp->setProperty(buttons_property, 0);
  }
  if (event->type() == QEvent::TabletEnterProximity && contact_device_ &&
      static_cast<QTabletEvent*>(event)->pointingDevice() == contact_device_) contact_reentered_ = true;
  if (event->type() == QEvent::TabletEnterProximity && device_ &&
      static_cast<QTabletEvent*>(event)->pointingDevice() == device_ &&
      device_->capabilities().testFlag(QInputDevice::Capability::Pressure) &&
      captured_buttons_.testFlag(Qt::LeftButton)) tip_proximity_reentered_ = true;
  if (event->type() != QEvent::TabletPress && event->type() != QEvent::TabletMove &&
      event->type() != QEvent::TabletRelease) return false;
  // Intercept before QWidgetWindow pins its tablet target. Forwarding only at
  // QWidget level lets native popup/canvas windows synthesize stray presses.
  if (!window) return false;
  auto& tablet = *static_cast<QTabletEvent*>(event);
  auto held_buttons = tablet.buttons();
  // KWin consumes up during xdg_toplevel.move. Qt's Wayland tool then retains
  // down through hover and the next contact. Keep normal capture at handoff,
  // but use pressure to recognize the lift and suppress that stale down bit
  // until the next contact. Clearing capture at handoff instead restarts moves.
  const bool native_hover = system_move_device_ == tablet.pointingDevice() && tablet.pressure() == 0;
  if (native_hover) held_buttons.setFlag(Qt::LeftButton, false);
  else if (system_move_device_ == tablet.pointingDevice() && !system_move_)
    system_move_device_.clear();
  if (device_ == tablet.pointingDevice() && tip_proximity_reentered_) {
    // Crossing a Wayland popup can restart proximity and lose the tip-down bit.
    // Only recover an already captured tip, and only while pressure confirms
    // contact. A real lift (zero pressure), or restored native button state,
    // ends this recovery; ordinary releases remain authoritative.
    if (!held_buttons.testFlag(Qt::LeftButton) && tablet.pressure() > 0)
      held_buttons.setFlag(Qt::LeftButton);
    else tip_proximity_reentered_ = false;
  }
  // Native drawing contact (canvas strokes) is not captured, only kept alive.
  const bool contact_forwarded = !device_ && continue_contact(*window, tablet, held_buttons);
  const auto previous = tablet_buttons_.value(tablet.pointingDevice());
  update_buttons(tablet.pointingDevice(), held_buttons);
  if (contact_forwarded) {
    tablet.accept();
    return true;
  }
  if (!device_) {
    if (native_hover && held_buttons == Qt::NoButton) {
      auto& point = QGuiApplicationPrivate::tabletDevicePoint(tablet.pointingDevice()->uniqueId().numericId());
      point.state = Qt::NoButton;
      point.target = nullptr;
      tablet.accept();
      return true;
    }
    if (previous != Qt::NoButton || held_buttons == Qt::NoButton) return false;
    auto* root = QWidget::find(window->winId());
    auto* target = root ? root->childAt(tablet.position().toPoint()) : nullptr;
    if (!target) target = root;
    if (!target || !mouse_control(target)) {
      // Pressure tells a real lift from the tip state a surface change drops,
      // so only a pressure-sensitive tip can be followed across surfaces.
      if (held_buttons.testFlag(Qt::LeftButton) && !contact_window_ &&
          !QApplication::activePopupWidget() &&
          tablet.pointingDevice()->capabilities().testFlag(QInputDevice::Capability::Pressure)) {
        contact_window_ = window;
        contact_device_ = tablet.pointingDevice();
        contact_broken_ = false;
        contact_reentered_ = false;
        contact_global_ = tablet.globalPosition();
        contact_modifiers_ = tablet.modifiers();
        contact_timestamp_ = tablet.timestamp();
      }
      return false;
    }
    origin_ = target;
    window_ = window;
    device_ = tablet.pointingDevice();
    captured_buttons_ = Qt::NoButton;
    tip_proximity_reentered_ = false;
    system_move_ = false;
    routed_root_ = nullptr;
    foreign_offset_ = {};
  }
  if (device_ != tablet.pointingDevice()) return false;
  tablet.accept();
  // Wayland does not tell a client where its windows are, so a position reported
  // by a separate top-level window (the pen left Brush Settings for the main
  // window) is in unrelated coordinates. Carry the gesture on by its movement
  // there instead of letting a scrub jump; back on its own window it is exact.
  // Other platforms report exact global positions for every top-level window.
  static const bool wayland = QGuiApplication::platformName().startsWith(QStringLiteral("wayland"));
  const QWindow* root = surface_root(window);
  if (root != routed_root_) {
    const bool own = !wayland || !routed_root_ || root == surface_root(window_);
    foreign_offset_ = own ? QPointF() : last_global_ - tablet.globalPosition();
    routed_root_ = root;
  }
  route(tablet, held_buttons, tablet.globalPosition() + foreign_offset_);
  return true;
}

bool TabletInput::continue_pointer_drag(QWindow& window, QEvent& event) {
  if (event.type() == QEvent::Leave) {
    // A crossing between two of our surfaces queues Leave and Enter together.
    // A Leave on its own means the compositor took the drag (window move, drag
    // and drop) and will keep the release, so the button no longer counts as held.
    // Look in the queue: QWidgetWindow folds that Enter into this Leave.
    if (!QWindowSystemInterfacePrivate::peekWindowSystemEvent(QWindowSystemInterfacePrivate::Enter))
      pointer_held_ = Qt::NoButton;
    return false;
  }

  auto& mouse = static_cast<QMouseEvent&>(event);
  if (from_stylus(mouse) || !event.spontaneous()) return false;
  const auto type = event.type();
  const auto held_before = pointer_held_;
  if (type == QEvent::MouseButtonPress || type == QEvent::MouseButtonDblClick) {
    pointer_held_.setFlag(mouse.button());
  } else if (type == QEvent::MouseButtonRelease) {
    // Qt Wayland ends a drag and drop with a release that names no button.
    if (mouse.button() == Qt::NoButton) pointer_held_ = Qt::NoButton;
    else pointer_held_.setFlag(mouse.button(), false);
  }
  if (held_before == Qt::NoButton) return false;

  // Qt Wayland clears its button state when the pointer leaves a surface, and
  // replaces the position with (-1, -1) on the grabbing window while a widget
  // grab is active and the pointer is over another surface.
  const bool redirected = QWidget::mouseGrabber() && mouse.position().toPoint() == QPoint(-1, -1);
  if (mouse.buttons() == pointer_held_ && !redirected) return false;

  QPointF global = mouse.globalPosition();
  if (redirected) {
    const auto real = real_pointer_position(window);
    if (real) {
      global = *real;
    } else if (type == QEvent::MouseMove) {
      // No usable position: skip the sample instead of dragging to the corner.
      event.accept();
      return true;
    }
  }
  const QPointF local = window.mapFromGlobal(global);
  QMouseEvent corrected(type, local, local, global, mouse.button(), pointer_held_,
                        mouse.modifiers(), mouse.pointingDevice());
  corrected.setTimestamp(mouse.timestamp());
  mouse_ = global;
  pointer_ = global;
  forwarded_ = &corrected;
  QCoreApplication::sendEvent(&window, &corrected);
  forwarded_ = nullptr;
  event.accept();
  return true;
}

bool TabletInput::continue_contact(QWindow& window, QTabletEvent& event, Qt::MouseButtons& held_buttons) {
  if (contact_device_ != event.pointingDevice()) return false;
  if (!contact_window_) {
    contact_device_.clear();
    return false;
  }
  contact_modifiers_ = event.modifiers();
  contact_timestamp_ = event.timestamp();
  if (QApplication::activePopupWidget()) {
    // The press opened a menu or dropdown. Its surface appearing under the pen
    // reports the same false release, and Qt's popup handling relies on it: a
    // menu that sees the tip held, then moved and lifted off its items, closes.
    const bool stroke_underway = contact_broken_;
    if (stroke_underway) {
      end_contact(&event);
    } else {
      contact_window_.clear();
      contact_device_.clear();
    }
    return stroke_underway;
  }
  const bool tip = held_buttons.testFlag(Qt::LeftButton);
  if (tip && !contact_broken_ && &window == contact_window_) {
    contact_reentered_ = false;
    contact_global_ = event.globalPosition();
    return false;
  }
  if (tip) {
    // A new press: the pen lifted where no event could report it.
    end_contact(&event);
    update_buttons(event.pointingDevice(), Qt::NoButton);
    return false;
  }

  // Crossing to another surface restarts proximity and reports the tip as up
  // while the pen still presses. Pressure tells that apart from a real lift.
  const bool touching = event.pressure() > 0;
  if (!contact_broken_ && !(touching && contact_reentered_)) {
    const bool own_window = &window == contact_window_;
    if (own_window) {
      contact_window_.clear();
      contact_device_.clear();
    } else {
      end_contact(&event);
    }
    return !own_window;
  }
  contact_broken_ = true;
  const bool placed = surface_root(&window) == surface_root(contact_window_);
  if (!touching) {
    if (placed) contact_global_ = event.globalPosition();
    end_contact(&event);
    return true;
  }
  held_buttons.setFlag(Qt::LeftButton);
  // Over a separate top-level window the position is unknown: hold the stroke
  // where it is instead of drawing to that window's own coordinates.
  if (placed) {
    contact_global_ = event.globalPosition();
    forward_contact(QEvent::TabletMove, &event, contact_global_, held_buttons);
  }
  return true;
}

void TabletInput::end_contact(const QTabletEvent* lift) {
  if (!contact_device_) return;
  if (contact_window_) {
    auto buttons = lift ? lift->buttons() : Qt::MouseButtons{};
    buttons.setFlag(Qt::LeftButton, false);
    forward_contact(QEvent::TabletRelease, lift, contact_global_, buttons);
  }
  contact_window_.clear();
  contact_device_.clear();
  contact_broken_ = false;
  contact_reentered_ = false;
}

void TabletInput::forward_contact(QEvent::Type type, const QTabletEvent* source, QPointF global,
                                  Qt::MouseButtons buttons) {
  auto* target = contact_window_.data();
  const auto* device = contact_device_.data();
  if (!target || !device) return;
  const bool release = type == QEvent::TabletRelease;
  const auto button = release ? Qt::LeftButton : Qt::NoButton;
  const bool sampled = source && !release;
  QTabletEvent forwarded(type, device, target->mapFromGlobal(global), global,
                         sampled ? source->pressure() : 0.0,
                         sampled ? static_cast<float>(source->xTilt()) : 0.0f,
                         sampled ? static_cast<float>(source->yTilt()) : 0.0f,
                         sampled ? static_cast<float>(source->tangentialPressure()) : 0.0f,
                         sampled ? source->rotation() : 0.0,
                         sampled ? static_cast<float>(source->z()) : 0.0f,
                         contact_modifiers_, button, buttons);
  forwarded.setTimestamp(contact_timestamp_);
  forwarded.setAccepted(false);
  pointer_ = global;
  forwarded_ = &forwarded;
  QCoreApplication::sendEvent(target, &forwarded);
  forwarded_ = nullptr;
  if (forwarded.isAccepted() || !qApp->testAttribute(Qt::AA_SynthesizeMouseForUnhandledTabletEvents)) return;
  // Qt synthesizes a mouse event from an unhandled tablet event; paint strokes
  // are driven by it. Do the same for the event delivered here.
  MouseEvents events;
  mouse_event(events, target, device, contact_timestamp_, global, buttons, button,
              release ? QEvent::MouseButtonRelease : QEvent::MouseMove, contact_modifiers_);
  enqueue_mouse_events(events);
}

void TabletInput::retain_popup_surface(QWindow& popup) {
  if (!device_ || &popup == window_ || popup.type() != Qt::Popup ||
      !QGuiApplication::platformName().startsWith(QStringLiteral("wayland")) ||
      popup.flags().testFlag(Qt::WindowTransparentForInput)) return;
  // Only a held tip drags through a popup (press a dropdown, release on an option).
  // A barrel/right press opens a context menu: an input-transparent menu is closed by
  // KWin at once (KWIN_WAYLAND_EMULATE_TABLET turns the mouse into this pen path).
  if (!captured_buttons_.testFlag(Qt::LeftButton)) return;
  // Keep the held pen on its original Wayland surface. Entering a newly opened
  // popup can restart tablet proximity with no held buttons and synthesize a
  // premature release. route() still delivers the gesture to the popup widgets.
  captured_popups_.append(&popup);
  popup.setFlag(Qt::WindowTransparentForInput);
}

void TabletInput::restore_popup_surfaces() {
  const auto popups = std::exchange(captured_popups_, {});
  for (const auto& popup : popups)
    if (popup) popup->setFlag(Qt::WindowTransparentForInput, false);
}

void TabletInput::route(QTabletEvent& event, Qt::MouseButtons held_buttons, QPointF global) {
  auto previous = captured_buttons_;
  captured_buttons_ = held_buttons;
  last_global_ = global;
  last_modifiers_ = event.modifiers();
  last_timestamp_ = event.timestamp();

  // Qt 6.8 returns before updating tablet state when a popup accepts an event.
  // Keep it current: otherwise motion becomes another TabletPress, or a later
  // canvas stroke loses its initial press. This stays in the Qt input adapter.
  auto& point = QGuiApplicationPrivate::tabletDevicePoint(event.pointingDevice()->uniqueId().numericId());
  point.state = held_buttons;
  point.target = held_buttons == Qt::NoButton ? nullptr : window_.data();

  // Keep contact captured while the compositor moves the window. eventFilter
  // normalizes the stale tip bit on hover after a compositor-consumed release.
  if (system_move_ && held_buttons != Qt::NoButton) return;

  MouseEvents events;
  const auto dispatch = [&](Qt::MouseButtons buttons, Qt::MouseButton button, QEvent::Type type) {
    auto* popup = QApplication::activePopupWidget();
    auto* target = popup && popup->windowHandle() ? popup->windowHandle() : window_.data();
    mouse_event(events, target, event.pointingDevice(), event.timestamp(), global,
                buttons, button, type, event.modifiers());
  };
  const auto changed = previous ^ held_buttons;
  if (changed == Qt::NoButton) dispatch(previous, Qt::NoButton, QEvent::MouseMove);
  else for (int bit = Qt::LeftButton; bit <= int(Qt::MaxMouseButton); bit <<= 1) {
    const auto button = static_cast<Qt::MouseButton>(bit);
    if (!changed.testFlag(button)) continue;
    const bool pressed = held_buttons.testFlag(button);
    previous.setFlag(button, pressed);
    dispatch(previous, button, pressed ? QEvent::MouseButtonPress : QEvent::MouseButtonRelease);
  }
  enqueue_mouse_events(events);
  if (held_buttons == Qt::NoButton) {
    origin_.clear();
    window_.clear();
    device_.clear();
    tip_proximity_reentered_ = false;
    system_move_ = false;
    restore_popup_surfaces();
  }
}

void TabletInput::begin_system_move(QWidget& window) {
  if (!active_input || !active_input->origin_ || active_input->origin_->window() != &window) return;
  active_input->system_move_ = true;
  if (active_input->device_->capabilities().testFlag(QInputDevice::Capability::Pressure))
    active_input->system_move_device_ = active_input->device_;
}

void TabletInput::cancel_capture(bool escape) {
  system_move_device_.clear();
  if (!device_) return;
  const auto origin = origin_;
  const auto window = window_;
  const auto device = device_;
  const auto buttons = captured_buttons_;
  auto& point = QGuiApplicationPrivate::tabletDevicePoint(device->uniqueId().numericId());
  point.state = Qt::NoButton;
  point.target = nullptr;
  origin_.clear(); window_.clear(); device_.clear();
  captured_buttons_ = Qt::NoButton;
  tip_proximity_reentered_ = false;
  system_move_ = false;
  restore_popup_surfaces();
  auto* target = QApplication::activePopupWidget();
  if (!target) target = origin.data();
  if (escape && target) {
    QKeyEvent escape(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
    QApplication::sendEvent(target, &escape);
  }
  auto remaining = buttons;
  MouseEvents events;
  for (int bit = Qt::LeftButton; bit <= int(Qt::MaxMouseButton); bit <<= 1) {
    const auto button = static_cast<Qt::MouseButton>(bit);
    if (!remaining.testFlag(button)) continue;
    remaining.setFlag(button, false);
    mouse_event(events, window, device, last_timestamp_, last_global_, remaining, button,
                QEvent::MouseButtonRelease, last_modifiers_);
  }
  enqueue_mouse_events(events);
}

}  // namespace vecto::ui
