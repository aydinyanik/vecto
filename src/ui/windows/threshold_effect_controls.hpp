#pragma once
#include "component_animation_controls.hpp"
#include "compact_appearance_color_control.hpp"
#include "mixed_value_widgets.hpp"
#include <QtWidgets/QComboBox>
#include <QtCore/QSignalBlocker>
#include "edit_gesture.hpp"
#include "inspector_refresh.hpp"
#include "vecto/core/threshold.hpp"
#include <QtWidgets/QVBoxLayout>
#include <QtWidgets/QWidget>

namespace vecto::ui::windows {
class ThresholdEffectControls final : public QWidget {
 public:
  using SelectionProvider = std::function<std::vector<core::EffectSelection>(core::EffectType)>;
  ThresholdEffectControls(core::EditorServices& editor, SelectionProvider selected,
      std::function<void()> changed, std::function<void()> previewed, std::function<void(QString)> failed,
      QWidget* parent = nullptr);
  ~ThresholdEffectControls() override;
  bool gestureActive() const;
  void setEffect(const core::EffectEntry* effect);
 private:
  using S = core::ThresholdSettings;
  using P = core::ThresholdPatch;
  struct Target { core::EffectSelection selection; S settings; };
  using Entries = std::vector<Target>;
  Entries targets() const;
  std::vector<core::AnimationPropertyAddress> addresses(std::string_view name) const;
  void bind(QWidget* field, const char* name);
  static core::EffectProperties properties(const P& patch);
  void add(QWidget* widget, std::function<bool(const S&)> visible = {});
  QWidget* row(const char* label, QWidget* control);
  QWidget* color(const char* label, const char* name, core::Color S::*member);
  void preview_color(const std::string& id, core::Color S::*member, core::Color value, bool rgb_only);
  template<class T, std::size_t N>
  QWidget* combo(const char* label, const char* name, T S::*member, std::optional<T> P::*edit,
      const std::array<std::string_view,N>& choices) {
    auto* field = new QComboBox(this);
    for(const auto choice:choices) field->addItem(QString::fromUtf8(choice.data(),qsizetype(choice.size())));
    field->setAccessibleName(QStringLiteral("Threshold ")+label);
    field->setPlaceholderText(QString(QChar(0x2014))); bind(field,name);
    updates_.push_back([field,member](const Entries& entries) {
      const auto first=entries.front().settings.*member;
      const bool mixed=std::ranges::any_of(entries,[&](const auto& t){return t.settings.*member!=first;});
      const QSignalBlocker blocker(field);field->setProperty("vectoMixed",mixed);field->setCurrentIndex(mixed?-1:int(first));
    });
    connect(field,qOverload<int>(&QComboBox::currentIndexChanged),this,[this,edit](int v){
      if(refreshing_||v<0) return; P p;p.*edit=static_cast<T>(v);apply(properties(p));
    });
    bind_property_default(field,S{}.*member,[this,edit](T v){P p;p.*edit=v;apply(properties(p));});
    return row(label,field);
  }
  QWidget* number(const char* label, const char* name, double S::* member, std::optional<double> P::* edit);
  bool begin();
  bool stream(const core::EffectProperties& p);
  void apply(const core::EffectProperties& p);
  void finish(const core::ActionResult& result);
  void refresh_values();
  void refresh();
  core::EditorServices& editor_;
  SelectionProvider selected_;
  std::function<void()> changed_, previewed_;
  std::function<void(QString)> failed_;
  QVBoxLayout* layout_{};
  AuthoredControlBindings bindings_;
  InspectorRefresh refresh_;
  bool active_{}, refreshing_{}, destroying_{};
  Entries gesture_start_;
  application::ColorExposureSession picker_sample_;
  EditGesture gesture_{editor_, [this](QString message) { failed_(std::move(message)); },
      [this](const core::ActionResult& result) { finish(result); }, [this] { gesture_start_.clear(); picker_sample_.clear(); }};
  std::vector<std::function<void(const Entries&)>> updates_;
  std::vector<std::pair<QWidget*, std::function<bool(const S&)>>> visibility_;
  std::vector<CompactAppearanceColorControl*> colors_;
};
} // namespace vecto::ui::windows
