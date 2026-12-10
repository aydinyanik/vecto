#pragma once
#include "attachment_controls.hpp"
#include "object_reference_picker.hpp"
namespace vecto::ui::windows {
class CloneHingeControls final:public QWidget {
 public:
  CloneHingeControls(core::EditorServices& editor,std::function<void()> changed,std::function<void(QString)> failed,
      std::function<std::optional<core::Uuid>(QPoint)> sampler,QWidget* parent=nullptr);
  void refresh(const core::PhysicsConstraintIntent& h,bool single,bool eligible);
 private:
  void finish(const core::ActionResult& r);
  core::EditorServices& editor_;std::function<void()> changed_;std::function<void(QString)> failed_;
  ObjectReferencePicker* cloner_{};std::array<QComboBox*,2> roles_{};std::array<MixedStateCheckBox*,2> pins_{};bool refreshing_{};
};
}
