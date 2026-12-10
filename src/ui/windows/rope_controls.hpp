#pragma once
#include "property_reset.hpp"
#include "../numeric_field_factory.hpp"
#include "mixed_value_widgets.hpp"
#include "edit_gesture.hpp"
#include "object_reference_picker.hpp"
#include "selection_set_reference_ui.hpp"
#include "rope_attachment_controls.hpp"
#include "component_animation_controls.hpp"
#include "vecto/core/editor_types.hpp"
#include "vecto/core/physics_evaluation.hpp"
#include <QtWidgets/QLabel>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QVBoxLayout>
namespace vecto::ui::windows {
class RopeControls final:public QWidget {
  using PinPicker=TypedReferencePicker<core::SelectionSetRef>;
 public:
  RopeControls(core::EditorServices& editor,std::function<void()> changed,std::function<void(QString)> failed,QWidget* parent=nullptr,
      std::function<std::optional<core::Uuid>(QPoint)> object_at_global={});
  void refresh();
 private:
  static std::vector<core::SelectionSetRef> pinReferences(const core::RopeIntent& rope);
  bool acceptsPin(const core::SelectionSetRef& ref) const;
  PinPicker* pinPicker(std::optional<core::SelectionSetRef> assigned);
  void refreshPins(const core::RopeIntent* rope);
  QPushButton* button(QString label,QString id,std::function<core::ActionResult()> action,QVBoxLayout* layout);
  const core::PointSelectionTag* findTag(const core::Uuid& id) const;
  void finish(const core::ActionResult& r);
  core::EditorServices& editor_;std::function<void()> changed_;std::function<void(QString)> failed_;
  QPushButton* add_{};MixedStateCheckBox* enabled_{};PinPicker* picker_{};QVBoxLayout* pins_{};QLabel* summary_{};
  QPushButton* add_pin_{};std::optional<core::Uuid> pin_owner_;std::vector<core::SelectionSetRef> pin_tags_;
  std::vector<PinPicker*> pin_rows_;bool pin_draft_{};
  MixedStateCheckBox* self_collision_{};RopeAttachmentControls* attachments_{};
  std::vector<ui::ScrubbableDoubleSpinBox*> numbers_;bool refreshing_{};
  EditGesture numeric_edit_{editor_,[this](QString message){failed_(std::move(message));},
      [this](const core::ActionResult& result){if(!result.ok)failed_(QString::fromStdString(result.message));changed_();refresh();}};
  AnimationKeyButton* stretch_key_{};
};
}
