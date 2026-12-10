#pragma once
// The Object Manager page: the hierarchy tree and, above it, quick object
// commands and the selection's Opacity, Blend Mode and Lock. The window routes row clicks and menus, which
// reach the Attributes panel and the canvas.
#include "desktop_shell.hpp"

#include <QtWidgets/QWidget>

#include <array>

class QAction;
class QPushButton;
namespace vecto::core { struct Uuid; }
namespace vecto::ui { class ScrubbableDoubleSpinBox; }
namespace vecto::ui::windows {
class AnimationKeyButton;
class BlendModeButton;
class HierarchyTree;
class SetupPackageNavigation;
}

namespace vecto_desktop {

class ObjectManagerPanel final : public QWidget {
 public:
  ObjectManagerPanel(DesktopShell& shell, QWidget* parent);

  // Built in startup order: the tree, then the commands and compositing fields, then Lock, then the layout.
  vecto::ui::windows::HierarchyTree* create_tree();
  void create_compositing();
  void create_lock();
  void arrange();
  // Lock, Opacity and Blend Mode of the selection, sampled at the current frame.
  void sync_selection_state();
  void frame_selection();
  void follow_viewport_selection();
  void edit_package_contents(const vecto::core::Uuid& owner);

  [[nodiscard]] vecto::ui::windows::HierarchyTree* tree() const noexcept { return tree_; }
  [[nodiscard]] vecto::ui::windows::BlendModeButton* blend_mode() const noexcept { return object_blend_mode_; }
  [[nodiscard]] vecto::ui::ScrubbableDoubleSpinBox* opacity() const noexcept { return object_opacity_; }
  [[nodiscard]] QPushButton* lock_button() const noexcept { return object_lock_; }
  [[nodiscard]] QPushButton* protect_alpha_button() const noexcept { return object_protect_alpha_; }

 private:
  void sync_panels() { shell_.sync_panels({}); }
  void show_status(const QString& message) { shell_.show_status(message); }
  // Icon-only Paint Layer, Mask, Null, Duplicate and Instance commands between Opacity and Lock.
  void create_commands();
  QPushButton* create_settings_menu();

  DesktopShell& shell_;
  vecto::core::EditorServices& editor_;
  vecto::ui::windows::HierarchyTree* tree_{};
  vecto::ui::windows::BlendModeButton* object_blend_mode_{};
  vecto::ui::ScrubbableDoubleSpinBox* object_opacity_{};
  vecto::ui::windows::AnimationKeyButton* object_opacity_key_{};
  vecto::ui::windows::AnimationKeyButton* object_blend_mode_key_{};
  // Set while the compositing fields own the active editor transaction.
  bool object_opacity_transaction_{};
  bool object_blend_transaction_{};
  QPushButton* object_lock_{};
  QPushButton* object_protect_alpha_{};  // Paint Layers and Drawing Layers
  vecto::ui::windows::SetupPackageNavigation* package_navigation_{};
  QAction* follow_selection_{};
  // New Paint Layer, Convert to Mask, Parent to Null, Duplicate, Create Instance.
  std::array<QPushButton*, 6> commands_{};
};

}  // namespace vecto_desktop
