#pragma once

#include "noise_animation_controls.hpp"
#include "edit_gesture.hpp"
#include <QtWidgets/QVBoxLayout>

namespace vecto::ui::windows {

// Shared node-property adapter: the signal UI and animation bindings are the
// same for hierarchy modifiers, generators, Fields and Shader Effectors.
class NodeNoiseControls final : public QWidget {
 public:
  NodeNoiseControls(core::EditorServices& editor, std::function<void()> changed,
      std::function<void()> preview, std::function<void(QString)> failed, QWidget* parent);

  void refresh();

 private:
  void ensure_control();
  void finish(bool cancel);
  core::EditorServices& editor_;
  std::function<void()> changed_, preview_;
  std::function<void(QString)> failed_;
  NoiseSettingsControl* control_{};
  EditGesture gesture_{editor_, [this](QString message) { failed_(std::move(message)); },
      [this](const core::ActionResult& result) {
        if (!result.ok) failed_(QString::fromStdString(result.message));
        refresh();
        changed_();
      }};
};

}  // namespace vecto::ui::windows
