#pragma once
// Thickness Fill settings inside the Fill gradient card (docs/features/thickness.md):
// its own Source picker (empty: Self) and the Thickness Field's shared Min/Max
// Thickness, which map local thickness onto the gradient ramp.
#include "component_animation_controls.hpp"
#include "noise_animation_controls.hpp"
#include "object_reference_picker.hpp"
#include "../numeric_field.hpp"
#include "vecto/core/material.hpp"

#include <QtWidgets/QFormLayout>
#include <QtWidgets/QWidget>

#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace vecto::core { struct EditorServices; }

namespace vecto::ui::windows {

class FillThicknessControls final : public QWidget {
 public:
  struct Callbacks final {
    std::function<void(const core::MaterialProperties&)> material_changed;
    std::function<bool()> begin_gesture;
    std::function<void()> finish_gesture;
    std::function<void()> cancel_gesture;
    std::function<void(std::optional<core::Uuid>)> source;
    std::function<QString(const core::Uuid&)> object_name;
    std::function<std::optional<core::Uuid>(QPoint)> object_at_global;
  };
  explicit FillThicknessControls(Callbacks callbacks, QWidget* parent = nullptr);

  void setMaterial(const core::FillMaterialIntent& material);
  void configureAnimation(core::EditorServices& editor, NoiseAnimationAddresses addresses,
                          std::function<void()> changed, std::function<void(QString)> failed);
  // Mixed values and animation states across the edited fills.
  void refreshMixed();

 private:
  struct Number final {
    std::string name;  // material field, e.g. "thickness.max"
    ScrubbableDoubleSpinBox* field{};
  };
  void add_number(QString label, std::string name, QString tooltip);

  Callbacks callbacks_;
  QFormLayout* form_{};
  ObjectReferencePicker* source_{};
  std::vector<Number> numbers_;
  AuthoredControlBindings bindings_;
  std::function<void()> refresh_mixed_;
  bool refreshing_{};
};

}  // namespace vecto::ui::windows
