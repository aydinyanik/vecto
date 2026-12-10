#pragma once
#include "cloner_controls.hpp"
#include "point_identity_controls.hpp"
#include "point_source_display_controls.hpp"
namespace vecto::ui::windows {
class PointGeneratorControls final : public QWidget {
 public:
  PointGeneratorControls(core::EditorServices& editor,std::function<void()> changed,
      std::function<void(QString)> failed,QWidget* parent=nullptr);
  QWidget* child_transforms_page() const;
  QWidget* display_page() const;
  void set_preview(std::function<void()> preview);
  void refresh(bool node_tool_active = false);
 private:
  void finish(const core::ActionResult& r);
  core::EditorServices& editor_;std::function<void()> changed_,preview_;std::function<void(QString)> failed_;
  PointSourceDisplayControls* display_{};
  PointIdentityControls* identities_{};
  ClonerControls* shared_{};QLabel* count_{};QPushButton* editable_{};
};
}
