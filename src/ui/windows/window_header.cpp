#include "window_header.hpp"
#include "../system_cursor.hpp"
#include "../tablet_input.hpp"
#include "ui_theme_colors.hpp"

#include <QtGui/QContextMenuEvent>
#ifdef _WIN32
#include <QtGui/QScreen>
#endif
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QMenu>
#include <QtWidgets/QTabBar>

namespace vecto::ui::windows {

WindowControlButton::WindowControlButton(const QString& name, QWidget* parent)
  : QAbstractButton(parent) {
  setObjectName(QStringLiteral("window") + name);
  setAccessibleName(name);
  setToolTip(name);
  setAttribute(Qt::WA_Hover);
  setAttribute(Qt::WA_OpaquePaintEvent);
  setFocusPolicy(Qt::TabFocus);
}

void WindowControlButton::set_symbol(QStringView symbol) {
  symbol_ = symbol.toString();
  update();
}

void WindowControlButton::focusInEvent(QFocusEvent* event) {
  keyboard_focus_ = event->reason() == Qt::TabFocusReason ||
                    event->reason() == Qt::BacktabFocusReason ||
                    event->reason() == Qt::ShortcutFocusReason;
  QAbstractButton::focusInEvent(event);
}

void WindowControlButton::enterEvent(QEnterEvent* event) {
  QAbstractButton::enterEvent(event);
  update();
}

void WindowControlButton::leaveEvent(QEvent* event) {
  QAbstractButton::leaveEvent(event);
  update();
}

void WindowControlButton::paintEvent(QPaintEvent*) {
  QPainter painter(this);
  // Match the shared #header surface; no contrasting button background.
  // Opaque painting also covers newly exposed pixels during window resizing.
  painter.fillRect(rect(), neutral_theme_color(QColor("#1C1F23")));
  const QByteArray color = theme_color(QColor(underMouse() || isDown() || (hasFocus() && keyboard_focus_)
                              ? "#FFFFFF" : "#888888")).name().toLatin1();
  const QRect icon_rect((width() - 16) / 2, (height() - 16) / 2, 16, 16);
  painter.drawPixmap(icon_rect, ui_icon_pixmap(symbol_, QSize(16, 16), color,
                                              devicePixelRatioF()));
}

void WindowHeader::paintEvent(QPaintEvent*) {
  QPainter painter(this);
  painter.fillRect(rect(), workspace_gutter_color());
  painter.setRenderHint(QPainter::Antialiasing);
  painter.setPen(Qt::NoPen);
  painter.setBrush(neutral_theme_color(QColor("#1C1F23")));
  painter.drawRoundedRect(rect(), ui_corner_radius(4, this), ui_corner_radius(4, this));
}

void WindowHeader::resizeEvent(QResizeEvent* event) {
  QFrame::resizeEvent(event);
  position_controls();
}

void WindowHeader::position_controls() {
  if (!controls_visible_) return;
  int x = width() - (close_only_ ? 40 : controls_width);
  for (auto* button : {minimize_, maximize_, close_}) {
    if (close_only_ && button != close_) continue;
    button->setGeometry(x, (height() - 28) / 2, 36, 28);
    button->raise();
    x += 40;
  }
}

void WindowHeader::set_controls_visible(bool visible) {
  controls_visible_ = visible;
  minimize_->setVisible(visible && !close_only_);
  maximize_->setVisible(visible && !close_only_);
  close_->setVisible(visible);
  position_controls();
  resize_edges_.update();
}

void WindowHeader::add_drag_surface(QWidget* surface) {
  surface->setProperty("windowHeaderDragSurface", true);
  ui::TabletInput::enable_mouse_capture(*surface);
}

void WindowHeader::pin_as_title_bar(const QString& title) {
  pinned_ = true;
  follow_title_ = title.isEmpty();
  title_ = new QLabel(follow_title_ ? shell_->windowTitle() : title, this);
  title_->setObjectName(QStringLiteral("windowTitleLabel"));
  title_->setTextFormat(Qt::PlainText);
  // Matches the Render Settings title; the theme adapter translates the colors.
  title_->setStyleSheet(QStringLiteral("background:transparent;color:#BEBFC3;font-weight:600;"));
  auto* row = new QHBoxLayout(this);
  row->setContentsMargins(16, 0, (close_only_ ? 40 : controls_width) + 8, 0);
  row->addWidget(title_);
  row->addStretch();
  setFixedHeight(title_bar_height);
  setGeometry(0, 0, shell_->width(), title_bar_height);
  raise();
}

WindowHeader* install_title_bar(QWidget& window, const QString& title, bool close_only) {
  auto* header = new WindowHeader(&window, close_only);
  header->pin_as_title_bar(title);
  if (auto* layout = window.layout()) {
    auto margins = layout->contentsMargins();
    margins.setTop(margins.top() + WindowHeader::title_bar_height);
    layout->setContentsMargins(margins);
  }
  return header;
}

namespace {

bool needs_restore(const QWidget& shell) {
#ifdef _WIN32
  // Qt can report a monitor-sized frameless HWND as full screen.
  if (shell.isFullScreen()) return true;
#endif
  return shell.isMaximized();
}

#ifdef _WIN32
// A frameless window can be restored from settings already maximized. Qt
// remembers its normal geometry even when the header never saw a normal move.
QRect restore_bounds(const QWidget& shell, const QRect& remembered) {
  const auto* screen = shell.screen();
  const QRect work = screen ? screen->availableGeometry() : shell.geometry();
  const auto usable = [&work](const QRect& bounds) {
    // Allow for the reveal pixel reserved for an auto-hide taskbar and DPI rounding.
    return bounds.isValid() && bounds.intersects(work) &&
           !bounds.contains(work.adjusted(2, 2, -2, -2));
  };
  const QRect normal = shell.normalGeometry();
  if (usable(normal)) return normal;
  if (usable(remembered)) return remembered;

  QRect fallback(QPoint(), (work.size() * 0.8).expandedTo(shell.minimumSize()));
  fallback.moveCenter(work.center());
  return fallback;
}
#endif

}  // namespace

bool WindowHeader::eventFilter(QObject* watched, QEvent* event) {
  if (pinned_ && watched == shell_) {
    if (event->type() == QEvent::Resize) {
      setGeometry(0, 0, shell_->width(), height());
      raise();
    } else if (event->type() == QEvent::WindowTitleChange && follow_title_) {
      title_->setText(shell_->windowTitle());
    }
  }
  if (watched == shell_ && (event->type() == QEvent::Resize ||
      event->type() == QEvent::WindowStateChange || event->type() == QEvent::Show)) {
    resize_edges_.update();
    // Apply after shell layout has finished positioning/raising its children.
    QTimer::singleShot(0, this, [this] { resize_edges_.update(); });
  }
  if (watched == shell_ && (event->type() == QEvent::Resize || event->type() == QEvent::Move) &&
      !shell_->isMaximized() && !shell_->isFullScreen() && !shell_->isMinimized())
    restore_geometry_ = shell_->geometry();
  if (watched == shell_ && event->type() == QEvent::WindowStateChange)
    update_maximize();
  if ((drag_pending_ || resize_edges_active_) && event->type() == QEvent::MouseMove) {
    auto* mouse = static_cast<QMouseEvent*>(event);
    if (!mouse->buttons().testFlag(Qt::LeftButton)) {
      end_drag();
      return false;
    }
    const QPoint global = mouse->globalPosition().toPoint();
    if (resize_edges_active_) {
#if defined(__linux__) || defined(_WIN32)
      resize_updates_.offer(global);
#else
      resize_from_pointer(global);
#endif
      return true;
    }
    const auto delta = global - drag_start_;
    const bool below_threshold = drag_threshold_ >= 0
        ? QPoint::dotProduct(delta, delta) < drag_threshold_ * drag_threshold_
        : delta.manhattanLength() < QApplication::startDragDistance();
    if (!dragging_ && below_threshold) return true;
    double_click_pending_ = false;
    if (QGuiApplication::platformName().startsWith(QStringLiteral("wayland"))) {
      end_drag();
      ui::TabletInput::begin_system_move(*shell_);
      shell_->windowHandle()->startSystemMove();
      return true;
    }
    if (!dragging_) {
      dragging_ = true;
      if (needs_restore(*shell_)) {
        // Preserve the horizontal grab fraction across restore. All positions
        // here are Qt logical screen pixels, never X11/native pixel offsets.
        const double fraction = double(drag_offset_.x()) / shell_->width();
#ifdef _WIN32
        const QSize restored = restore_bounds(*shell_, restore_geometry_).size();
#else
        const QSize restored = restore_geometry_.isValid() ? restore_geometry_.size()
                                                           : shell_->size() * 0.8;
#endif
        restore_normal_window(*shell_);
        drag_offset_.setX(qRound(fraction * restored.width()));
        shell_->setGeometry(QRect(global - drag_offset_, restored));
        return true;
      }
    }
    shell_->move(global - drag_offset_);
    return true;
  }
  // A native move temporarily transfers focus to the window manager. That
  // deactivation is part of the handoff, not a cancelled mouse gesture.
  if (native_move_pending_ &&
      (event->type() == QEvent::MouseButtonPress ||
       event->type() == QEvent::MouseButtonDblClick ||
       (event->type() == QEvent::MouseButtonRelease &&
         static_cast<QMouseEvent*>(event)->button() == Qt::LeftButton))) {
#ifdef __linux__
    // Once the manager has applied a resize, it owns release and the final
    // configure request. Cancelling here can discard the last pointer sample.
    if (native_resize_ && event->type() == QEvent::MouseButtonRelease &&
        shell_->geometry() != resize_start_)
      native_move_pending_ = false;
#endif
    end_drag();
  }
  // The release reaches the QWindow before its widgets. Qt must see it there: swallowing
  // it leaves Qt believing the button is held, so hover and cursors stay frozen inside
  // the window until the next click.
  if ((drag_pending_ || resize_edges_active_) && watched->isWidgetType() &&
      event->type() == QEvent::MouseButtonRelease &&
      static_cast<QMouseEvent*>(event)->button() == Qt::LeftButton) {
    const bool maximize = double_click_pending_ && !dragging_;
#if defined(__linux__) || defined(_WIN32)
    if (resize_edges_active_)
      resize_updates_.flush(static_cast<QMouseEvent*>(event)->globalPosition());
#endif
    end_drag();
    if (maximize) toggle_maximized();
    return true;
  }
  if ((drag_pending_ || resize_edges_active_) && (event->type() == QEvent::ApplicationDeactivate ||
      (watched == grabber_ && event->type() == QEvent::UngrabMouse))) end_drag();
  auto* widget = qobject_cast<QWidget*>(watched);
  if (event->type() == QEvent::ContextMenu && widget && widget->window() == shell_) {
    // Right-clicking empty title-bar space opens the standard window menu.
    auto* context = static_cast<QContextMenuEvent*>(event);
    if (is_title_bar_space(widget, context->pos())) {
      show_window_menu(context->globalPos());
      return true;
    }
  }
  if (!widget || widget->window() != shell_ ||
      (event->type() != QEvent::MouseButtonPress &&
       event->type() != QEvent::MouseButtonDblClick))
    return QFrame::eventFilter(watched, event);
  auto* mouse = static_cast<QMouseEvent*>(event);
  if (mouse->button() != Qt::LeftButton || !shell_->windowHandle()) return false;
  const QPoint position = shell_->mapFromGlobal(mouse->globalPosition().toPoint());
  if (!shell_->isMaximized() && !shell_->isFullScreen()) {
    Qt::Edges edges = resize_edges_.edges_for(watched);
    if (position.x() < 5) edges |= Qt::LeftEdge;
    if (position.x() >= shell_->width() - 5) edges |= Qt::RightEdge;
    if (position.y() < 4) edges |= Qt::TopEdge;
    if (position.y() >= shell_->height() - 5) edges |= Qt::BottomEdge;
    if (edges) {
#ifdef __linux__
      // Let the X11 window manager coalesce resize requests and synchronize
      // them with the client, rather than racing manual ConfigureWindow echoes.
      resize_start_ = shell_->geometry();
      if (linux_platform::start_window_resize(*shell_, mouse->globalPosition().toPoint(), edges)) {
        native_move_pending_ = QGuiApplication::platformName() == QStringLiteral("xcb");
        native_resize_ = native_move_pending_;
        return true;
      }
#endif
      if (QGuiApplication::platformName().startsWith(QStringLiteral("wayland")))
        return shell_->windowHandle()->startSystemResize(edges);
      resize_edges_active_ = edges;
      drag_start_ = mouse->globalPosition().toPoint();
      resize_start_ = shell_->geometry();
#if defined(__linux__) || defined(_WIN32)
      resize_updates_.begin_gesture();
#endif
      // Grab with the pressed edge, not this header: Qt remembers the grabber as the
      // widget under the mouse and resets the resize cursor when the pointer leaves it.
      grabber_ = widget;
      widget->grabMouse(system_cursor(WindowResizeEdges::cursor_for(edges)));
      return true;
    }
  }
  if (!is_title_bar_space(widget, mouse->position().toPoint())) return false;
  // Qt reports the second press as DblClick even when it begins another drag.
  // Wait for a stationary release before maximizing; motion must still work.
  double_click_pending_ = event->type() == QEvent::MouseButtonDblClick &&
      !close_only_ && !qobject_cast<QAbstractButton*>(widget);
  // Let the window manager restore and move a maximized window as one gesture.
  // Manual geometry updates can race its asynchronous restore on X11.
  // Wayland requires compositor-owned movement even for normal windows, but it
  // starts once the press becomes a drag: the compositor owns the button from
  // then on, so starting on press would swallow a double-click.
  const bool wayland = QGuiApplication::platformName().startsWith(QStringLiteral("wayland"));
  if (shell_->isMaximized() && !wayland && !double_click_pending_) {
#ifdef __linux__
    const bool started = linux_platform::start_window_move(
        *shell_, mouse->globalPosition().toPoint());
    native_move_pending_ = started;
#elif defined(_WIN32)
    // Qt only emulates maximize for frameless windows here, so a system move
    // would drag the full-size window. The manual drag below restores it.
    const bool started = false;
#else
    const bool started = shell_->windowHandle()->startSystemMove();
#endif
    if (started) return true;
  }
  drag_start_ = mouse->globalPosition().toPoint();
  drag_offset_ = drag_start_ - shell_->frameGeometry().topLeft();
  drag_pending_ = true;
  // Wayland ignores grabs outside popups; the pressed widget keeps the moves.
  if (!wayland) {
    grabber_ = this;
    grabMouse();
  }
  return true;
}

bool WindowHeader::is_title_bar_space(QWidget* widget, QPoint position) const {
  if (widget == this) return true;
  const bool title = widget->parentWidget() == this && qobject_cast<QLabel*>(widget);
  const auto* tabs = widget->parentWidget() == this ? qobject_cast<QTabBar*>(widget) : nullptr;
  // The project strip fills the available title-bar width, including empty space.
  // Keep that space draggable while leaving actual tabs and their controls alone.
  const bool empty_tabs = tabs && tabs->tabAt(position) < 0;
  const bool embedded_space = isAncestorOf(widget) &&
      widget->property("windowHeaderDragSurface").toBool();
  return title || empty_tabs || embedded_space;
}

void WindowHeader::show_window_menu(QPoint global) {
  end_drag();
  QMenu menu(this);
  menu.setObjectName(QStringLiteral("windowSystemMenu"));
  const bool maximized = shell_->isMaximized() || shell_->isFullScreen();
  QAction* restore = nullptr;
  QAction* minimize = nullptr;
  QAction* maximize = nullptr;
  if (!close_only_) {
    restore = menu.addAction(QStringLiteral("Restore"));
    restore->setEnabled(maximized);
    minimize = menu.addAction(QStringLiteral("Minimize"));
    maximize = menu.addAction(QStringLiteral("Maximize"));
    maximize->setEnabled(!maximized);
    menu.addSeparator();
  }
  QAction* close = menu.addAction(QStringLiteral("Close"));
  close->setShortcut(QKeySequence(Qt::ALT | Qt::Key_F4));
  menu.setDefaultAction(close);
  QAction* chosen = menu.exec(global);
  if (!chosen) return;
  if (chosen == restore || chosen == maximize) toggle_maximized();
  else if (chosen == minimize) shell_->showMinimized();
  else if (chosen == close) shell_->close();
}

void WindowHeader::resize_from_pointer(QPoint global) {
  // Work only in logical screen pixels. Keep the opposite edge fixed and
  // derive every update from the original grab, not the last resize event.
  const QPoint delta = global - drag_start_;
  QRect bounds = resize_start_;
  if (resize_edges_active_.testFlag(Qt::LeftEdge)) {
    const int width = std::clamp(resize_start_.width() - delta.x(),
                                shell_->minimumWidth(), shell_->maximumWidth());
    bounds.setLeft(resize_start_.right() - width + 1);
  } else if (resize_edges_active_.testFlag(Qt::RightEdge)) {
    bounds.setWidth(std::clamp(resize_start_.width() + delta.x(),
                              shell_->minimumWidth(), shell_->maximumWidth()));
  }
  if (resize_edges_active_.testFlag(Qt::TopEdge)) {
    const int height = std::clamp(resize_start_.height() - delta.y(),
                                 shell_->minimumHeight(), shell_->maximumHeight());
    bounds.setTop(resize_start_.bottom() - height + 1);
  } else if (resize_edges_active_.testFlag(Qt::BottomEdge)) {
    bounds.setHeight(std::clamp(resize_start_.height() + delta.y(),
                               shell_->minimumHeight(), shell_->maximumHeight()));
  }
  shell_->setGeometry(bounds);
}

void WindowHeader::end_drag() {
#if defined(__linux__) || defined(_WIN32)
  resize_updates_.discard();
#endif
#ifdef __linux__
  native_resize_ = false;
  // A release can arrive before the window manager takes over the pointer.
  if (native_move_pending_) linux_platform::cancel_window_move(*shell_);
#endif
  native_move_pending_ = false;
  drag_pending_ = false;
  double_click_pending_ = false;
  dragging_ = false;
  resize_edges_active_ = {};
  if (grabber_ && QWidget::mouseGrabber() == grabber_) grabber_->releaseMouse();
  grabber_.clear();
}

void WindowHeader::toggle_maximized() {
  if (needs_restore(*shell_)) {
#ifdef _WIN32
    const QRect restored = restore_bounds(*shell_, restore_geometry_);
#else
    const QRect restored = restore_geometry_;
#endif
    restore_normal_window(*shell_);
    if (restored.isValid()) shell_->setGeometry(restored);
  } else {
    restore_geometry_ = shell_->geometry();
    shell_->showMaximized();
  }
}

void WindowHeader::update_maximize() {
  const bool maximized = needs_restore(*shell_);
  const QString name = maximized ? QStringLiteral("Restore") : QStringLiteral("Maximize");
  maximize_->setAccessibleName(name);
  maximize_->setToolTip(name);
  maximize_->set_symbol(maximized ? u"copy" : u"square");
}

}  // namespace vecto::ui::windows
