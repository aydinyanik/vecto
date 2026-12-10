#pragma once
// The Shape Builder tool's context toolbar: its mode and a summary of the
// sources and painted regions.
#include "desktop_shell.hpp"

#include <QtWidgets/QFrame>

#include <array>

class QLabel;
class QPushButton;

namespace vecto_desktop {

class ShapeBuilderBar final : public QFrame {
 public:
  ShapeBuilderBar(DesktopShell& shell, QWidget* parent);

  void place(int context_width);
  // Shows the canvas tool's mode and counts while the tool is active.
  void refresh();
  [[nodiscard]] const std::array<QPushButton*, 3>& modes() const noexcept { return shape_builder_modes_; }

 private:
  [[nodiscard]] vecto::ui::windows::ProductCanvas& canvas() const { return shell_.canvas(); }

  DesktopShell& shell_;
  QLabel *shape_builder_label_{}, *shape_builder_summary_{};
  std::array<QPushButton*, 3> shape_builder_modes_{};
};

}  // namespace vecto_desktop
