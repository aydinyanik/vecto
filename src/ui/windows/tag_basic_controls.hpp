#pragma once
#include "inspector_row_factory.hpp"
#include "object_reference_picker.hpp"
#include "vecto/core/surface_material.hpp"
#include <QtWidgets/QLineEdit>
#include <QtCore/QPointer>
namespace vecto::ui::windows {
// Shared tag identity page; owns bindings and its Basic page. The host owns the Material page.
class AssignmentControls;
class TagBasicControls final {
 public:
  TagBasicControls(core::EditorServices&, std::function<void()>, std::function<void(QString)>, QWidget*);
  ~TagBasicControls();
  void refresh();
  QWidget* basic() const { return basic_; }
  QWidget* material_page() const { return material_; }
  QWidget* mapping_page() const { return mapping_; }
  bool has_materials() const;
  bool only_materials() const;
 private:
  void refresh_mapping();
  std::vector<core::PropertyEdit> mapping_edits(std::string_view,const core::PropertyValue&) const;
  core::EditorServices& editor_;
  std::function<void()> changed_;
  std::function<void(QString)> failed_;
  EditGesture gesture_;
  InspectorRefresh refresh_;
  std::unique_ptr<InspectorRowFactory> rows_;
  QPointer<QWidget> basic_;
  QWidget* material_{};
  QLineEdit* name_{};
  ObjectReferencePicker* link_{};
  TypedReferencePicker<core::SurfaceSlot>* surface_{};
  QFormLayout* form_{};
  QWidget* enabled_{};
  QWidget* unique_{};
  QWidget* mapping_{};
  AssignmentControls* fields_{};
  QFormLayout* mapping_form_{};
  InspectorRefresh mapping_refresh_;
  std::unique_ptr<InspectorRowFactory> mapping_rows_;
};
}
