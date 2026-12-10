#pragma once
#include "component_animation_controls.hpp"
#include "spline_profile_editor.hpp"
#include "vecto/core/effect_animation.hpp"
#include <QtWidgets/QComboBox>

namespace vecto::ui { class ScrubbableDoubleSpinBox; }
namespace vecto::ui::windows {
struct HsvCurveTarget { core::EffectSelection selection; core::HsvCurvesSettings settings; };
class HsvCurveGraph final : public QWidget {
 public:
  using Targets=std::function<std::vector<HsvCurveTarget>()>;
  using Apply=std::function<core::ActionResult(core::HsvCurveEdit)>;
  HsvCurveGraph(core::EditorServices&,Targets,Apply,SplineProfileEditor::GestureCallbacks,
      std::function<void()> changed,std::function<void()> previewed,std::function<void(QString)> failed,QWidget* parent);
  void refresh(std::size_t channel);
  void setHistogram(HistogramPresentation);
  void sample(std::array<double,3> hsv,double luminance,bool insert);
  bool gestureActive() const;
 private:
  std::vector<core::AnimationPropertyAddress> addresses(std::string_view coordinate={}) const;
  core::ActionResult apply(const std::vector<core::SplineProfilePoint>&,bool whole);
  void refresh_coordinates();
  double output_scale() const;
  core::EditorServices& editor_;Targets targets_;Apply apply_;
  SplineProfileEditor::GestureCallbacks gestures_;
  std::function<void()> changed_,previewed_;std::function<void(QString)> failed_;
  AuthoredControlBindings bindings_;
  SplineProfileEditor* curve_{};
  ui::ScrubbableDoubleSpinBox *input_{},*output_{},*rotation_{},*width_{};
  std::size_t channel_{};bool refreshing_{};
  std::optional<bool> explicit_coordinate_;
  std::optional<double> sample_;
   HistogramPresentation histogram_;
};
} // namespace vecto::ui::windows
