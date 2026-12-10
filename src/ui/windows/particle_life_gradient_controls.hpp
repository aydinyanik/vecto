#pragma once
#include "edit_gesture.hpp"
#include "component_animation_controls.hpp"
#include "vecto/core/material.hpp"
#include <QtWidgets/QWidget>
#include <optional>
class QComboBox;
namespace vecto::ui {class ScrubbableDoubleSpinBox;}
namespace vecto::ui::windows {
class GradientRampControl;
class CompactAppearanceColorControl;
// Colour over Life of an Emitter or Group, or Color along Trail of a Trail (`trail`).
class ParticleLifeGradientControls final : public QWidget {
 public:
  ParticleLifeGradientControls(core::EditorServices&,std::function<void()> changed,std::function<void()> preview,
      std::function<void(QString)> failed,QWidget* parent,bool trail=false);
  void refresh();
 private:
  std::vector<core::AnimationPropertyAddress> addresses(std::string_view field) const;
  bool submit(const std::vector<core::GradientStop>&,bool replace=false);
  void move(const core::Uuid&,double);
  // The stop's section shape: whichever of interpolation and midpoint is given.
  void shape(const core::Uuid&,std::optional<core::GradientStopInterpolation>,std::optional<double>);
  void color(core::Color,bool rgb_only=false);
  [[nodiscard]] const std::vector<core::GradientStop>* stops(const core::Uuid&) const;
  core::EditorServices& editor_;
  bool trail_{};
  std::function<void()> changed_,preview_;
  std::function<void(QString)> failed_;
  std::vector<core::Uuid> targets_;
  std::vector<core::GradientStop> stops_;
  core::Uuid selected_;
  GradientRampControl* ramp_{};
  CompactAppearanceColorControl* color_{};
  ui::ScrubbableDoubleSpinBox *position_{}, *midpoint_{};
  QComboBox* interpolation_{};
  AuthoredControlBindings bindings_;
  EditGesture edit_;
};
}
