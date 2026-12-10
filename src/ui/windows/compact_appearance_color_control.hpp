#pragma once

#include "appearance_quick_control.hpp"
#include "color_picker_widgets.hpp"
#include "property_reset.hpp"
#include "color_control_value.hpp"
#include "color_picker_animation_bindings.hpp"
#include "swatch_link_ui.hpp"
#include "vecto/application/color_exposure.hpp"

#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QToolButton>
#include <memory>

namespace vecto::ui::windows {

// Popover-sized variant that deliberately reuses the toolbar sampler behavior.
// Its swatch remains the drag/click target while Hex is presented horizontally.
class CompactAppearanceColorControl final : public QWidget {
 public:
  CompactAppearanceColorControl(QString role, bool circular,
                                 AppearanceColorSampler::Callbacks callbacks,
                                 QWidget* parent = nullptr,
                                 core::Color default_value = {76, 141, 255, 255},
                                 bool toolbar_label = false);

  ~CompactAppearanceColorControl() override;

  // Call before replacing the edited target or destroying callback-owned state.
  void cancelEditing();

  void configureAnimation(core::EditorServices& editor,AnimationKeyButton::AddressProvider addresses,
      std::function<void()> changed,std::function<void(QString)> failed, ColorPickerEditing editing = {});

  void configureExposure(core::EditorServices& editor, AnimationKeyButton::AddressProvider addresses,
      std::function<void()> previewed, std::function<void(QString)> failed, ColorPickerEditing editing = {});

  void setColor(core::Color color);
  [[nodiscard]] core::Color color() const noexcept;
  void setDefaultValue(core::Color value);
  [[nodiscard]] core::Color defaultValue() const noexcept;
  void editValue(core::Color value);
  // Optional RGB-only path for mixed owners with independent authored alpha.
  // Full picker edits continue through callbacks_.preview.
  void setSamplePreview(std::function<void(core::Color)> preview);
  // Optional nested-picker snapshot hooks; swatch drags use the main edit transaction.
  void setPickerSamplingCallbacks(std::function<void()> started, std::function<void()> cancelled);
  // Opt-in for edits that modify the sampled image: swatch drags and the picker
  // eyedropper preview live while reading a retained, pre-gesture canvas image.
  void setStableSamplingSource(bool enabled);
  void setEffectInputSampling(EffectInputProvider effects);
  void setMixedColor(bool mixed);
  void setEntryState(bool exists, bool enabled);
  // Panel mode: the role/value selects the target; the swatch still opens the picker.
  void setTargetSelection(std::function<void()> select);
  void setTargetActive(bool active);
  // Swatch-only presentation where the owner already shows the value.
  void setHexVisible(bool visible);
  // Unbound node-card style probe; uses the real sampler and Hex button geometry.
  void paintControl(QPainter& painter);
  // Picker Swatches tab for a control without authored addresses (tool colors).
  void setSwatchHooks(ColorPickerPopover::SwatchHooks hooks);
  // A gradient-mode entry shows its stops as a ramp and its gradient type in
  // place of the hex value (empty stops: solid color).
  void setGradient(std::vector<core::GradientStop> stops, QString label,
                   core::BlendColorSpace interpolation = core::BlendColorSpace::oklch,
                   bool longest_hue_route = false);
  // While a gradient is shown, clicking the swatch calls `open` (the owner's
  // gradient editor) instead of opening the solid-color picker.
  void setGradientEditor(std::function<void()> open) { open_gradient_ = std::move(open); }
  // SWATCH-001 link state of the configured addresses (chain badge + name).
  [[nodiscard]] const SwatchLinkSummary& swatchLink() const noexcept { return link_->summary(); }

 private:
  void paintEvent(QPaintEvent*) override;
  void refreshLink();
  void updateHexText();
  std::optional<core::Color> colorValue(core::EditorServices& editor, const core::AnimationPropertyAddress& address) const;
  void queuePicker();
  void openPicker();
  // The picker popover is built when first opened: most color rows never open
  // one, and each popover is a large hidden widget tree.
  ColorPickerPopover& picker();

  void restoreOwnerPopup();

  AuthoredControlBindings animation_;
  std::function<void()> refresh_animation_;
  QString role_;
  AppearanceColorSampler::Callbacks callbacks_;
  std::function<void(core::Color)> sample_preview_;
  std::function<void()> picker_sampling_started_, picker_sampling_cancelled_;
  std::function<void()> select_target_;
  std::function<void()> open_gradient_;
  bool gradient_shown_{};
  QString gradient_label_;
  std::function<std::optional<core::Color>(const core::AnimationPropertyAddress&)> color_value_;
  application::ColorExposureSession exposure_;
  std::unique_ptr<ColorPickerAnimationBindings> picker_keys_;
  std::function<void()> exposure_started_;
  std::function<void()> refresh_exposure_color_;
  std::function<bool(double)> preview_exposure_;
  core::Color exposure_start_;
  AppearanceColorSampler* sampler_{};
  QAbstractButton* hex_{};
  AppearanceSettingsButton* toolbar_label_{};
  SwatchLinkBadge* link_{};
  core::EditorServices* editor_{};
  ColorPickerPopover* picker_{};
  // Picker configuration applied when the picker is built.
  std::optional<ColorPickerPopover::SwatchHooks> swatch_hooks_;
  EffectInputProvider effect_inputs_;
  std::function<void()> bind_picker_keys_;
  bool stable_sampling_{};
  QPointer<QWidget> owner_popup_;
  core::Color color_{76, 141, 255, 255};
  core::Color default_color_{76, 141, 255, 255};
  bool picker_open_{};
  bool mixed_color_{};
  bool link_mixed_{};
  bool target_active_{};
  quint64 picker_generation_{};
};

}  // namespace vecto::ui::windows
