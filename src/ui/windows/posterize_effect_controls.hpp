#pragma once
#include "component_animation_controls.hpp"
#include "edit_gesture.hpp"
#include "inspector_refresh.hpp"
#include "mixed_value_widgets.hpp"
#include "../numeric_field_factory.hpp"
#include "vecto/core/effect_animation.hpp"
#include <QtWidgets/QComboBox>
#include <QtWidgets/QVBoxLayout>
#include <QtWidgets/QWidget>

namespace vecto::ui::windows {
// Posterize: Channels mode, the level count(s) it uses and Smooth Levels. Rows of
// a Channels mode show while any selected effect uses that mode; edits apply to
// every selected Posterize, so dormant level counts stay authored for later.
class PosterizeEffectControls final : public QWidget {
 public:
  using SelectionProvider=std::function<std::vector<core::EffectSelection>(core::EffectType)>;
  PosterizeEffectControls(core::EditorServices& editor,SelectionProvider selected,
      std::function<void()> changed,std::function<void()> previewed,std::function<void(QString)> failed,QWidget* parent=nullptr);
  ~PosterizeEffectControls() override;
  bool gestureActive() const;
  void setEffect(const core::EffectEntry* effect);
 private:
  using S=core::PosterizeSettings;using P=core::PosterizePatch;
  struct Target {core::EffectSelection selection;S settings;};
  using Entries=std::vector<Target>;
  Entries targets() const;
  std::vector<core::AnimationPropertyAddress> addresses(std::string_view name) const;
  void bind(QWidget* field,const char* name);
  static core::EffectProperties properties(const P& patch);
  void add(QWidget* widget,core::PosterizeChannels mode);
  QWidget* number(const char* label,const char* name,double S::* member,std::optional<double> P::* edit,const char* tip);
  bool begin();
  bool stream(const core::EffectProperties& p);
  void apply(const core::EffectProperties& p);
  void finish(const core::ActionResult& result);
  void refresh_values();void refresh();
  core::EditorServices& editor_;SelectionProvider selected_;
  std::function<void()> changed_,previewed_;std::function<void(QString)> failed_;
  QVBoxLayout* layout_{};AuthoredControlBindings bindings_;InspectorRefresh refresh_;
  bool active_{},refreshing_{},destroying_{};Entries gesture_start_;
  EditGesture gesture_{editor_,[this](QString message) {failed_(std::move(message));},
      [this](const core::ActionResult& result) {finish(result);},[this] {gesture_start_.clear();}};
  std::vector<std::function<void(const Entries&)>> updates_;
  std::vector<std::pair<QWidget*,core::PosterizeChannels>> mode_rows_;
};
} // namespace vecto::ui::windows
