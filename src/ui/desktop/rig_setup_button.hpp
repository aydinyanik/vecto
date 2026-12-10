#pragma once
#include <optional>
// The context toolbar's Setup Mode toggle: it takes the Fill and Stroke slot of the
// upper row while only Bones are selected, and stays on screen (at the row's right
// end, beside other selections' fields) for as long as Setup Mode is on. Beside it,
// Mirror Bones (drawn and duplicated Bones get a mirrored partner across their root
// Bone's line) shows with it, and Mirror Posing while a selected part has a symmetric
// partner (or it is on). Bind (with its method menu) shows while Bones and artwork are
// selected together.
#include "desktop_shell.hpp"

#include <QtCore/QObject>

class QPushButton;
class QToolButton;

namespace vecto_desktop {

class RigSetupButton final : public QObject {
 public:
  RigSetupButton(DesktopShell& shell, QWidget& context);

  void sync();
  // In the upper row, or from `lower_row_x` along `lower_row` (the actions bar below
  // the canvas) while something else (the docked Bone Weights bar) holds the upper one.
  void place(int context_width, QWidget* lower_row, std::optional<int> lower_row_x = std::nullopt);
  // True while the button holds the upper row's Fill and Stroke slot.
  [[nodiscard]] bool replaces_appearance() const;

  [[nodiscard]] QPushButton* button() const noexcept { return button_; }
  [[nodiscard]] QPushButton* mirror_posing() const noexcept { return mirror_posing_; }
  [[nodiscard]] QPushButton* mirror_bones() const noexcept { return mirror_bones_; }
  [[nodiscard]] QPushButton* bind() const noexcept { return bind_; }

 private:
  DesktopShell& shell_;
  QPushButton* button_{};
  QPushButton* mirror_posing_{};
  QPushButton* mirror_bones_{};
  QToolButton* mirror_settings_{};  // Mirror Bones' axis, centre and naming
  QPushButton* bind_{};
  [[nodiscard]] bool bindable() const;
};

}  // namespace vecto_desktop
