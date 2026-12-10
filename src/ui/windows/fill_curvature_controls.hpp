#pragma once
// Curvature Fill settings inside the Fill gradient card
// (docs/slices/CURV-001-curvature-proximity-field.md section 1): the Curvature Field's
// shared analysis settings, its own Source picker (empty: Self), Ramp Mapping and the
// proximity Occluders list.
#include "component_animation_controls.hpp"
#include "noise_animation_controls.hpp"
#include "object_reference_picker.hpp"
#include "../numeric_field.hpp"
#include "vecto/core/material.hpp"

#include <QtWidgets/QComboBox>
#include <QtWidgets/QFormLayout>
#include <QtWidgets/QWidget>

#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace vecto::core { struct EditorServices; }

namespace vecto::ui::windows {

class FillCurvatureControls final : public QWidget {
 public:
  struct Callbacks final {
    std::function<void(const core::MaterialProperties&)> material_changed;
    std::function<bool()> begin_gesture;
    std::function<void()> finish_gesture;
    std::function<void()> cancel_gesture;
    std::function<void(std::optional<core::Uuid>)> source;
    // Occluders list: add (no entry), replace or remove (no replacement) an entry, or
    // clear (neither).
    std::function<void(std::optional<core::Uuid>, std::optional<core::Uuid>)> occluders;
    std::function<QString(const core::Uuid&)> object_name;
    std::function<std::optional<core::Uuid>(QPoint)> object_at_global;
  };
  explicit FillCurvatureControls(Callbacks callbacks, QWidget* parent = nullptr);

  // Values of the displayed fill; the Occluders rows follow its list.
  void setMaterial(const core::FillMaterialIntent& material);
  void configureAnimation(core::EditorServices& editor, NoiseAnimationAddresses addresses,
                          std::function<void()> changed, std::function<void(QString)> failed);
  // Mixed values and animation states across the edited fills.
  void refreshMixed();

 private:
  struct Number final {
    std::string name;  // material field, e.g. "curvature.spread"
    double scale{1.0};
    ScrubbableDoubleSpinBox* field{};
  };
  struct Choice final {
    std::string name;
    QComboBox* combo{};
  };
  QComboBox* add_choice(QString label, std::string name, std::vector<std::pair<QString, int>> items,
                        std::function<void(int)> apply);
  void add_number(QString label, std::string name, double scale, double step, int decimals);
  void rebuild_occluders(const std::vector<core::Uuid>& occluders);

  Callbacks callbacks_;
  QFormLayout* form_{};
  ObjectReferencePicker* source_{};
  QWidget* occluders_{};
  std::vector<core::Uuid> shown_occluders_;
  std::vector<Number> numbers_;
  std::vector<Choice> choices_;
  AuthoredControlBindings bindings_;
  std::function<void()> refresh_mixed_;
  bool refreshing_{};
};

}  // namespace vecto::ui::windows
