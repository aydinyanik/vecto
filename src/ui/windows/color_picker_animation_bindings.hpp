#pragma once

#include "color_picker_widgets.hpp"
#include "component_animation_controls.hpp"
#include "vecto/application/color_exposure.hpp"
#include "vecto/core/color_commands.hpp"
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace vecto::ui::windows {

// A modeless owner can stage intent before submitting the shared Editor commands.
// Empty callbacks retain the ordinary live document path.
struct ColorPickerEditing {
  std::function<std::optional<core::Color>(const core::AnimationPropertyAddress&)> value;
  std::function<std::optional<double>(const core::AnimationPropertyAddress&, core::ColorAnimationComponent)> component;
  std::function<core::ActionResult(const std::vector<core::AnimationPropertyAddress>&,
      core::ColorAnimationComponent, double, std::span<const core::ColorComponentHueHint>)> edit_component;
  std::function<void()> begin_exposure;
  std::function<bool(double)> preview_exposure;
};

// OKLCH and coverage fields address independent scalar channels. Other color
// models and exposure retain whole-color keys; both paths share the same editor.
class ColorPickerAnimationBindings final {
 public:
  ColorPickerAnimationBindings(core::EditorServices& editor, ColorPickerPopover& picker, QString label,
      AnimationKeyButton::AddressProvider addresses, std::function<void()> changed,
      std::function<void(QString)> failed, ColorPickerEditing editing = {});
  ~ColorPickerAnimationBindings();
  ColorPickerAnimationBindings(const ColorPickerAnimationBindings&) = delete;
  ColorPickerAnimationBindings& operator=(const ColorPickerAnimationBindings&) = delete;

  void refresh();
  const std::vector<QPointer<AnimationKeyButton>>& keys() const;

 private:
  std::optional<core::Color> colorValue(const core::AnimationPropertyAddress& address) const;
  void bindSwatches(std::function<void()> changed, std::function<void(QString)> failed);
  ColorPickerPopover::SwatchHeader swatchHeader() const;
  void refreshKeys();
  std::optional<ColorPickerPopover::ComponentState> componentState();
  std::optional<double> enabledHue(const core::AnimationPropertyAddress& address) const;
  void refreshHueHints(const std::vector<core::AnimationPropertyAddress>& targets);
  std::vector<core::ColorComponentHueHint> powerlessHues() const;
  struct HueState final {
    core::AnimationPropertyAddress address;
    std::optional<core::Color> color;
    std::optional<double> staged_hue;
    std::optional<double> hue;
  };
  core::EditorServices& editor_;
  ColorPickerEditing editing_;
  QPointer<ColorPickerPopover> picker_;
  AnimationKeyButton::AddressProvider addresses_;
  std::vector<core::AnimationPropertyAddress> previous_targets_;
  std::optional<std::int32_t> previous_frame_;
  std::uint64_t previous_session_{}, previous_restore_{}, previous_revision_{};
  std::vector<HueState> hue_states_;
  bool component_edit_active_{}, reset_coordinates_pending_{};
  std::vector<QPointer<AnimationKeyButton>> keys_;
};

} // namespace vecto::ui::windows
