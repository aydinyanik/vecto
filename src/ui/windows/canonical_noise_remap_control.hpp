#pragma once
#include "noise_animation_controls.hpp"
#include "inspector_refresh.hpp"
#include "spline_profile_editor.hpp"
#include <QtCore/QTimer>
#include <QtWidgets/QVBoxLayout>

namespace vecto::ui::windows {
// One shared surface for canonical Fill and Noise FX remaps. Node/legacy remaps
// retain their existing editors and addresses. No document mutation on refresh.
class CanonicalNoiseRemapControl final : public QWidget {
 public:
  CanonicalNoiseRemapControl(core::EditorServices& editor,NoiseAnimationAddresses addresses,
      std::function<void()> changed,std::function<void()> preview,std::function<void(QString)> failed,QWidget* parent,
      std::function<core::ActionResult(const core::ScalarNoiseProperties&)> apply_override = {});
  void refresh();
 private:
  void refresh_profile(const std::vector<core::AnimationPropertyAddress>& targets);
  core::ActionResult apply(const std::vector<core::AnimationPropertyAddress>& targets,
      const std::vector<core::SplineProfilePoint>& points,bool replace_values=false);
  core::EditorServices& editor_;
  NoiseAnimationAddresses addresses_;
  std::function<void()> changed_,preview_;
  std::function<void(QString)> failed_;
  std::function<core::ActionResult(const core::ScalarNoiseProperties&)> apply_override_;
  QVBoxLayout* layout_{};
  QPointer<SplineProfileEditor> curve_;
  QPointer<AnimationKeyButton> key_;
  std::optional<core::AnimationPropertyAddress> current_;
  std::vector<core::SplineProfilePoint> empty_profile_;
  InspectorRefresh refresh_;
};
} // namespace vecto::ui::windows
