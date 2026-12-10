#pragma once
#include "blend_mode_popup.hpp"
#include "collapsible_attribute_section.hpp"
#include "compact_appearance_color_control.hpp"
#include "component_animation_controls.hpp"
#include "edit_gesture.hpp"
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
// The controls stay mounted during sampling. Mode-specific rows are an
// intersection of the selected effects' capabilities, not disabled clutter.
class BevelEffectControls final : public QWidget {
 public:
  using SelectionProvider=std::function<std::vector<core::EffectSelection>(core::EffectType)>;
  BevelEffectControls(core::EditorServices& editor,SelectionProvider selected,
      std::function<void()> changed,std::function<void()> previewed,
      std::function<void(QString)> failed,QWidget* parent=nullptr);
  ~BevelEffectControls() override;
  bool gestureActive() const;
  void setEffect(const core::EffectEntry* effect);
 private:
  using S=core::BevelSettings;using P=core::BevelPatch;using Mode=core::BevelMode;
  struct Target {core::EffectSelection selection;core::EffectEntry entry;};
  using Entries=std::vector<Target>;using Predicate=std::function<bool(const S&)>;
  Entries targets() const;
  std::vector<core::AnimationPropertyAddress> addresses(const std::string& name) const;
  void bind(QWidget* field,const char* name);
  static core::EffectProperties properties(const P& patch);
  QWidget* add(QWidget* widget,Predicate predicate={});
  QWidget* row(const char* label,QWidget* field);
  QWidget* pair(QWidget* first,QWidget* second);
  template<class Build> void section(const char* title,Build build,Predicate predicate={}) {
    auto* content=new QWidget(this);auto* outer=layout_;layout_=new QVBoxLayout(content);
    layout_->setContentsMargins(0,2,0,0);layout_->setSpacing(5);layout_->setAlignment(Qt::AlignTop);
    build();layout_=outer;
    auto* fold=new CollapsibleAttributeSection(title,content,this);fold->setExpanded(false);add(fold,std::move(predicate));
  }
#include "bevel_effect_fields.inc"
#include "bevel_effect_profiles.inc"
#include "bevel_effect_setup.inc"
  bool begin();
  bool submit(const std::vector<core::EffectSelection>& selection,const core::EffectProperties& p);
  void stream(const core::EffectProperties& p);
  void apply(const core::EffectProperties& p);
  void finish(const core::ActionResult& result);
  void commit();
  void cancel();
  void refresh_values();
  void refresh();
  core::EditorServices& editor_;SelectionProvider selected_;
  std::function<void()> changed_,previewed_;std::function<void(QString)> failed_;
  QVBoxLayout* layout_{};AuthoredControlBindings bindings_;InspectorRefresh refresh_;
  bool active_{},refreshing_{},destroying_{};
  Entries gesture_start_;
  EditGesture gesture_{editor_,[this](QString message) {failed_(std::move(message));},
      [this](const core::ActionResult& result) {finish(result);},[this] {gesture_start_.clear();}};
  std::vector<std::function<void(const Entries&)>> updates_;
  std::vector<std::pair<QWidget*,Predicate>> visibility_;
  std::array<SplineProfileEditor*,3> profiles_{};
  std::vector<CompactAppearanceColorControl*> colors_;
};
} // namespace vecto::ui::windows
