#pragma once
// GAME-035: the Draw Order row of Attributes > General (vecto/core/character_draw_order.hpp):
// a keyable Step whole number on the parts inside a defined character. Shown only while every
// selected object is a part (or Group, or Bone) inside a defined character.
#include "component_animation_controls.hpp"

#include <functional>

namespace vecto::ui {
class NumericField;
}

namespace vecto::ui::windows {

class DrawOrderControls final : public QWidget {
 public:
  DrawOrderControls(core::EditorServices& editor, std::function<void()> changed, std::function<void(QString)> failed,
                    QWidget* parent);
  void refresh();

 private:
  void submit(double value);

  core::EditorServices& editor_;
  std::function<void()> changed_;
  std::function<void(QString)> failed_;
  ui::NumericField* row_{};
  AnimationKeyButton* key_{};
  bool refreshing_{};
};

}  // namespace vecto::ui::windows
