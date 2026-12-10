#pragma once
// The context toolbar's Fill and Stroke quick controls with their color keys,
// enabled keys and swatch links, the Stroke width row, and the shared color
// picker popover they open.
#include "desktop_shell.hpp"

#include "../windows/edit_gesture.hpp"
#include "vecto/core/appearance.hpp"
#include "vecto/core/editor_types.hpp"

#include <QtCore/QObject>

#include <functional>
#include <optional>
#include <string_view>
#include <vector>

namespace vecto::ui { class ScrubbableDoubleSpinBox; }
namespace vecto::ui::windows {
class AnimationKeyButton;
class AppearanceQuickControl;
class ColorPickerPopover;
}

namespace vecto_desktop {

class AppearanceQuickFields final : public QObject {
 public:
  struct Callbacks final {
    // Opens the Appearance editor below `anchor` on the fill or stroke entry.
    std::function<void(QWidget& anchor, vecto::core::AppearanceEntryKind kind)> open_appearance_settings;
    // Swatch clicks follow the Fill or Stroke control used last.
    std::function<void(bool stroke)> set_stroke_target;
  };
  using CommonProperty = std::function<std::optional<vecto::core::PropertyDescriptor>(std::string_view)>;

  // The color picker popover is a child of `window`; the controls are children of `context`.
  AppearanceQuickFields(DesktopShell& shell, QWidget& window, QWidget& context, Callbacks callbacks);

  void sync_values(const CommonProperty& common_property);
  void sync_visibility(bool appearance_available, bool trail_only, bool text_selected,
                       bool pencil_stroke_context, bool stroke_available);
  // Places Fill, Stroke and the Stroke width row; returns where the next quick fields start.
  int place(int context_width, bool pencil_context, bool text_context);

  [[nodiscard]] vecto::ui::windows::AppearanceQuickControl* fill() const noexcept { return fill_; }
  [[nodiscard]] vecto::ui::windows::AppearanceQuickControl* stroke() const noexcept { return stroke_; }
  [[nodiscard]] vecto::ui::windows::AnimationKeyButton* fill_color_key() const noexcept { return fill_color_key_; }
  [[nodiscard]] vecto::ui::windows::AnimationKeyButton* stroke_color_key() const noexcept { return stroke_color_key_; }
  [[nodiscard]] vecto::ui::ScrubbableDoubleSpinBox* stroke_width() const noexcept { return stroke_width_; }
  [[nodiscard]] QWidget* stroke_width_row() const noexcept { return stroke_width_row_; }
  [[nodiscard]] vecto::ui::windows::ColorPickerPopover* color_picker() const noexcept { return color_picker_; }

 private:
  [[nodiscard]] vecto::ui::windows::ProductCanvas& canvas() const { return shell_.canvas(); }
  void sync_panels();
  void sync_panel_values();
  // The selected Set Appearance or Rasterize node of the primary object: the chips then show
  // and edit that node's fills and strokes instead of the object's own.
  [[nodiscard]] std::optional<vecto::core::AppearanceTarget> node_scope() const;
  void show_status(const QString& message) { shell_.show_status(message); }

  DesktopShell& shell_;
  vecto::core::EditorServices& editor_;
  QWidget* context_;
  std::function<void(QWidget&, vecto::core::AppearanceEntryKind)> open_appearance_settings_;
  std::function<void(bool)> set_stroke_target_;
  vecto::ui::windows::AppearanceQuickControl *fill_{}, *stroke_{};
  vecto::ui::windows::AnimationKeyButton *fill_color_key_{}, *stroke_color_key_{};
  vecto::ui::windows::ColorPickerPopover* color_picker_{};
  // The Fill color picker's edit; cancels notify the canvas.
  // The Fill/Stroke color edit; cancels notify the canvas.
  vecto::ui::windows::EditGesture quick_color_edit_;
  vecto::ui::ScrubbableDoubleSpinBox* stroke_width_{};
  vecto::ui::windows::AnimationKeyButton* stroke_width_key_{};
  std::vector<vecto::ui::windows::AnimationKeyButton*> appearance_enabled_keys_;
  QWidget* stroke_width_row_{};
};

}  // namespace vecto_desktop
