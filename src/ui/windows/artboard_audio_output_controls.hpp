#pragma once
#include "component_animation_controls.hpp"
#include "edit_gesture.hpp"
#include "inspector_refresh.hpp"
#include <QtWidgets/QWidget>

namespace vecto::ui::windows {
class MixedStateCheckBox;
// The artboard's Audio Output section: the final-mix Limiter and its Ceiling.
class ArtboardAudioOutputControls final : public QWidget {
 public:
  ArtboardAudioOutputControls(core::EditorServices&, std::function<void()> changed, std::function<void(QString)> failed,
                              QWidget* parent = nullptr);
  void refresh();
 private:
  std::vector<core::AnimationPropertyAddress> addresses(std::string_view property) const;
  void submit(std::string_view property, const core::AnimationValue&, bool finish);
  core::EditorServices& editor_;
  std::function<void()> changed_;
  std::function<void(QString)> failed_;
  MixedStateCheckBox* limiter_{};
  std::function<void()> sample_;
  InspectorRefresh refresh_;
  AuthoredControlBindings bindings_;
  EditGesture gesture_{editor_, [this](QString error) { failed_(std::move(error)); },
      [this](const core::ActionResult& result) { if (!result.ok) failed_(QString::fromStdString(result.message)); changed_(); }};
};
}  // namespace vecto::ui::windows
