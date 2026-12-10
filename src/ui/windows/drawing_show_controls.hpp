#pragma once
// Show Drawing row of a Drawing Layer (drawing_sheet.hpp kDrawingShow, rigging Stage 10c):
// a keyable Step choice of one of the layer's drawings, or Follow Timing (the exposures).
// Mouths and blinks key it directly or capture it in a Poses tag.
#include "component_animation_controls.hpp"

#include <QtWidgets/QComboBox>

#include <functional>

class QLabel;  // GAME-032

namespace vecto::ui::windows {

class DrawingShowControls final : public QWidget {
 public:
  DrawingShowControls(core::EditorServices& editor, std::function<void()> changed, std::function<void(QString)> failed,
                      QWidget* parent);
  // Shown while every selected object is a Drawing Layer; drawings list for one layer.
  void refresh();

 private:
  core::EditorServices& editor_;
  std::function<void()> changed_;
  std::function<void(QString)> failed_;
  QComboBox* combo_{};
  AnimationKeyButton* key_{};
  QLabel* skin_note_{};  // GAME-032
  bool refreshing_{};
};

}  // namespace vecto::ui::windows
