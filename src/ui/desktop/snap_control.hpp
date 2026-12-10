#pragma once
// The header's snapping control: the snapping toggle and the options menu with
// the snap targets, grid size and angle step (workspace preferences).
#include "desktop_shell.hpp"

#include <QtWidgets/QFrame>

#include <string>
#include <unordered_map>

class QAction;
class QMenu;
class QToolButton;
namespace vecto::ui { class ScrubbableDoubleSpinBox; }

namespace vecto_desktop {

class SnapControl final : public QFrame {
 public:
  SnapControl(DesktopShell& shell, QWidget* parent);

  // Shows the workspace snap preferences; the grid size follows a perspective plane when one applies.
  void sync();
  // Another checkable action that shows a snap preference (the View menu's guides toggle).
  void register_action(const char* key, QAction* action);
  // The grid size edits the perspective grid while drawing on a plane or inside a perspective group.
  [[nodiscard]] bool uses_perspective_grid() const;

  [[nodiscard]] QToolButton* button() const noexcept { return snap_button_; }
  [[nodiscard]] QToolButton* menu_button() const noexcept { return snap_menu_button_; }
  [[nodiscard]] QMenu* menu() const noexcept { return snap_menu_; }
  [[nodiscard]] const std::unordered_map<std::string, QAction*>& actions() const noexcept { return snap_actions_; }
  [[nodiscard]] vecto::ui::ScrubbableDoubleSpinBox* grid_size() const noexcept { return snap_grid_size_; }

 private:
  void sync_panels();

  DesktopShell& shell_;
  vecto::core::EditorServices& editor_;
  QToolButton *snap_button_{}, *snap_menu_button_{};
  QMenu* snap_menu_{};
  std::unordered_map<std::string, QAction*> snap_actions_;
  vecto::ui::ScrubbableDoubleSpinBox *snap_grid_size_{}, *snap_angle_increment_{};
};

}  // namespace vecto_desktop
