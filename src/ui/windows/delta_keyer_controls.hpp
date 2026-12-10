#pragma once
#include "compact_appearance_color_control.hpp"
#include "component_animation_controls.hpp"
#include "edit_gesture.hpp"
#include "inspector_refresh.hpp"
#include "vecto/application/color_exposure.hpp"
#include "vecto/core/delta_keyer.hpp"
#include <QtCore/QStringList>
#include <QtWidgets/QWidget>

namespace vecto::ui::windows {
class DeltaKeyerControls final : public QWidget {
 public:
  using SelectionProvider=std::function<std::vector<core::EffectSelection>(core::EffectType)>;
  DeltaKeyerControls(core::EditorServices&,SelectionProvider,std::function<void()> changed,
      std::function<void()> previewed,std::function<void(QString)> failed,QWidget* parent=nullptr);
  ~DeltaKeyerControls() override;
  bool gestureActive() const;
  void setEffect(const core::EffectEntry*);
 private:
  using Settings=core::DeltaKeyerSettings;
  using Patch=core::DeltaKeyerPatch;
  struct Target {
    core::EffectSelection selection;
    Settings settings;
    std::optional<core::Uuid> clean_plate,solid_source,garbage_source;
  };
  using Entries=std::vector<Target>;
  struct ColorControl {CompactAppearanceColorControl* control;const char* property;core::Color Settings::*member;};
  Entries targets() const;
  std::vector<core::AnimationPropertyAddress> addresses(std::string_view) const;
  void bind(QWidget*,const char* property);
  QWidget* number(const core::DeltaKeyerNumber&,QWidget*);
  QWidget* choice(const char* label,const char* property,QStringList,int initial,
      std::function<int(const Settings&)>,std::function<Patch(int)>,QWidget*);
  QWidget* boolean(const char* label,const char* property,bool Settings::*,std::optional<bool> Patch::*,QWidget*);
  QWidget* color(const char* label,const char* property,core::Color Settings::*,QWidget*);
  QWidget* reference(const char* label,const char* property,std::optional<core::Uuid> Target::*,
      std::optional<std::optional<core::Uuid>> core::EffectProperties::*,QWidget*);
  bool begin();
  bool stream(const core::EffectProperties&);
  void apply(const core::EffectProperties&);
  void preview_color(core::Color,const char* property,core::Color Settings::*,bool rgb_only=false);
  void release_stale_gesture();
  void finish(const core::ActionResult&);
  void refresh_colors();
  void refresh_values();
  void refresh();
  core::EditorServices& editor_;SelectionProvider selected_;
  std::function<void()> changed_,previewed_;std::function<void(QString)> failed_;
  AuthoredControlBindings bindings_;InspectorRefresh refresh_;
  bool active_{},refreshing_{},destroying_{};Entries gesture_start_;
  application::ColorExposureSession picker_sample_;
  EditGesture gesture_{editor_,[this](QString message) {failed_(std::move(message));},
      [this](const core::ActionResult& result) {finish(result);},[this] {gesture_start_.clear();picker_sample_.clear();}};
  std::vector<ColorControl> colors_;
  std::vector<std::function<void(const Entries&)>> updates_;
};
} // namespace vecto::ui::windows
