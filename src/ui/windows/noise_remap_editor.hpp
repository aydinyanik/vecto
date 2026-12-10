#pragma once

#include "vecto/core/deformer_noise_profile_animation.hpp"
#include "component_animation_controls.hpp"
#include "inspector_refresh.hpp"
#include "spline_profile_editor.hpp"

#include <QtCore/QTimer>
#include <QtWidgets/QVBoxLayout>

namespace vecto::ui::windows {

// Hierarchy Noise uses the shared curve gestures with its signed, absolute-handle
// domain. Each selected owner's stable point IDs are mapped only at edit time.
class NoiseRemapEditor final : public QWidget {
 public:
  NoiseRemapEditor(core::EditorServices& editor, std::function<void()> changed,
                   std::function<void(QString)> failed, QWidget* parent = nullptr,
                   std::function<void()> preview = {});

  void refresh();

 private:
  void refresh_profile(const std::vector<core::Uuid>& targets);
  core::ActionResult apply(const std::vector<core::Uuid>& targets,
      const std::vector<core::SplineProfilePoint>& points, bool replace_values = false);
  core::EditorServices& editor_;
  std::function<void()> changed_, preview_;
  std::function<void(QString)> failed_;
  QVBoxLayout* layout_{};
  QPointer<SplineProfileEditor> curve_;
  QPointer<AnimationKeyButton> key_;
  std::optional<core::Uuid> current_;
  InspectorRefresh refresh_;
};

}  // namespace vecto::ui::windows
