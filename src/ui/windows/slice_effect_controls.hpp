#pragma once
#include "component_animation_controls.hpp"
#include "edit_gesture.hpp"
#include "inspector_refresh.hpp"
#include "mixed_value_widgets.hpp"
#include "property_reset.hpp"
#include "../numeric_field.hpp"
#include "../numeric_field_factory.hpp"
#include "vecto/core/effect_animation.hpp"
#include <cmath>
#include <QtCore/QString>
#include <QtWidgets/QVBoxLayout>
#include <QtWidgets/QWidget>

namespace vecto::ui::windows {
// Controls remain mounted during playback; mode and constraint changes only
// update visibility. The shared authored bindings own keying and field feedback.
class SliceEffectControls final : public QWidget {
 public:
  using SelectionProvider=std::function<std::vector<core::EffectSelection>(core::EffectType)>;
  SliceEffectControls(core::EditorServices& editor, SelectionProvider selected,
      std::function<void()> changed, std::function<void()> previewed,
      std::function<void(QString)> failed, QWidget* parent=nullptr);
  ~SliceEffectControls() override;
  bool gestureActive() const;
  void setEffect(const core::EffectEntry* effect);
 private:
  using S=core::SliceSettings; using P=core::SlicePatch; using Mode=core::SliceMode;
  struct Target {core::EffectSelection selection; core::EffectEntry entry;};
  using Entries=std::vector<Target>;
  using Predicate=std::function<bool(const S&)>;
  Entries targets() const;
  void bind(QWidget* field,const std::string& name);
  static core::EffectProperties properties(const P& patch);
  QWidget* add(QWidget* widget,Predicate predicate={});
  QWidget* row(const char* label,QWidget* field);
  QWidget* pair(QWidget* x,QWidget* y,bool constrained=false);
#include "slice_effect_fields.inc"
  void setup();
  bool begin();
  bool submit(const core::EffectProperties& p);
  void stream(const core::EffectProperties& p);
  void apply(const core::EffectProperties& p);
  void finish(const core::ActionResult& result);
  void commit();
  void cancel();
  void refresh_values();
  void refresh();
  core::EditorServices& editor_;
  SelectionProvider selected_;
  std::function<void()> changed_,previewed_;
  std::function<void(QString)> failed_;
  QVBoxLayout* layout_{};
  AuthoredControlBindings bindings_;
  InspectorRefresh refresh_;
  bool active_{},refreshing_{};
  EditGesture gesture_{editor_,[this](QString message) {failed_(std::move(message));},
      [this](const core::ActionResult& result) {finish(result);}};
  std::vector<std::function<void(const Entries&)>> updates_;
  std::vector<std::pair<QWidget*,Predicate>> visibility_;
};
} // namespace vecto::ui::windows
