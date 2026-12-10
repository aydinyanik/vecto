#pragma once
// The context toolbar: the selection's quick fields above the canvas (placed by
// their own controllers, except the Text quick bar it owns), and the actions bar
// below the canvas with the canvas interaction mode, drawing plane, Create Mask,
// Convert, Booleans, Align, Transform and Pivot.
#include "desktop_shell.hpp"

#include <QtWidgets/QFrame>

class QToolButton;
namespace vecto::ui::windows {
class BooleanQuickActions;
class PivotQuickControl;
class Slice002Controls;
}

namespace vecto_desktop {

class AlignmentControl;
class BoneQuickActions;
class ColorSetBar;
class TransformControl;

class ContextToolbar final : public QFrame {
 public:
  ContextToolbar(DesktopShell& shell, QWidget* parent);

  // Schedules the Text quick bar, shown in the upper row while a text object is
  // selected; it builds in idle time or when first shown.
  void create_text_bar();
  void place_text_bar();
  void set_text_bar_visible(bool visible);
  void refresh_text_bar();
  // Builds the actions bar, a sibling of the canvas below it, once the canvas and
  // the Align, Transform and Snapping controls exist. Its menus open upward.
  void create_actions(AlignmentControl& alignment, TransformControl& transform, QWidget& snapping);
  void place_actions(const QRect& geometry);
  [[nodiscard]] QFrame* actions_bar() const noexcept { return context_actions_; }
  void sync_booleans();
  void sync_pivot();
  // The Paint Brush's Color Sets bar, shown while that tool is active.
  void set_color_sets_visible(bool visible);

  [[nodiscard]] QToolButton* boolean_menu_button() const noexcept { return boolean_menu_button_; }
  [[nodiscard]] vecto::ui::windows::BooleanQuickActions* boolean_quick_actions() const noexcept { return boolean_quick_actions_; }
  [[nodiscard]] vecto::ui::windows::PivotQuickControl* pivot_control() const noexcept { return pivot_control_; }
  [[nodiscard]] vecto::ui::windows::Slice002Controls* text_bar();

 private:
  void sync_panels() { shell_.sync_panels({}); }
  void show_status(const QString& message) { shell_.show_status(message); }

  DesktopShell& shell_;
  vecto::core::EditorServices& editor_;
  QFrame* context_actions_{};
  QWidget *alignment_control_{}, *transform_control_{};
  QToolButton *create_mask_button_{}, *convert_menu_button_{}, *boolean_menu_button_{};
  vecto::ui::windows::BooleanQuickActions* boolean_quick_actions_{};
  vecto::ui::windows::PivotQuickControl* pivot_control_{};
  BoneQuickActions* bone_actions_{};
  ColorSetBar* color_set_bar_{};
  vecto::ui::windows::Slice002Controls* text_bar_{};
};

}  // namespace vecto_desktop
