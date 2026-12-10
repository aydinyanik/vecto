#pragma once
#include "property_layout.hpp"
#include "../numeric_field_factory.hpp"
#include "property_reset.hpp"
#include "mixed_value_widgets.hpp"
#include "edit_gesture.hpp"
#include "vecto/core/editor_types.hpp"
#include <QtWidgets/QLabel>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QVBoxLayout>

namespace vecto::ui::windows {
class ConstraintGuideControls final : public QWidget {
 public:
  ConstraintGuideControls(core::EditorServices& editor,std::function<void()> changed,
      std::function<void(QString)> failed,QWidget* parent);
  void refresh();
 private:
  struct Spec {const char* id;const char* label;double initial,low,high,step;};
  static constexpr std::array<Spec,10> specs_{{
    {"rest_length","Rest length",1,.01,1000,.01}, {"maximum_length","Maximum length",1,.01,1000,.01},
    {"axis_x","Axis X",1,-1,1,.1}, {"axis_y","Axis Y",0,-1,1,.1},
    {"lower_translation","Lower travel",-1,-1000,1000,.01}, {"upper_translation","Upper travel",1,-1000,1000,.01},
    {"frequency","Linear frequency (Hz)",2,.1,30,.1}, {"damping","Linear damping ratio",.7,0,2,.1},
    {"angular_frequency","Angular frequency (Hz)",2,.1,30,.1}, {"angular_damping","Angular damping ratio",.7,0,2,.1}}};
  static double& number(core::ConstraintSettings& s,int i);
  static double number(const core::ConstraintSettings& s,int i);
  static bool is_length(int i);
  double display_scale(const core::PhysicsConstraintIntent& c,int i) const;
  core::EditorServices& editor_;std::function<void()> changed_;std::function<void(QString)> failed_;
  std::array<ui::NumericField*,10> rows_{};std::array<ui::ScrubbableDoubleSpinBox*,10> fields_{};
  MixedStateCheckBox* compliant_{};QPushButton* rest_{};bool refreshing_{};
  EditGesture gesture_{editor_,[this](QString message){failed_(std::move(message));},
      [this](const core::ActionResult& result){if(!result.ok)failed_(QString::fromStdString(result.message));changed_();refresh();}};
};
} // namespace vecto::ui::windows
