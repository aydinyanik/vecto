#pragma once
// The Offset / Scale / Pivot row of the Fill and Stroke gradient editors
// (core::GradientRampWindow), plus the Index spacing toggle the host places
// beside its Reverse Direction control. Values display in percent.
#include "component_animation_controls.hpp"
#include "noise_animation_controls.hpp"
#include "../numeric_field.hpp"
#include "vecto/core/material.hpp"

#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QToolButton>
#include <QtWidgets/QWidget>

#include <functional>
#include <string>
#include <vector>

namespace vecto::core { struct EditorServices; }

namespace vecto::ui::windows {

class GradientRampWindowControls final : public QWidget {
 public:
  struct Callbacks final {
    std::function<void(const core::MaterialProperties&)> changed;
    std::function<bool()> begin_gesture;
    std::function<void()> finish_gesture;
    std::function<void()> cancel_gesture;
  };
  // `prefix` names the controls, e.g. "FillGradient" gives "FillGradientRampOffset".
  GradientRampWindowControls(Callbacks callbacks, const QString& prefix, QWidget* parent = nullptr);

  [[nodiscard]] QToolButton* spacingButton() const noexcept { return spacing_; }
  void setWindow(const core::GradientRampWindow& window, core::IndexGradientSpacing spacing);
  void setControlsEnabled(bool enabled);
  void configureAnimation(core::EditorServices& editor, NoiseAnimationAddresses addresses,
                          std::function<void()> changed, std::function<void(QString)> failed);
  // Mixed values and animation states across the edited materials.
  void refreshMixed();

 private:
  struct Number final {
    std::string name;  // material field, e.g. "ramp_offset"
    ScrubbableDoubleSpinBox* field{};
  };
  void add_number(const QString& prefix, const QString& label, std::string name, double low, double high,
                  double initial, const QString& tooltip);

  Callbacks callbacks_;
  QHBoxLayout* row_{};
  QToolButton* spacing_{};
  std::vector<Number> numbers_;
  AuthoredControlBindings bindings_;
  std::function<void()> refresh_mixed_;
  bool refreshing_{};
};

}  // namespace vecto::ui::windows
