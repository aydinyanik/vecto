#pragma once
#include "collapsible_attribute_section.hpp"
#include "property_layout.hpp"
#include "../numeric_field_factory.hpp"
#include "property_reset.hpp"
#include "component_animation_controls.hpp"
#include "mixed_value_widgets.hpp"
#include "edit_gesture.hpp"
#include "vecto/core/editor_types.hpp"
#include "vecto/core/physics.hpp"
#include <QtWidgets/QComboBox>
#include <QtWidgets/QLabel>
#include <QtWidgets/QVBoxLayout>
#include <array>

namespace vecto::ui::windows {
// The Breakable section of the Rigid Body tag (physics.fracture.*): bodies shatter at
// impact time around the hit point. Every control keys like other physics channels.
// The group starts folded; its header checkbox enables breaking.
class BreakableControls final : public QWidget {
 public:
  BreakableControls(core::EditorServices& editor, std::function<void()> changed,
                    std::function<void(QString)> failed, QWidget* parent);
  // Shows the selected Rigid Bodies' displayed values; hidden for particle systems.
  void refresh();
 private:
  [[nodiscard]] core::AnimationValue displayed(const core::RigidBodyIntent&, std::string_view property) const;
  bool begin();
  void report(const core::ActionResult& result);
  core::EditorServices& editor_; std::function<void()> changed_; std::function<void(QString)> failed_;
  CollapsibleAttributeSection* section_{};
  MixedStateCheckBox* enabled_{}; AnimationKeyButton* enabled_key_{};
  QWidget* pattern_row_{}; QComboBox* pattern_{}; AnimationKeyButton* pattern_key_{};
  std::array<ui::NumericField*, core::kFractureNumbers.size()> rows_{};
  std::array<AnimationKeyButton*, core::kFractureNumbers.size()> keys_{};
  QLabel* note_{};
  bool refreshing_{};
  EditGesture gesture_{editor_, [this](QString message) { failed_(std::move(message)); },
      [this](const core::ActionResult& result) {
        if (!result.ok) failed_(QString::fromStdString(result.message));
        changed_(); refresh();
      }};
};
}  // namespace vecto::ui::windows
