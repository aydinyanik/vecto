#pragma once

// Gradient Ramp stops of Material graph nodes (docs/features/shader-graph.md 10.3): the shared
// GradientRampControl with the selected stop's color, position, blend and midpoint, in the
// node's Attributes. Mirrors ParticleLifeGradientControls; stop values key at
// graph.<tag>.<node>.stop.<stop>.<field>.

#include "edit_gesture.hpp"
#include "component_animation_controls.hpp"
#include "vecto/core/material.hpp"

#include <QtWidgets/QWidget>

#include <functional>
#include <optional>
#include <vector>

class QComboBox;
namespace vecto::ui {
class ScrubbableDoubleSpinBox;
}
namespace vecto::ui::windows {

class GradientRampControl;
class CompactAppearanceColorControl;

class ShaderRampControls final : public QWidget {
 public:
  struct Target final {
    core::NodeGraphRef graph;
    core::Uuid node;
  };
  using Targets = std::function<std::vector<Target>()>;
  ShaderRampControls(core::EditorServices&, Targets targets, std::function<void()> changed,
                     std::function<void(QString)> failed, QWidget* parent);
  void refresh();

 private:
  [[nodiscard]] const std::vector<core::GradientStop>* stops(const Target&) const;
  std::vector<core::AnimationPropertyAddress> addresses(std::string_view field) const;
  bool submit(const std::vector<core::GradientStop>&);
  void move(const core::Uuid&, double);
  void shape(const core::Uuid&, std::optional<core::GradientStopInterpolation>, std::optional<double>);
  void color(core::Color, bool rgb_only = false);

  core::EditorServices& editor_;
  Targets targets_source_;
  std::function<void()> changed_;
  std::function<void(QString)> failed_;
  std::vector<Target> targets_;
  std::vector<core::GradientStop> stops_;
  core::Uuid selected_;
  GradientRampControl* ramp_{};
  CompactAppearanceColorControl* color_{};
  ui::ScrubbableDoubleSpinBox *position_{}, *midpoint_{};
  QComboBox* interpolation_{};
  AuthoredControlBindings bindings_;
  EditGesture edit_;
};

}  // namespace vecto::ui::windows
