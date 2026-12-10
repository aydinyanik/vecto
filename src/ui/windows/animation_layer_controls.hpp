#pragma once

#include "component_animation_controls.hpp"
#include "edit_gesture.hpp"
#include "../numeric_field_factory.hpp"

#include <functional>
#include <optional>
#include <vector>

#include <QtWidgets/QCheckBox>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QLabel>
#include <QtWidgets/QLineEdit>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QScrollArea>
#include <QtWidgets/QVBoxLayout>

namespace vecto::ui::windows {

// Attributes for the animation layers selected in the Timeline. Enabled, Mode, Weight, Zero Key
// and Delete edit every selected layer; the rest edit the primary one and need it alone.
class AnimationLayerControls final : public QScrollArea {
 public:
  AnimationLayerControls(core::EditorServices& editor, std::function<void()> changed,
                         std::function<void()> preview, std::function<void(QString)> failed,
                         QWidget* parent = nullptr);

  void refresh();

 private:
  void report(const core::ActionResult& result);
  void finish(bool cancel);
  void after(const core::ActionResult& result);
  void rebuild_mask(const core::Document& document, const core::AnimationLayer* layer);
  void edit_mask(const std::function<void(std::vector<core::AnimationLayerMaskEntry>&)>& change);
  core::EditorServices& editor_;
  std::function<void()> changed_, preview_;
  std::function<void(QString)> failed_;
  std::optional<core::Uuid> target_;
  std::vector<core::Uuid> targets_;
  QLineEdit* name_{};
  QLabel* root_{};
  QCheckBox* enabled_{};
  QComboBox* blend_{};
  ui::ScrubbableDoubleSpinBox* weight_{};
  QPushButton* move_down_{};
  QPushButton* move_up_{};
  QPushButton* zero_{};
  QPushButton* merge_{};
  QWidget* mask_rows_{};
  QVBoxLayout* mask_layout_{};
  QPushButton* mask_add_{};
  QPushButton* delete_{};
  // What the mask rows show, so a refresh rebuilds them only when it changes.
  std::optional<core::Uuid> mask_layer_;
  std::vector<core::AnimationLayerMaskEntry> mask_shown_;
  bool refreshing_{};
  EditGesture gesture_{editor_, [this](QString message) { if (failed_) failed_(std::move(message)); },
      [this](const core::ActionResult& result) { report(result); changed_(); refresh(); }};
};

}  // namespace vecto::ui::windows
