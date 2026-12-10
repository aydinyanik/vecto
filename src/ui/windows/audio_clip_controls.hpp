#pragma once
#include "component_animation_controls.hpp"
#include "mixed_value_widgets.hpp"
#include "edit_gesture.hpp"
#include "../numeric_field_factory.hpp"
#include <QtWidgets/QVBoxLayout>

namespace vecto::ui::windows {
class AudioClipControls final : public QWidget {
 public:
  AudioClipControls(core::EditorServices& editor, std::function<void()> changed, std::function<void()> preview,
                    std::function<void(QString)> error);
  void refresh();
 private:
  void submit(std::string property, core::PropertyValue value, bool commit);
  void finish();
  core::EditorServices& editor_; std::function<void()> changed_, preview_; std::function<void(QString)> error_;
  ui::ScrubbableDoubleSpinBox* gain_{}; MixedStateCheckBox* mute_{}; AuthoredControlBindings bindings_;
  bool refreshing_{};
  EditGesture gesture_{editor_, [this](QString message) { error_(std::move(message)); },
      [this](const core::ActionResult& result) {
        if (!result.ok) error_(QString::fromStdString(result.message));
        changed_(); refresh();
      }};
};
} // namespace vecto::ui::windows
