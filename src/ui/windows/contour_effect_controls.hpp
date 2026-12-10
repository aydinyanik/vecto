#pragma once
#include "compact_appearance_color_control.hpp"
#include "component_animation_controls.hpp"
#include "edit_gesture.hpp"
#include "gradient_ramp_control.hpp"
#include "effect_gradient_tools.hpp"
#include "inspector_refresh.hpp"
#include "mixed_value_widgets.hpp"
#include "spline_profile_editor.hpp"
#include "../numeric_field.hpp"
#include "../numeric_field_factory.hpp"
#include "vecto/core/effect_animation.hpp"
#include <QtCore/QString>
#include <QtWidgets/QVBoxLayout>
#include <QtWidgets/QWidget>

namespace vecto::ui::windows {
class ContourEffectControls final : public QWidget {
 public:
  using SelectionProvider=std::function<std::vector<core::EffectSelection>(core::EffectType)>;
  ContourEffectControls(core::EditorServices& editor,SelectionProvider selected,
      std::function<void()> changed,std::function<void()> previewed,
      std::function<void(QString)> failed,QWidget* parent=nullptr);
  ~ContourEffectControls() override;
  bool gestureActive() const;
  void setEffect(const core::EffectEntry* effect);
 private:
  using S=core::ContourSettings;using P=core::ContourPatch;
  struct Target {core::EffectSelection selection;S settings;};using Entries=std::vector<Target>;
  Entries targets() const;
  std::vector<core::AnimationPropertyAddress> addresses(std::string_view name) const;
  void bind(QWidget* field,const char* name);
  static core::EffectProperties properties(const P& patch);
  void add(QWidget* widget,std::function<bool(const S&)> predicate={});
  QWidget* row(const char* label,QWidget* field);
#include "contour_effect_fields.inc"
#include "contour_effect_colors.inc"
#include "contour_effect_remap.inc"
  bool begin();
  bool submit(const std::vector<core::EffectSelection>& selection,const core::EffectProperties& p);
  bool stream(const core::EffectProperties& p);
  void apply(const core::EffectProperties& p);
  void finish(const core::ActionResult& result);
  void commit();
  void cancel();
  void refresh_values();
  void refresh();
  core::EditorServices& editor_;SelectionProvider selected_;
  std::function<void()> changed_,previewed_;std::function<void(QString)> failed_;
  QVBoxLayout* layout_{};AuthoredControlBindings bindings_;InspectorRefresh refresh_;
  EffectGradientTools* gradient_tools_{};
  bool active_{},refreshing_{},destroying_{};
  Entries gesture_start_;
  EditGesture gesture_{editor_,[this](QString message) {failed_(std::move(message));},
      [this](const core::ActionResult& result) {finish(result);},[this] {gesture_start_.clear();}};
  std::vector<std::function<void(const Entries&)>> updates_;
  std::vector<std::pair<QWidget*,std::function<bool(const S&)>>> visibility_;
  CompactAppearanceColorControl* color_{};CompactAppearanceColorControl* stop_color_{};
  GradientRampControl* ramp_{};ui::ScrubbableDoubleSpinBox* position_{};
  ui::ScrubbableDoubleSpinBox* midpoint_{};
  QComboBox* interpolation_{};SplineProfileEditor* remap_{};
  core::Uuid selected_stop_;std::vector<core::GradientStop> stops_;
};
} // namespace vecto::ui::windows
