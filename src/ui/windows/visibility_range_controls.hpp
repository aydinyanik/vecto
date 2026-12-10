#pragma once

#include "component_animation_controls.hpp"
#include "mixed_value_widgets.hpp"
#include "property_reset.hpp"
#include "../numeric_field_factory.hpp"
#include "edit_gesture.hpp"
#include <QtWidgets/QCheckBox>
#include <QtWidgets/QLabel>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QVBoxLayout>

namespace vecto::ui::windows {
class VisibilityRangeControls final : public QWidget {
 public:
  VisibilityRangeControls(core::EditorServices& editor, std::function<void()> changed,
      std::function<void(QString)> failed, QWidget* parent);
  void refresh();
 private:
  void report(const core::ActionResult& result);
  void finish(bool cancel);
  void range_action(int action);
  core::EditorServices& editor_;
  std::function<void()> changed_;
  std::function<void(QString)> failed_;
  std::vector<core::Uuid> targets_;
  std::array<ui::ScrubbableDoubleSpinBox*,3> numbers_{};
  std::array<MixedStateCheckBox*,2> bounds_{};
  std::array<QPushButton*,3> actions_{};
  QLabel* status_{};
  double frame_{};
  bool refreshing_{};
  EditGesture gesture_{editor_, [this](QString message) { if (failed_) failed_(std::move(message)); },
      [this](const core::ActionResult& result) { report(result); changed_(); refresh(); }};
};
}  // namespace vecto::ui::windows
