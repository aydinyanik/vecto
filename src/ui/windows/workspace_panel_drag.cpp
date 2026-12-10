#include "workspace_panel_drag.hpp"

#include "workspace_docks.hpp"
#include "../tablet_input.hpp"

#include <QtCore/QDataStream>
#include <QtCore/QDebug>
#include <QtCore/QMimeData>
#include <QtCore/QTimer>
#include <QtGui/QDrag>
#include <QtGui/QGuiApplication>
#include <QtGui/QKeyEvent>
#include <QtGui/QMouseEvent>
#include <QtGui/QPointingDevice>
#include <QtGui/QRegion>
#include <QtGui/QTabletEvent>
#include <QtGui/QWindow>
#include <QtWidgets/QApplication>
#include <QtWidgets/QRubberBand>
#include <QtWidgets/QTabBar>

#include <algorithm>

namespace vecto::ui::windows {
namespace {

// Identifies a workspace panel carried by a platform drag (value: panel id).
constexpr auto kPanelMime = "application/x-vecto-workspace-panel";

QRect rect_in(const QWidget& widget, QWidget& ancestor) {
  return {widget.mapTo(&ancestor, QPoint()), widget.size()};
}

bool stylus(const QPointingDevice* device) {
  return device && (device->type() == QInputDevice::DeviceType::Stylus ||
                    device->type() == QInputDevice::DeviceType::Airbrush ||
                    device->type() == QInputDevice::DeviceType::Puck);
}

bool trace() {
  static const bool enabled = qEnvironmentVariableIsSet("VECTO_TABLET_CAPTURE_TRACE");
  return enabled;
}

template <typename T>
QByteArray serialize(const T& value) {
  QByteArray data;
  QDataStream stream(&data, QIODevice::WriteOnly);
  stream << value;
  return data;
}

// The drop preview is a popup, which Wayland compositors stack above other
// applications. The drag itself continues, and the next move shows it again.
bool preview_hidden_while_inactive() {
  return QGuiApplication::platformName().startsWith(QStringLiteral("wayland")) &&
         QGuiApplication::applicationState() != Qt::ApplicationActive;
}

}  // namespace

WorkspacePanelDrag::WorkspacePanelDrag(WorkspaceDocks& docks) : QObject(&docks), docks_(docks) {
  // The canvas presents through its own native surface above the main window,
  // so an in-window child preview would be hidden there. A transparent tooltip
  // window is a positioned, input-transparent popup on Wayland (and an
  // override-redirect window on X11) stacked above that surface.
  preview_window_ = new QWidget(&docks, Qt::ToolTip | Qt::FramelessWindowHint | Qt::WindowTransparentForInput |
                                            Qt::WindowDoesNotAcceptFocus);
  preview_window_->setObjectName(QStringLiteral("workspacePanelDropPreviewWindow"));
  preview_window_->setStyleSheet(QStringLiteral(
      "QWidget#workspacePanelDropPreviewWindow{background:transparent;}"));
  preview_window_->setAttribute(Qt::WA_TranslucentBackground);
  preview_window_->setAttribute(Qt::WA_ShowWithoutActivating);
  preview_window_->setAttribute(Qt::WA_TransparentForMouseEvents);
  preview_ = new QRubberBand(QRubberBand::Rectangle, preview_window_);
  preview_->setObjectName(QStringLiteral("workspacePanelDropPreview"));
  preview_->setAttribute(Qt::WA_TransparentForMouseEvents);
  preview_->show();
}

WorkspacePanelDrag::~WorkspacePanelDrag() = default;

void WorkspacePanelDrag::install(WorkspaceDocks& docks) {
  // VECTO_IN_WINDOW_PANEL_DRAG forces the Wayland path on X11 for nested-display checks.
  if (!QGuiApplication::platformName().startsWith(QStringLiteral("wayland")) &&
      !qEnvironmentVariableIsSet("VECTO_IN_WINDOW_PANEL_DRAG")) return;
  qApp->installEventFilter(new WorkspacePanelDrag(docks));
}

QDockWidget* WorkspacePanelDrag::titleDock(QObject* watched) const {
  auto* widget = qobject_cast<QWidget*>(watched);
  if (!widget) return nullptr;
  for (auto* dock : docks_.panels_)
    if (dock->titleBarWidget() == widget) return dock;
  return nullptr;
}

QDockWidget* WorkspacePanelDrag::tabDock(QObject* watched, const QPoint& local, QTabBar** bar) const {
  auto* tabs = qobject_cast<QTabBar*>(watched);
  if (!tabs || !docks_.dockTabBars().contains(tabs)) return nullptr;
  const int index = tabs->tabAt(local);
  if (index < 0) return nullptr;
  auto* dock = docks_.panelForTitle(tabs->tabText(index));
  if (!dock || std::ranges::find(docks_.panels_, dock) == docks_.panels_.end()) return nullptr;
  *bar = tabs;
  return dock;
}

bool WorkspacePanelDrag::eventFilter(QObject* watched, QEvent* event) {
  if (event->type() == QEvent::ApplicationStateChange && preview_hidden_while_inactive())
    preview_window_->hide();
  if (penCarryEvent(watched, event)) return true;
  if (windowDragEvent(watched, event)) return true;
  switch (event->type()) {
    case QEvent::MouseButtonPress: {
      auto* mouse = static_cast<QMouseEvent*>(event);
      // A press while a drag is still open means its release never arrived.
      if (active_) finish(false);
      pending_.clear();
      pending_bar_.clear();
      if (mouse->button() != Qt::LeftButton) return false;
      press_global_ = last_global_ = mouse->globalPosition().toPoint();
      if (auto* dock = titleDock(watched)) {
        pending_ = dock;
        from_title_ = true;
        press_in_window_ = static_cast<QWidget*>(watched)->mapTo(dock->window(), mouse->position().toPoint());
        // QDockWidget must never see the press: on Wayland its stale drag state
        // starts a platform drag on a later hover move without any button held.
        return true;
      }
      QTabBar* bar{};
      if (auto* dock = tabDock(watched, mouse->position().toPoint(), &bar)) {
        pending_ = dock;
        pending_bar_ = bar;
        from_title_ = false;
      }
      return false;  // Tab bars still select tabs on press.
    }
    case QEvent::MouseMove: {
      if (!pending_) return false;
      auto* mouse = static_cast<QMouseEvent*>(event);
      const QPoint global = mouse->globalPosition().toPoint();
      if (!(mouse->buttons() & Qt::LeftButton)) {
        // The release was consumed elsewhere (e.g. by the compositor).
        if (active_) finish(true);
        pending_.clear();
        return false;
      }
      if (!active_) {
        if (pending_->isFloating()) {
          if ((global - press_global_).manhattanLength() < QApplication::startDragDistance()) return true;
          QDockWidget* dock = pending_;
          pending_.clear();
          if (ui::TabletInput::tablet_buttons() == Qt::NoButton) {
            startWindowDrag(*dock);
            return true;
          }
          // KWin refuses pen-started platform drags: the pen carries the panel instead.
          startPenCarry(*dock, mouse->pointingDevice());
          return true;
        }
        bool leave = false;
        if (from_title_) {
          leave = (global - press_global_).manhattanLength() >= QApplication::startDragDistance();
        } else if (pending_bar_) {
          // Same threshold as QMainWindowTabBar: moving inside the bar reorders tabs.
          const int offset = 3 * (QApplication::startDragDistance() + 1);
          leave = !pending_bar_->rect().adjusted(-offset, -offset, offset, offset)
                       .contains(pending_bar_->mapFromGlobal(global));
        }
        if (!leave) return from_title_;
        active_ = true;
      }
      last_global_ = global;
      showPreview(targetAt(global));
      return true;
    }
    case QEvent::MouseButtonRelease: {
      if (!pending_) return false;
      if (static_cast<QMouseEvent*>(event)->button() != Qt::LeftButton) return active_;
      const bool title = from_title_;
      if (active_) finish(true);
      pending_.clear();
      pending_bar_.clear();
      // Title presses never reached Qt; tab bars need their release to settle.
      return title;
    }
    case QEvent::MouseButtonDblClick: {
      auto* dock = titleDock(watched);
      if (!dock) return false;
      if (dock->isFloating()) {
        QPointer<QDockWidget> guard(dock);
        QTimer::singleShot(0, &docks_, [guard] { if (guard) guard->setFloating(false); });
      }
      return true;
    }
    case QEvent::KeyPress:
      if (active_ && static_cast<QKeyEvent*>(event)->key() == Qt::Key_Escape) {
        finish(false);
        pending_.clear();
        return true;
      }
      return false;
    default:
      return false;
  }
}

WorkspacePanelDrag::Target WorkspacePanelDrag::targetAt(const QPoint& global) const {
  return targetAtLocal(docks_.mapFromGlobal(global));
}

WorkspacePanelDrag::Target WorkspacePanelDrag::targetAtLocal(const QPoint& pos) const {
  const QDockWidget* dragged = pending_ ? pending_.data() : window_drag_.data();
  const auto floating = [&] {
    const QSize size = dragged ? dragged->size() : QSize(320, 240);
    return Target{Drop::floating, {}, QRect(pos - QPoint(size.width() / 2, 12), size)};
  };
  // In the full-height layout the host is masked behind the bottom panel: that
  // strip is no dock target, and targets end above it.
  const QRegion mask = docks_.mask();
  const auto unmasked = [&](const QRect& rect) {
    return mask.isEmpty() ? rect : mask.intersected(rect).boundingRect();
  };
  if (!docks_.rect().contains(pos) || (!mask.isEmpty() && !mask.contains(pos))) return floating();
  for (auto* dock : docks_.panels_) {
    if (dock == dragged || dock->isFloating() || !dock->isVisible() || dock->window() != docks_.window() ||
        docks_.dockWidgetArea(dock) == Qt::NoDockWidgetArea) continue;
    const QRect r = unmasked(rect_in(*dock, docks_));
    if (!r.contains(pos)) continue;
    // Splitting a tabbed dock would add a tab (Qt 6.8.4), so tab groups only take tabs.
    if (docks_.tabifiedDockWidgets(dock).isEmpty()) {
      const int band = r.height() / 4;
      if (pos.y() < r.top() + band) return {Drop::above, dock, QRect(r.left(), r.top(), r.width(), r.height() / 2)};
      if (pos.y() > r.bottom() - band)
        return {Drop::below, dock, QRect(r.left(), r.top() + r.height() / 2, r.width(), r.height() - r.height() / 2)};
    }
    return {Drop::tab, dock, r};
  }
  const QRect viewport = rect_in(*docks_.centralWidget(), docks_);
  if (!viewport.contains(pos)) return {};
  const int width = std::min(320, viewport.width() / 3);
  // A left column ends above the bottom panel. A right column joins the
  // full-height right panels, unless the panel itself ends above the bottom panel.
  const QRect beside = unmasked(viewport);
  const bool above_bottom = dragged && dragged->property("workspaceAboveBottomPanel").toBool();
  const QRect right = above_bottom ? beside : viewport;
  if (pos.x() < viewport.left() + viewport.width() / 3)
    return {Drop::left_column, {}, QRect(viewport.left(), beside.top(), width, beside.height())};
  if (pos.x() > viewport.right() - viewport.width() / 3)
    return {Drop::right_column, {}, QRect(viewport.right() - width + 1, right.top(), width, right.height())};
  return floating();
}

void WorkspacePanelDrag::showPreview(const Target& target) {
  if (target.drop == Drop::none || preview_hidden_while_inactive()) {
    preview_window_->hide();
    return;
  }
  preview_->setGeometry(QRect(QPoint(), target.preview.size()));
  preview_window_->setGeometry(QRect(docks_.mapToGlobal(target.preview.topLeft()), target.preview.size()));
  if (!preview_window_->isVisible()) {
    if (!preview_window_->windowHandle()) preview_window_->winId();
    preview_window_->windowHandle()->setTransientParent(docks_.window()->windowHandle());
    preview_window_->show();
  }
  preview_window_->raise();
}

void WorkspacePanelDrag::finish(bool commit) {
  const QPointer<QDockWidget> dragged = pending_;
  const Target target = commit && active_ ? targetAt(last_global_) : Target{};
  active_ = false;
  preview_window_->hide();
  if (!dragged || target.drop == Drop::none) return;
  // The release is still being delivered to a tab bar this relayout may delete.
  QTimer::singleShot(0, &docks_, [this, dragged, target] {
    if (dragged) apply(dragged, target);
  });
}

void WorkspacePanelDrag::apply(QDockWidget* dragged, Target target) {
  if (target.drop == Drop::floating) {
    // Wayland places new toplevels itself; X11 honors the preview position.
    const QRect global(docks_.mapToGlobal(target.preview.topLeft()), target.preview.size());
    dragged->setFloating(true);
    dragged->setGeometry(global);
    dragged->show();
    dragged->raise();
    return;
  }
  if (target.drop != Drop::left_column && target.drop != Drop::right_column && !target.dock) return;
  // Plug a floating panel back into the layout before moving it, or the
  // tab/split calls below would leave it a separate window.
  if (dragged->isFloating()) dragged->setFloating(false);
  docks_.removeDockWidget(dragged);
  switch (target.drop) {
    case Drop::tab:
      docks_.tabifyDockWidget(target.dock, dragged);
      break;
    case Drop::below:
      docks_.splitDockWidget(target.dock, dragged, Qt::Vertical);
      break;
    case Drop::above:
      docks_.splitDockWidget(target.dock, dragged, Qt::Vertical);
      docks_.removeDockWidget(target.dock);
      docks_.splitDockWidget(dragged, target.dock, Qt::Vertical);
      target.dock->show();
      break;
    case Drop::left_column:
      // The left area's last column is the one beside the canvas.
      docks_.addDockWidget(Qt::LeftDockWidgetArea, dragged, Qt::Horizontal);
      docks_.resizeDocks({dragged}, {320}, Qt::Horizontal);
      break;
    case Drop::right_column:
      // The right area's first column is beside the canvas: the hidden rail target
      // reserves it, so a column split after it sits between canvas and right panels.
      // Appending would put the panel at the window's outer edge instead.
      if (docks_.dockWidgetArea(docks_.canvas_right_slot_) == Qt::RightDockWidgetArea) {
        docks_.splitDockWidget(docks_.canvas_right_slot_, dragged, Qt::Horizontal);
      } else {
        docks_.addDockWidget(Qt::RightDockWidgetArea, dragged, Qt::Horizontal);
      }
      docks_.resizeDocks({dragged}, {320}, Qt::Horizontal);
      break;
    case Drop::none:
    case Drop::floating:
      break;
  }
  dragged->show();
  dragged->raise();
}


void WorkspacePanelDrag::startWindowDrag(QDockWidget& dock) {
  const QPointer<QDockWidget> guard(&dock);
  auto* mime = new QMimeData;
  mime->setData(QString::fromLatin1(kPanelMime), dock.objectName().toUtf8());
  // QtWayland attaches this toplevel to the drag (xdg_toplevel_drag_v1), so the
  // floating window follows the pointer exactly as in Qt's own dock drags.
  if (auto* handle = dock.window()->windowHandle()) {
    mime->setData(QStringLiteral("application/x-qt-mainwindowdrag-window"),
                  serialize(reinterpret_cast<qintptr>(handle)));
    mime->setData(QStringLiteral("application/x-qt-mainwindowdrag-position"), serialize(press_in_window_));
  }
  auto* drag = new QDrag(&dock);  // Qt deletes the drag object.
  drag->setMimeData(mime);
  window_drag_ = &dock;
  window_drop_ = {};
  drag->exec(Qt::MoveAction);
  const Target drop = window_drop_;
  window_drag_.clear();
  window_drop_ = {};
  preview_window_->hide();
  if (!guard || drop.drop == Drop::none || drop.drop == Drop::floating) return;
  QTimer::singleShot(0, &docks_, [this, guard, drop] {
    if (guard) apply(guard, drop);
  });
}

bool WorkspacePanelDrag::windowDragEvent(QObject* watched, QEvent* event) {
  const auto type = event->type();
  if (type != QEvent::DragEnter && type != QEvent::DragMove && type != QEvent::DragLeave && type != QEvent::Drop)
    return false;
  // Platform drag events reach a QWindow before any widget: the main window, or
  // the native child window of the surface under the pointer (the canvas).
  if (!window_drag_) return false;
  auto* window = mainWindowSurface(watched);
  if (!window) return false;
  if (type == QEvent::DragLeave) {
    preview_window_->hide();
    return true;
  }
  auto* drop = static_cast<QDropEvent*>(event);
  if (!drop->mimeData() || !drop->mimeData()->hasFormat(QString::fromLatin1(kPanelMime))) return false;
  const Target target = targetAtLocal(docks_.mapFromGlobal(window->mapToGlobal(drop->position()).toPoint()));
  // Over the canvas middle or outside the panels the window simply stays floating.
  const bool docks = target.drop != Drop::none && target.drop != Drop::floating;
  if (docks || type == QEvent::DragEnter) {
    drop->setDropAction(Qt::MoveAction);
    drop->accept();
  } else {
    drop->ignore();
  }
  if (type == QEvent::Drop) {
    window_drop_ = docks ? target : Target{};
    preview_window_->hide();
  } else {
    showPreview(docks ? target : Target{});
  }
  return true;
}

QWindow* WorkspacePanelDrag::mainWindowSurface(QObject* watched) const {
  auto* window = qobject_cast<QWindow*>(watched);
  const QWindow* main = docks_.window()->windowHandle();
  for (const QWindow* ancestor = window; ancestor; ancestor = ancestor->parent())
    if (ancestor == main) return window;
  return nullptr;
}

void WorkspacePanelDrag::startPenCarry(QDockWidget& dock, const QPointingDevice* device) {
  // Release the pen's widget capture while the floating window still exists,
  // then unmap that window. Its implicit pen grab ends, and the compositor sends
  // the still-held pen to the surface under it (proximity in, then down).
  ui::TabletInput::end_capture();
  carry_ = &dock;
  carry_device_ = stylus(device) ? device : nullptr;
  carry_target_ = {};
  carry_contact_ = false;
  if (trace()) qInfo() << "[panel-drag] pen carry start" << dock.objectName() << device;
  dock.hide();
}

bool WorkspacePanelDrag::penCarryEvent(QObject* watched, QEvent* event) {
  if (!carry_) return false;
  switch (event->type()) {
    case QEvent::TabletPress:
    case QEvent::TabletMove:
    case QEvent::TabletRelease: {
      auto* tablet = static_cast<QTabletEvent*>(event);
      const auto* device = tablet->pointingDevice();
      if (!stylus(device) || (carry_device_ && device != carry_device_)) return false;
      auto* window = mainWindowSurface(watched);
      if (!window) return false;
      // A lift the compositor delivered elsewhere leaves Qt reporting the tip as
      // held with zero pressure; only pressure confirms contact on such tools.
      bool down = event->type() != QEvent::TabletRelease && tablet->buttons().testFlag(Qt::LeftButton);
      if (device->capabilities().testFlag(QInputDevice::Capability::Pressure) && tablet->pressure() <= 0)
        down = false;
      auto held = tablet->buttons();
      held.setFlag(Qt::LeftButton, down);
      ui::TabletInput::note_tablet_buttons(device, held);
      const QPoint pos = docks_.mapFromGlobal(window->mapToGlobal(tablet->position()).toPoint());
      const Target target = targetAtLocal(pos);
      const bool docks = target.drop != Drop::none && target.drop != Drop::floating;
      if (trace())
        qInfo() << "[panel-drag] pen carry" << event->type() << "down" << down << "pressure" << tablet->pressure()
                << "local" << pos << "drop" << int(target.drop);
      tablet->accept();
      if (down) {
        carry_contact_ = true;
      } else if (carry_contact_) {
        // The pen lifted after touching inside the main window: drop here.
        carry_target_ = docks ? target : Target{};
        endPenCarry(true);
        return true;
      }
      showPreview(docks ? target : Target{});
      return true;
    }
    case QEvent::MouseMove:
    case QEvent::MouseButtonPress:
    case QEvent::MouseButtonRelease:
    case QEvent::MouseButtonDblClick: {
      auto* mouse = static_cast<QMouseEvent*>(event);
      // Mouse events synthesized from the carrying pen must not click widgets.
      if (stylus(mouse->pointingDevice())) return true;
      // A real mouse press abandons the carry; parked-pointer replays are ignored.
      if (event->type() == QEvent::MouseButtonPress && !ui::TabletInput::parked_pointer(*mouse)) endPenCarry(false);
      return false;
    }
    case QEvent::KeyPress:
      if (static_cast<QKeyEvent*>(event)->key() != Qt::Key_Escape) return false;
      endPenCarry(false);
      return true;
    default:
      return false;
  }
}

void WorkspacePanelDrag::endPenCarry(bool commit) {
  const QPointer<QDockWidget> dock = carry_;
  const Target target = commit ? carry_target_ : Target{};
  carry_.clear();
  carry_device_.clear();
  carry_target_ = {};
  carry_contact_ = false;
  preview_window_->hide();
  if (trace()) qInfo() << "[panel-drag] pen carry end" << commit << "drop" << int(target.drop);
  if (!dock) return;
  QTimer::singleShot(0, &docks_, [this, dock, target] {
    if (!dock) return;
    // Without a dock target the panel reappears as a floating window.
    if (target.drop == Drop::none || target.drop == Drop::floating) {
      dock->show();
      return;
    }
    apply(dock, target);
  });
}

}  // namespace vecto::ui::windows
