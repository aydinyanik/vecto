#pragma once

#include <QtCore/QPointer>
#include <QtCore/QTimer>
#include <QtGui/QAction>
#include <QtGui/QEnterEvent>
#include <QtGui/QMouseEvent>
#include <QtGui/QKeyEvent>
#include <QtGui/QPaintEvent>
#include <QtGui/QPainter>
#include <QtWidgets/QToolButton>

class QMenu;

#include <functional>
#include <utility>

namespace vecto::ui::windows {

// The bottom-right triangle that marks a rail button with a flyout.
void paint_flyout_indicator(QPainter& painter, const QWidget& button);

class FlyoutToolButton : public QToolButton {
 public:
  explicit FlyoutToolButton(QWidget* parent = nullptr);

  void setCatalogPopup(std::function<void()> popup);
  void setActivationCallback(std::function<void(QAction*, Qt::KeyboardModifiers)> callback);

  void catalogClosed();

 protected:
  // Opens a tool menu beside the button, kept on the button's screen, with the
  // remembered default tool highlighted.
  void popupMenuBeside(QMenu* menu);

  void keyPressEvent(QKeyEvent* event) override;

  void mousePressEvent(QMouseEvent* event) override;

  void mouseReleaseEvent(QMouseEvent* event) override;

  void paintEvent(QPaintEvent* event) override;

  // Hovering opens the catalog at once; it closes shortly after the pointer
  // leaves both the button and the catalog.
  void enterEvent(QEnterEvent* event) override;

  void leaveEvent(QEvent* event) override;

  bool eventFilter(QObject* watched, QEvent* event) override;

 private:
  void openCatalog();

  void openFromHover();

  void stopHoverTracking();

  void activateDefault(Qt::KeyboardModifiers modifiers);

  [[nodiscard]] bool containsGlobal(QPoint global) const;

  [[nodiscard]] FlyoutToolButton* siblingFlyoutAt(QPoint global) const;

  static constexpr int menu_zone_width_{13};
  QTimer hold_timer_;
  // Grace period before a hover-opened catalog closes once the pointer is away.
  QTimer close_timer_;
  // The button's own tooltip while its catalog grabs the pointer.
  QTimer tooltip_timer_;
  QPointer<QWidget> hover_popup_;
  QPoint tooltip_position_;
  std::function<void()> popup_;
  std::function<void(QAction*, Qt::KeyboardModifiers)> activated_;
  bool catalog_open_{};
  bool press_active_{};
  // Set while a catalog closes under the pointer, so it does not reopen until
  // the pointer leaves the button.
  bool hover_suppressed_{};
};

}  // namespace vecto::ui::windows
