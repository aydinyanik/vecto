#pragma once
#include "../numeric_field_factory.hpp"
#include "edit_gesture.hpp"
#include "mixed_value_widgets.hpp"
#include "audio_clip_controls.hpp"
#include "video_retime_controls.hpp"
#include "vecto/core/editor_types.hpp"
#include <QtWidgets/QVBoxLayout>

namespace vecto::ui::windows {
class VideoTimingControls final : public QWidget {
 public:
  VideoTimingControls(core::EditorServices& editor, std::function<void()> changed, std::function<void()> preview,
                      std::function<void(QString)> error);
  void refresh();
 private:
  core::EditorServices& editor_; std::function<void()> changed_, preview_; std::function<void(QString)> error_;
  std::array<ui::ScrubbableDoubleSpinBox*,3> fields_{};
  AudioClipControls* audio_{};
  VideoRetimeControls* retime_{};
  const std::array<std::string,3> ids_{"video.start", "video.in", "video.out"}; bool refreshing_{};
  EditGesture gesture_{editor_, [this](QString message) { error_(std::move(message)); },
      [this](const core::ActionResult& result) {
        if (!result.ok) error_(QString::fromStdString(result.message));
        changed_(); refresh();
      }};
};
} // namespace vecto::ui::windows
