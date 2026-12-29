#pragma once

#include "ui_icons.hpp"
#include "maximized_work_area.hpp"
#include "window_resize_edges.hpp"
#if defined(__linux__) || defined(_WIN32)
#include "latest_pointer_frame_coalescer.hpp"
#endif
#ifdef __linux__
#include "../linux/window_background.hpp"
#include "../linux/window_move.hpp"
#endif

#include <QtCore/QPointer>
#include <QtGui/QMouseEvent>
#include <QtGui/QCursor>
#include <QtGui/QWindow>
#include <QtWidgets/QApplication>
#include <QtWidgets/QFrame>
#include <QtWidgets/QLabel>
#include <QtWidgets/QAbstractButton>

namespace vecto::ui::windows {

class WindowControlButton final : public QAbstractButton {
 public:
  explicit WindowControlButton(const QString& name, QWidget* parent);

  void set_symbol(QStringView symbol);

 protected:
  void focusInEvent(QFocusEvent* event) override;

  void enterEvent(QEnterEvent* event) override;

  void leaveEvent(QEvent* event) override;

  void paintEvent(QPaintEvent*) override;

 private:
  QString symbol_;
  bool keyboard_focus_{};
};

// Window operations stay in the Qt shell, independent of document commands.
class WindowHeader final : public QFrame {
 public:
  static constexpr int controls_width = 120;
  static constexpr int title_bar_height = 44;

  explicit WindowHeader(QWidget* shell, bool close_only = false)
      : QFrame(shell), shell_(shell), resize_edges_(shell), close_only_(close_only)
#if defined(__linux__) || defined(_WIN32)
        , resize_updates_(this, [this](QPointF point) { resize_from_pointer(point.toPoint()); })
#endif
  {
    shell_->setWindowFlag(Qt::FramelessWindowHint);
    keep_maximized_clear_of_auto_hide_taskbar(*shell_);
#ifdef __linux__
    vecto::ui::linux_platform::install_window_background(*shell_);
#endif
    setAttribute(Qt::WA_OpaquePaintEvent);
    minimize_ = new WindowControlButton(QStringLiteral("Minimize"), this);
    minimize_->set_symbol(u"minus");
    maximize_ = new WindowControlButton(QStringLiteral("Maximize"), this);
    close_ = new WindowControlButton(QStringLiteral("Close"), this);
    close_->set_symbol(u"x");
    minimize_->setVisible(!close_only_);
    maximize_->setVisible(!close_only_);
    connect(minimize_, &QAbstractButton::clicked, shell_, &QWidget::showMinimized);
    connect(maximize_, &QAbstractButton::clicked, this, [this] { toggle_maximized(); });
    connect(close_, &QAbstractButton::clicked, shell_, &QWidget::close);
    update_maximize();
    qApp->installEventFilter(this);
    QTimer::singleShot(0, this, [this] { resize_edges_.update(); });
  }

 public:
  // Pins this header across the shell's top edge with a title label, following
  // the window title when `title` is empty.
  void pin_as_title_bar(const QString& title);
  // Embedded editor chrome shares window operations without another title row.
  void set_controls_visible(bool visible);
  void add_drag_surface(QWidget* surface);
  void set_drag_threshold(int pixels) { drag_threshold_ = pixels; }

 protected:
  void paintEvent(QPaintEvent*) override;

  void resizeEvent(QResizeEvent* event) override;

  bool eventFilter(QObject* watched, QEvent* event) override;

 private:
  void resize_from_pointer(QPoint global);
  void position_controls();
  // True for empty title-bar space: the header, its title, empty project-strip
  // space and embedded drag surfaces (`position` is local to `widget`).
  bool is_title_bar_space(QWidget* widget, QPoint position) const;
  void show_window_menu(QPoint global);

  void end_drag();

  void toggle_maximized();

  void update_maximize();

  QWidget* shell_{};
  WindowResizeEdges resize_edges_;
  bool close_only_{};
  bool controls_visible_{true};
  int drag_threshold_{-1};
  WindowControlButton* minimize_{};
  WindowControlButton* maximize_{};
  WindowControlButton* close_{};
  QLabel* title_{};
  bool pinned_{};
  bool follow_title_{};
  QPoint drag_start_;
  QRect restore_geometry_;
  QRect resize_start_;
  // The widget holding the mouse during a drag: this header, or the pressed edge.
  QPointer<QWidget> grabber_;
  Qt::Edges resize_edges_active_;
  QPoint drag_offset_;
  bool drag_pending_{};
  bool double_click_pending_{};
  bool dragging_{};
  bool native_move_pending_{};
#ifdef __linux__
  bool native_resize_{};
#endif
#if defined(__linux__) || defined(_WIN32)
  LatestPointerFrameCoalescer resize_updates_;
#endif
};

// Replaces the platform title bar of a secondary window with the shared header:
// title, window controls, header dragging and edge resizing. Call after the
// window's layout and margins are set; the header's height is added to the top
// margin. Windows that should minimize/maximize need the Qt::Window type.
WindowHeader* install_title_bar(QWidget& window, const QString& title = {}, bool close_only = false);

}  // namespace vecto::ui::windows
