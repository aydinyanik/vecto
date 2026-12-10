#pragma once
#include "compact_appearance_color_control.hpp"
#include "component_animation_controls.hpp"
#include "edit_gesture.hpp"
#include "inspector_refresh.hpp"
#include "mixed_value_widgets.hpp"
#include "../numeric_field_factory.hpp"
#include "vecto/application/color_exposure.hpp"
#include "vecto/core/effect_animation.hpp"
#include <QtWidgets/QVBoxLayout>

namespace vecto::ui::windows {
class ColorAdjustmentControls final : public QWidget {
 public:
  using SelectionProvider=std::function<std::vector<core::EffectSelection>(core::EffectType)>;
  ColorAdjustmentControls(core::EffectType type,core::EditorServices& editor,SelectionProvider selected,
      std::function<void()> changed,std::function<void()> previewed,std::function<void(QString)> failed,QWidget* parent=nullptr);
  ~ColorAdjustmentControls() override;
  bool gestureActive() const;
  void setEffect(const core::EffectEntry*);
 private:
  struct Target {
    core::EffectSelection selection;
    core::ColorReplaceSettings replace;
    core::TemperatureTintSettings balance;
    core::Color overlay;
    core::ShadowsHighlightsSettings recovery;
  };
  using Entries=std::vector<Target>;
  Entries targets() const;
  std::vector<core::AnimationPropertyAddress> addresses(std::string_view name) const;
  void bind(QWidget*,const char* property);
  void number(const char* label,const char* property,double minimum,double maximum,double initial,
      std::function<double(const Target&)> read,std::function<core::EffectProperties(double)> edit,const char* tip, double display_scale=100);
  void color(bool source);
  const char* color_property(bool source) const;
  core::Color color_value(const Target&,bool source) const;
  bool begin();
  bool stream(const core::EffectProperties&);
  void apply(const core::EffectProperties&);
  void preview_color(core::Color,bool source,bool rgb_only=false);
  void release_stale_gesture();
  void finish(const core::ActionResult&);
  void refresh_colors();
  void refresh_values();
  void refresh();
  core::EffectType type_;core::EditorServices& editor_;SelectionProvider selected_;
  std::function<void()> changed_,previewed_;std::function<void(QString)> failed_;
  QVBoxLayout* layout_{};
  CompactAppearanceColorControl* source_{},*target_{};
  AuthoredControlBindings bindings_;InspectorRefresh refresh_;
  bool active_{},refreshing_{},destroying_{};Entries gesture_start_;
  application::ColorExposureSession picker_sample_;
  EditGesture gesture_{editor_,[this](QString message) {failed_(std::move(message));},
      [this](const core::ActionResult& result) {finish(result);},[this] {gesture_start_.clear();picker_sample_.clear();}};
  std::vector<std::function<void(const Entries&)>> updates_;
};
} // namespace vecto::ui::windows
