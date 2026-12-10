#pragma once
#include "canonical_noise_remap_control.hpp"
#include "compact_appearance_color_control.hpp"
#include "gradient_ramp_control.hpp"
#include "effect_gradient_tools.hpp"
#include "edit_gesture.hpp"
#include "mixed_value_widgets.hpp"
#include "vecto/core/effect_animation.hpp"
#include <QtWidgets/QCheckBox>
#include <QtWidgets/QHBoxLayout>
#include <QtCore/QString>
#include <QtWidgets/QWidget>

namespace vecto::ui::windows {
class NoiseTextureEffectControls final : public QWidget {
 public:
  using SelectionProvider = std::function<std::vector<core::EffectSelection>(core::EffectType)>;
  NoiseTextureEffectControls(core::EditorServices& editor, SelectionProvider selected,
      std::function<void()> changed, std::function<void()> previewed,
      std::function<void(QString)> failed, QWidget* parent = nullptr);
  ~NoiseTextureEffectControls() override;
  bool gestureActive() const;
  void setEffect(const core::EffectEntry* effect);
 private:
  struct Target { core::EffectSelection selection; core::NoiseTextureSettings settings; };
  std::vector<Target> targets() const;
  std::vector<core::AnimationPropertyAddress> addresses(std::string_view field) const;
  std::vector<core::AnimationPropertyAddress> stop_addresses(std::string_view field) const;
  bool begin();
  const char* label() const;
  bool stream(const core::EffectProperties& edit);
  void apply(const core::EffectProperties& edit);
  void commit();
  void cancel();
  void refresh();
  core::EditorServices& editor_;
  SelectionProvider selected_;
  std::function<void()> changed_,previewed_;
  std::function<void(QString)> failed_;
  AuthoredControlBindings bindings_;
  QCheckBox* colorize_{};
  QWidget* colors_{};
  GradientRampControl* ramp_{};
  EffectGradientTools* gradient_tools_{};
  CompactAppearanceColorControl* color_{};
  ui::ScrubbableDoubleSpinBox *position_{}, *midpoint_{};
  QComboBox* interpolation_{};
  NoiseSettingsControl* noise_{};
  CanonicalNoiseRemapControl* remap_{};
  core::Uuid current_,selected_stop_;
  core::EffectType type_{core::EffectType::noise};
  std::vector<core::GradientStop> stops_;
  bool refreshing_{};
  EditGesture gesture_{editor_, [this](QString message) { failed_(std::move(message)); },
      [this](const core::ActionResult& result) {
        refresh(); if (!result.ok) failed_(QString::fromStdString(result.message)); else changed_();
      }};
};
} // namespace vecto::ui::windows
