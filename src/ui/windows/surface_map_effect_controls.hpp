#pragma once
#include "component_animation_controls.hpp"
#include "edit_gesture.hpp"
#include "inspector_refresh.hpp"
#include "mixed_value_widgets.hpp"
#include "spline_profile_editor.hpp"
#include "../numeric_field_factory.hpp"
#include "vecto/core/effect_animation.hpp"
#include "vecto/core/reference_animation.hpp"
#include <QtCore/QChar>
#include <QtWidgets/QComboBox>
#include <QtCore/QSignalBlocker>
#include <QtCore/QString>
#include <QtCore/QStringList>
#include <QtWidgets/QVBoxLayout>
#include <QtWidgets/QWidget>

namespace vecto::ui::windows {
class SurfaceMapEffectControls final : public QWidget {
 public:
  using SelectionProvider=std::function<std::vector<core::EffectSelection>(core::EffectType)>;
  SurfaceMapEffectControls(core::EditorServices& editor,SelectionProvider selected,
      std::function<void()> changed,std::function<void()> previewed,std::function<void(QString)> failed,QWidget* parent=nullptr);
  ~SurfaceMapEffectControls() override;
  bool gestureActive() const;
  void setEffect(const core::EffectEntry* effect);
 private:
  using S=core::SurfaceMapSettings;using P=core::SurfaceMapPatch;
  struct Target {core::EffectSelection selection;S settings;std::optional<core::Uuid> source,reflection;};
  using Entries=std::vector<Target>;
  Entries targets() const;
  std::vector<core::AnimationPropertyAddress> addresses(std::string_view name) const;
  std::vector<core::AnimationPropertyAddress> point_addresses() const;
  void bind(QWidget* field,const char* name);
  static core::EffectProperties properties(const P& patch);
  void add(QWidget* widget,std::function<bool(const S&)> predicate={});
  QWidget* row(const char* label,QWidget* field);
  QWidget* pair(const char* label,QWidget* x,QWidget* y);
  QWidget* number(const char* label,const char* name,double S::* member,std::optional<double> P::* edit,double low,double high,double step);
  QWidget* check(const char* label,const char* name,bool S::* member,std::optional<bool> P::* edit);
  QWidget* source_picker(bool reflection);
  void setup_response();
  template<class T> QWidget* combo(const char* label,const char* name,T S::* member,std::optional<T> P::* edit,const QStringList& choices) {
    auto* field=new QComboBox(this);field->addItems(choices);field->setAccessibleName(label);
    field->setPlaceholderText(QString(QChar(0x2014)));bind(field,name);
    updates_.push_back([field,member](const Entries& entries) {
      const auto first=entries.front().settings.*member;
      const bool mixed=std::ranges::any_of(entries,[&](const auto& t) {return t.settings.*member!=first;});
      const QSignalBlocker blocker(field);field->setProperty("vectoMixed",mixed);field->setCurrentIndex(mixed?-1:int(first));
    });
    connect(field,qOverload<int>(&QComboBox::currentIndexChanged),this,[this,edit](int value) {
      if (refreshing_ || value<0) return;P p;p.*edit=static_cast<T>(value);apply(properties(p));
    });
    bind_property_default(field,S{}.*member,[this,edit](T value) {P p;p.*edit=value;apply(properties(p));});return row(label,field);
  }
  bool begin();
  bool stream(const core::EffectProperties& p);
  void apply(const core::EffectProperties& p);
  void finish(const core::ActionResult& result);
  void commit();void cancel();void refresh_values();void refresh();
  core::EditorServices& editor_;SelectionProvider selected_;
  std::function<void()> changed_,previewed_;std::function<void(QString)> failed_;
  QVBoxLayout* layout_{};AuthoredControlBindings bindings_;InspectorRefresh refresh_;
  bool active_{},refreshing_{},destroying_{};Entries gesture_start_;
  EditGesture gesture_{editor_,[this](QString message) {failed_(std::move(message));},
      [this](const core::ActionResult& result) {finish(result);},[this] {gesture_start_.clear();}};
  std::vector<std::function<void(const Entries&)>> updates_;
  std::vector<std::pair<QWidget*,std::function<bool(const S&)>>> visibility_;
  SplineProfileEditor* response_{};
};
} // namespace vecto::ui::windows
