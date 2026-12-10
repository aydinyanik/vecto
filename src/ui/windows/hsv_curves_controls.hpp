#pragma once
#include "hsv_curve_graph.hpp"
#include "color_analysis_controls.hpp"
#include "edit_gesture.hpp"
#include "inspector_refresh.hpp"
#include "mixed_value_widgets.hpp"
#include "hold_compare_button.hpp"
#include <QtWidgets/QVBoxLayout>

namespace vecto::ui::windows {
class HsvCurvesControls final : public QWidget {
 public:
  using SelectionProvider=std::function<std::vector<core::EffectSelection>(core::EffectType)>;
  HsvCurvesControls(core::EditorServices&,SelectionProvider,std::function<void()> changed,
      std::function<void()> previewed,std::function<void(QString)> failed,QWidget* parent);
  ~HsvCurvesControls() override;
  void setEffect(const core::EffectEntry*);
  bool gestureActive() const;
 private:
  using S=core::HsvCurvesSettings;using P=core::HsvCurvesPatch;using Entries=std::vector<HsvCurveTarget>;
  Entries targets() const;
  std::vector<core::AnimationPropertyAddress> addresses(std::string_view) const;
  void bind(QWidget*,const char*);
  QWidget* number(const char*,const char*,double S::*,std::optional<double> P::*,double,double,double scale=1);
  QWidget* check(const char*,const char*,bool S::*,std::optional<bool> P::*);
  static core::EffectProperties properties(const P&);
  bool begin();void commit();void cancel();void finish(const core::ActionResult&);
  bool stream(const core::EffectProperties&);void apply(const core::EffectProperties&);
  void refresh();void refresh_values();void refresh_analysis();
  bool compare(bool mask);void end_compare();
  core::EditorServices& editor_;SelectionProvider selected_;
  std::function<void()> changed_,previewed_;std::function<void(QString)> failed_;
  QVBoxLayout* layout_{};QComboBox* channel_{};HsvCurveGraph* graph_{};ColorAnalysisControls* analysis_{};
  AuthoredControlBindings bindings_;InspectorRefresh refresh_;
  bool active_{},refreshing_{},destroying_{};Entries gesture_start_;
  std::uint64_t compare_token_{};
  EditGesture gesture_{editor_,[this](QString message) {failed_(std::move(message));},
      [this](const core::ActionResult& result) {finish(result);},[this] {gesture_start_.clear();}};
  std::vector<std::function<void(const Entries&)>> updates_;
  std::array<QWidget*,6> amounts_{},enables_{};
};
} // namespace vecto::ui::windows
