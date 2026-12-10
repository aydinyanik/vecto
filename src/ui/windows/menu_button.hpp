#pragma once
#include "ui_icons.hpp"
#include <QtWidgets/QToolButton>
#include <QtWidgets/QStylePainter>
#include <QtWidgets/QStyleOptionToolButton>

namespace vecto::ui::windows {
// Set to true on a bar whose dropdowns open upward (the actions bar below the canvas).
inline constexpr char kPopupsOpenUpward[] = "popupsOpenUpward";

// The global top-left that aligns a `popup_size` popup with `anchor`'s right (or
// left) edge: 2 px below it, or 2 px above it when an ancestor sets kPopupsOpenUpward.
[[nodiscard]] QPoint right_aligned_popup_position(const QWidget& anchor, QSize popup_size);
[[nodiscard]] QPoint left_aligned_popup_position(const QWidget& anchor, QSize popup_size);

// Menu content and activation remain QToolButton's; only its label/indicator
// paint is replaced. The shared dropdown theme matches QComboBox, while
// keyboard and accessibility behavior stay native.
class MenuButton : public QToolButton {
 public:
  explicit MenuButton(QWidget* parent = nullptr);
  QSize sizeHint() const override;
 protected:
  void paintEvent(QPaintEvent*) override;
};
} // namespace vecto::ui::windows
