#pragma once
#include "property_layout.hpp"
#include "../numeric_field_factory.hpp"
#include "property_reset.hpp"
#include "edit_gesture.hpp"
#include "mixed_value_widgets.hpp"
#include "object_reference_picker.hpp"
#include "clone_hinge_controls.hpp"
#include "constraint_guide_controls.hpp"
#include "constraint_motor_controls.hpp"
#include "constraint_connection_controls.hpp"
#include "vecto/core/editor_types.hpp"
#include "vecto/core/physics_evaluation.hpp"
#include "vecto/core/physics_constraint.hpp"
#include <QtCore/QMimeData>
#include <QtGui/QDragEnterEvent>
#include <QtGui/QDropEvent>
#include <QtWidgets/QLabel>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QVBoxLayout>

namespace vecto::ui::windows {
inline constexpr auto kHingeTagMime="application/x-vecto-point-tag-reference";
class HingeControls final : public QWidget {
 public:
  HingeControls(core::EditorServices& editor,std::function<void()> changed,
      std::function<void(QString)> failed,QWidget* parent=nullptr,
      std::function<std::optional<core::Uuid>(QPoint)> object_at_global={});
  void refresh();
 private:
  bool findNull(int i,const core::Uuid& id) const;
  const core::AttachmentReference* endpoint(int i) const;
  const core::PointSelectionTag* findTag(int i,const core::Uuid& id) const;
  void pickObject(int i,std::optional<core::Uuid> id);
  void pickLocation(int i,std::optional<core::Uuid> id);

  ui::ScrubbableDoubleSpinBox* number(QVBoxLayout* layout,QString id,QString label,double low,double high,double initial);
  bool start();
  void preview(const core::ActionResult& result);
  void finish(const core::ActionResult& result);
  core::EditorServices& editor_;std::function<void()> changed_;std::function<void(QString)> failed_;
  ConstraintGuideControls* guide_{};
  ConstraintMotorControls* motor_{};
  ConstraintConnectionControls* connection_{};
  CloneHingeControls* clone_{};QWidget* endpoint_section_{};QPushButton* align_{};
  std::array<ObjectReferencePicker*,2> objects_{},locations_{};
  std::array<QWidget*,2> location_rows_{};
  std::array<ui::ScrubbableDoubleSpinBox*,6> numbers_{};
  std::vector<std::pair<MixedStateCheckBox*,bool core::PhysicsConstraintIntent::*>> flags_;
  QLabel* status_{};QLabel* body_title_{};bool refreshing_{};
  EditGesture gesture_{editor_,[this](QString message){failed_(std::move(message));},
      [this](const core::ActionResult& result){finish(result);}};
};
} // namespace vecto::ui::windows
