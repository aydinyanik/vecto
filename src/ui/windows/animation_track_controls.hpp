#pragma once

#include "component_animation_controls.hpp"
#include "mixed_value_widgets.hpp"
#include "property_reset.hpp"
#include "../numeric_field_factory.hpp"
#include "edit_gesture.hpp"

#include <algorithm>
#include <array>
#include <cmath>

#include <QtGui/QStandardItemModel>
#include <QtWidgets/QFormLayout>
#include <QtWidgets/QScrollArea>
#include <QtWidgets/QVBoxLayout>

namespace vecto::ui::windows {
class AnimationTrackControls final : public QScrollArea {
 public:
  AnimationTrackControls(core::EditorServices& editor, std::function<void()> changed,
      std::function<void()> preview, std::function<void(QString)> failed, QWidget* parent = nullptr);

  void refresh();

 private:
  void report(const core::ActionResult& result);
  void finish(bool cancel);
  core::EditorServices& editor_;
  std::function<void()> changed_, preview_;
  std::function<void(QString)> failed_;
  std::vector<core::Uuid> targets_;
  std::array<QComboBox*, 2> modes_{};
  std::array<ui::ScrubbableDoubleSpinBox*, 5> numbers_{};
  bool refreshing_{};
  EditGesture gesture_{editor_, [this](QString message) { if (failed_) failed_(std::move(message)); },
      [this](const core::ActionResult& result) { report(result); changed_(); refresh(); }};
};
}  // namespace vecto::ui::windows
