#pragma once
#include "vecto/core/editor_types.hpp"
#include "vecto/core/document.hpp"
#include "mixed_value_widgets.hpp"
#include "property_reset.hpp"
#include <QtWidgets/QComboBox>
#include "product_dialog.hpp"
#include <QtWidgets/QLabel>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QVBoxLayout>
namespace vecto::ui::windows {
void populate_attachment_roles(QComboBox* field,const core::Document& doc,
    std::optional<core::Uuid> selected,bool mixed=false);
std::optional<core::Uuid> selected_attachment_role(QComboBox* field);
class AttachmentControls final:public QWidget {
 public:
  AttachmentControls(core::EditorServices& editor,std::function<void()> changed,std::function<void(QString)> failed,QWidget* parent=nullptr);
  void refresh();
 private:
  void finish(const core::ActionResult& r);
  core::EditorServices& editor_;std::function<void()> changed_;std::function<void(QString)> failed_;
  QComboBox *role_{},*placement_{};bool refreshing_{};
};
}
