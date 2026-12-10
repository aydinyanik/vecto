#pragma once
#include "property_layout.hpp"
#include "../numeric_field_factory.hpp"
#include "property_reset.hpp"
#include "component_animation_controls.hpp"
#include "mixed_value_widgets.hpp"
#include "edit_gesture.hpp"
#include "vecto/core/editor_types.hpp"
#include "vecto/core/physics_constraint_channels.hpp"
#include <QtWidgets/QLabel>
#include <QtWidgets/QVBoxLayout>

namespace vecto::ui::windows {
class ConstraintConnectionControls final:public QWidget {
 public:
  ConstraintConnectionControls(core::EditorServices& editor,std::function<void()> changed,
      std::function<void(QString)> failed,QWidget* parent);
  void refresh();
 private:
  bool begin();
  void finish();
  void cancel();
  void report(const core::ActionResult& r);
  core::EditorServices& editor_;std::function<void()> changed_;std::function<void(QString)> failed_;
  std::array<ui::NumericField*,8> rows_{};std::array<AnimationKeyButton*,8> keys_{};
  std::array<MixedStateCheckBox*,2> flags_{};std::array<AnimationKeyButton*,2> flag_keys_{};
  QLabel* status_{};bool refreshing_{};
  EditGesture gesture_{editor_,[this](QString message){failed_(std::move(message));},
      [this](const core::ActionResult& result){if(!result.ok)failed_(QString::fromStdString(result.message));changed_();refresh();}};
};
} // namespace vecto::ui::windows
