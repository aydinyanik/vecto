#pragma once
#include "component_animation_controls.hpp"
#include "edit_gesture.hpp"
#include "compact_appearance_color_control.hpp"
#include "vecto/core/editor_types.hpp"
#include "vecto/core/effect_animation.hpp"
#include <QtCore/QChar>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QDoubleSpinBox>
#include <QtCore/QPointer>
#include <QtWidgets/QPushButton>
#include <QtCore/QSignalBlocker>
#include <QtCore/QString>
#include <QtCore/QStringList>
#include <QtWidgets/QVBoxLayout>
#include <QtWidgets/QWidget>

namespace vecto::ui::windows {
// Two compact filter inspectors share the existing authored-field transaction
// path; palette editing remains exclusively in the Color Palette inspector.
class DitherEffectControls final : public QWidget {
 public:
  using SelectionProvider = std::function<std::vector<core::EffectSelection>(core::EffectType)>;
  DitherEffectControls(core::EditorServices& editor, SelectionProvider selected,
      std::function<void()> changed, std::function<void()> previewed,
      std::function<void(QString)> failed, QWidget* parent = nullptr);
  ~DitherEffectControls() override;
  bool gestureActive() const;
  void setEffect(const core::EffectEntry* effect);
 private:
  using D = core::DitherSettings; using DP = core::DitherPatch;
  using P = core::PaletteSettings; using PP = core::PalettePatch;
  struct Target { core::EffectSelection selection; core::EffectEntry entry; };
  using Entries = std::vector<Target>;
  template<class S> static const S& settings(const core::EffectEntry& e) {
    if constexpr (std::is_same_v<S,D>) return e.dither; else return e.palette;
  }
  template<class S> static std::string field_name(const char* name) {
    return std::string(std::is_same_v<S,D> ? "dither." : "palette.")+name;
  }
  template<class Patch> static core::EffectProperties properties(const Patch& patch) {
    core::EffectProperties p;
    if constexpr (std::is_same_v<Patch,DP>) p.dither = patch; else p.palette = patch;
    return p;
  }
  Entries targets() const;
  auto addresses(const std::string& name) const {
    std::vector<core::AnimationPropertyAddress> result;
    for (const auto& t : targets()) result.push_back({t.selection.definition,
        core::effect_animation_property(t.selection.effect,name)});
    return result;
  }
  void bind(QWidget* field, std::string name);
  QWidget* row(const char* label, QWidget* field, bool palette = false);
  template<class S, class T, class Patch>
  ui::ScrubbableDoubleSpinBox* number(const char* label, const char* name,
      T S::* member, std::optional<T> Patch::* edit, double low, double high,
      double step = 1, double factor = 1) {
    auto* field = new ui::ScrubbableDoubleSpinBox(this);
    field->setObjectName(QString::fromStdString(field_name<S>(name)));
    field->setAccessibleName(label); field->setFieldLabel(label); field->setRange(low*factor,high*factor);
    field->setDefaultValue(double(S{}.*member)*factor);
    field->setDecimals(std::is_integral_v<T> ? 0 : 2); field->setSingleStep(step);
    field->setScrubStep(step); field->setScrubModifierSteps(step/10,step*10);
    if (factor == 100) field->setSuffix("%");
    bind(field,field_name<S>(name));
    updates_.push_back([field,member,factor](const Entries& entries) {
      const auto first = settings<S>(entries.front().entry).*member;
      const bool mixed = std::ranges::any_of(entries,[&](const auto& t) { return settings<S>(t.entry).*member != first; });
      set_numeric_mixed(*field,mixed,double(first)*factor);
    });
    connect(field,qOverload<double>(&QDoubleSpinBox::valueChanged),this,[this,field,edit,factor](double value) {
      if (refreshing_) return;
      if (number_gesture_ && number_gesture_!=field) commit();
      number_gesture_=field;
      Patch p; p.*edit = static_cast<T>(value/factor); stream(properties(p));
    });
    connect(field,&QDoubleSpinBox::editingFinished,this,[this,field] { if (number_gesture_==field) commit(); });
    field->setEditingCanceledCallback([this,field] { if (number_gesture_==field) cancel(); }); return field;
  }
  template<class T>
  QComboBox* combo(const char* label, const char* name, T D::* member,
      std::optional<T> DP::* edit, QStringList choices) {
    auto* field = new QComboBox(this); field->addItems(choices);
    field->setObjectName(QString::fromStdString(field_name<D>(name)));
    field->setAccessibleName(label); field->setPlaceholderText(QString(QChar(0x2014)));
    bind(field,field_name<D>(name));
    updates_.push_back([field,member](const Entries& entries) {
      const auto first = entries.front().entry.dither.*member;
      const bool mixed = std::ranges::any_of(entries,[&](const auto& t) { return t.entry.dither.*member != first; });
      const QSignalBlocker blocker(field); field->setProperty("vectoMixed",mixed);
      field->setCurrentIndex(mixed ? -1 : int(first));
    });
    connect(field,qOverload<int>(&QComboBox::currentIndexChanged),this,[this,edit](int value) {
      if (refreshing_ || value < 0) return;
      DP p; p.*edit = static_cast<T>(value); apply(properties(p));
    });
    bind_property_default(field,D{}.*member,[this,edit](T value) { DP p; p.*edit=value; apply(properties(p)); });
    return field;
  }
  void when(QWidget* row, std::function<bool(const core::EffectEntry&)> visible);
#include "dither_effect_setup.inc"
#include "dither_effect_editing.inc"
  core::EditorServices& editor_;
  SelectionProvider selected_;
  std::function<void()> changed_,previewed_;
  std::function<void(QString)> failed_;
  core::EffectType type_{core::EffectType::unknown};
  AuthoredControlBindings bindings_;
  QWidget *dither_{},*palette_{},*advanced_{};
  QVBoxLayout *dither_layout_{},*palette_layout_{};
  QComboBox* source_{};
  QPushButton* add_source_{};
  void cancel_palette_preview();
  bool palette_preview_{};
  bool refreshing_{};
  QPointer<ui::ScrubbableDoubleSpinBox> number_gesture_;
  Entries gesture_start_;
  EditGesture gesture_{editor_,[this](QString message) { failed_(std::move(message)); },
      [this](const core::ActionResult& result) { finish(result); },
      [this] { number_gesture_.clear(); gesture_start_.clear(); }};
  std::vector<std::function<void(const Entries&)>> updates_, color_updates_;
  std::vector<std::pair<QWidget*,std::function<bool(const core::EffectEntry&)>>> visibility_;
  std::vector<CompactAppearanceColorControl*> colors_;
};
}
