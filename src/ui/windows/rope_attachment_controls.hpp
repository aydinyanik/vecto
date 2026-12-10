#pragma once
#include "mixed_value_widgets.hpp"
#include "edit_gesture.hpp"
#include "../numeric_field_factory.hpp"
#include "object_reference_picker.hpp"
#include "vecto/core/editor_types.hpp"
#include "vecto/core/rope.hpp"
#include <QtWidgets/QComboBox>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QVBoxLayout>

namespace vecto::ui::windows {
// References in the New attachment area are a draft. Only Attach writes intent.
// Existing attachment offsets edit immediately through ordinary transactions.
class RopeAttachmentControls final:public QWidget {
 public:
  RopeAttachmentControls(core::EditorServices& editor,std::function<void()> changed,
      std::function<void(QString)> failed,std::function<std::optional<core::Uuid>(QPoint)> object_at_global,
      QWidget* parent=nullptr);
  void refresh();
 private:
  const core::RopeIntent* selected() const;
  const core::PointSelectionTag* findTag(std::optional<core::Uuid> owner,const core::Uuid& id) const;
  bool targetNull(const core::Uuid& id) const;
  ObjectReferencePicker* setPicker(bool target);
  void finish(const core::ActionResult& result);
  core::EditorServices& editor_;std::function<void()> changed_;std::function<void(QString)> failed_;
  ObjectReferencePicker *source_{},*object_{},*location_{};MixedStateCheckBox* each_{};QComboBox* side_{};QVBoxLayout* rows_{};
  std::optional<core::Uuid> owner_,rows_owner_,source_tag_;core::AttachmentReference target_;
  std::vector<core::RopeAttachment> shown_;std::vector<QString> shown_titles_;
  EditGesture gesture_{editor_,[this](QString message){failed_(std::move(message));},
      [this](const core::ActionResult& result){if(!result.ok)failed_(QString::fromStdString(result.message));changed_();refresh();}};
};
}
