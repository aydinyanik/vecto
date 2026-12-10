#pragma once
#include "mixed_value_widgets.hpp"
#include "edit_gesture.hpp"
#include "component_animation_controls.hpp"
#include "property_reset.hpp"
#include <QtWidgets/QComboBox>
#include <QtWidgets/QLabel>
#include <QtWidgets/QVBoxLayout>

namespace vecto::ui::windows {
class ConstraintMotorControls final : public QWidget {
 public:
  ConstraintMotorControls(core::EditorServices& editor,std::function<void()> changed,
      std::function<void(QString)> failed,QWidget* parent);
  void refresh();
 private:
  double scale(const core::PhysicsConstraintIntent& c,std::size_t i) const;
  void report(const core::ActionResult& r);
  core::EditorServices& editor_;std::function<void()> changed_;std::function<void(QString)> failed_;
  QComboBox* mode_{};QLabel* status_{};
  std::array<ui::NumericField*,6> rows_{};std::array<ui::ScrubbableDoubleSpinBox*,6> fields_{};
  std::array<AnimationKeyButton*,6> keys_{};bool refreshing_{};
  EditGesture gesture_{editor_,[this](QString message){failed_(std::move(message));},
      [this](const core::ActionResult& result){if(!result.ok)failed_(QString::fromStdString(result.message));changed_();refresh();}};
};
} // namespace vecto::ui::windows
