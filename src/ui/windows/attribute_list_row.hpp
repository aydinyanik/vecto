#pragma once
// One row of a list in Attributes: the Character section's chains and the Actions section's
// Actions. An optional colour bar at the left edge (a chain's canvas colour), the theme's
// Selection colour behind a selected row, and an outline while the row is the active one. A
// press outside the row's buttons reports its modifiers; a double-click is optional.
#include <QtGui/QColor>
#include <QtWidgets/QWidget>

#include <functional>

namespace vecto::ui::windows {

class AttributeListRow final : public QWidget {
 public:
  // `bar` invalid draws no bar. `outline` invalid outlines the active row in the theme's accent.
  AttributeListRow(QColor bar, QColor outline, std::function<void(Qt::KeyboardModifiers)> pressed, QWidget* parent);

  void set_active(bool active);
  void set_selected(bool selected);
  void set_double_clicked(std::function<void()> double_clicked);

 protected:
  void paintEvent(QPaintEvent* event) override;
  void resizeEvent(QResizeEvent* event) override;
  void mousePressEvent(QMouseEvent* event) override;
  void mouseDoubleClickEvent(QMouseEvent* event) override;

 private:
  QColor bar_;
  std::function<void(Qt::KeyboardModifiers)> pressed_;
  std::function<void()> double_clicked_;
  QWidget* outline_;
  bool active_{};
  bool selected_{};
};

}  // namespace vecto::ui::windows
