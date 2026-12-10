#pragma once
#include "../numeric_field_factory.hpp"
#include "edit_gesture.hpp"
#include "component_animation_controls.hpp"
#include "property_reset.hpp"
#include "vecto/core/editor_types.hpp"
#include "mixed_value_widgets.hpp"
#include <QtWidgets/QComboBox>
#include <QtWidgets/QVBoxLayout>
#include <array>

namespace vecto::ui::windows {
// Clip Retime: Speed or Time Remap mapping plus frame interpolation (optical flow,
// motion blur, scene cuts). Every control is an animatable authored property.
class VideoRetimeControls final : public QWidget {
 public:
  VideoRetimeControls(core::EditorServices& editor, std::function<void()> changed, std::function<void()> preview,
                      std::function<void(QString)> error);
  void refresh();
 private:
  void submit(std::string property, core::PropertyValue value, bool commit);
  void finish();
  [[nodiscard]] bool keyed_mode() const;
  core::EditorServices& editor_; std::function<void()> changed_, preview_; std::function<void(QString)> error_;
  std::array<ui::ScrubbableDoubleSpinBox*, core::kVideoRetimeNumbers.size()> numbers_{};
  std::array<QComboBox*, core::kVideoRetimeChoices.size()> choices_{};
  std::array<MixedStateCheckBox*, core::kVideoRetimeBools.size()> flags_{};
  AuthoredControlBindings bindings_;
  bool refreshing_{};
  EditGesture gesture_{editor_, [this](QString message) { error_(std::move(message)); },
      [this](const core::ActionResult& result) {
        if (!result.ok) error_(QString::fromStdString(result.message));
        changed_(); refresh();
      }};
};
} // namespace vecto::ui::windows
