#pragma once
// GAME-034 (decision D11 rule 2): the Guide check box in Attributes > General, under Clip
// children, on every object. It edits the existing Guide role (VectoObjectIntent::guide,
// property node.guide) through the generic property path, one undo step per click, mixed for a
// selection that disagrees. The role is a static flag like Fill Reference: not keyable, so the
// row has no key button and lines up with the keyable Clip children row by `indent`.
#include <QtWidgets/QWidget>

#include <functional>

class QCheckBox;

namespace vecto::core {
struct EditorServices;
}

namespace vecto::ui::windows {

class GuideRoleControl final : public QWidget {
 public:
  GuideRoleControl(core::EditorServices& editor, std::function<void()> changed, std::function<void(QString)> failed,
                   int indent, QWidget* parent);
  // Shown while every selected object can take the role (every object can).
  void refresh();

 private:
  core::EditorServices& editor_;
  std::function<void()> changed_;
  std::function<void(QString)> failed_;
  QCheckBox* guide_{};
  bool refreshing_{};
};

}  // namespace vecto::ui::windows
