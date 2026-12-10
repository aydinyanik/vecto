#include "recursive_repeat_controls.hpp"
#include "attribute_group_header.hpp"
#include "mixed_value_widgets.hpp"
#include "property_reset.hpp"
#include "../numeric_field.hpp"
#include "../numeric_field_factory.hpp"
#include "vecto/core/effect_animation.hpp"
#include <QtCore/QSignalBlocker>
#include <QtCore/QScopedValueRollback>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QLabel>
#include <QtWidgets/QVBoxLayout>
#include <algorithm>
#include <cmath>

namespace vecto::ui::windows {
namespace {
QString text(std::string_view value) { return QString::fromUtf8(value.data(),qsizetype(value.size())); }
}
RecursiveRepeatControls::RecursiveRepeatControls(core::EditorServices& editor, SelectionProvider selected,
    std::function<void()> changed, std::function<void()> previewed, std::function<void(QString)> failed, QWidget* parent)
    : QWidget(parent), editor_(editor), selected_(std::move(selected)), changed_(std::move(changed)),
      previewed_(std::move(previewed)), failed_(std::move(failed)) {
  setObjectName("RecursiveRepeatControls"); setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Maximum);
  layout_ = new QVBoxLayout(this); layout_->setContentsMargins(0,0,0,0); layout_->setSpacing(5);
  layout_->setAlignment(Qt::AlignTop); setup(); hide();
}
RecursiveRepeatControls::~RecursiveRepeatControls() {
  if (gesture_ && editor_.session.transaction_active()) (void)editor_.session.cancel_transaction();
}
bool RecursiveRepeatControls::gestureActive() const { return static_cast<bool>(gesture_); }
void RecursiveRepeatControls::setEffect(const core::EffectEntry* effect) {
  if (gesture_ && editor_.session.transaction_active()) return;
  active_ = effect && effect->type == core::EffectType::recursive_repeat;
  setVisible(active_); if (active_) refresh();
}
auto RecursiveRepeatControls::targets() const -> Entries {
  Entries result;
  for (const auto& target : gesture_ ? gesture_.effects() : selected_(core::EffectType::recursive_repeat)) {
    const auto* effects = editor_.session.displayed_document().effects.effect_entries(target.definition, target.effect);
    if (!effects) continue;
    const auto found = std::ranges::find(*effects,target.effect,&core::EffectEntry::id);
    if (found != effects->end() && found->type == core::EffectType::recursive_repeat) result.push_back({target,*found});
  }
  return result;
}
void RecursiveRepeatControls::bind(QWidget* field, const std::string& name) {
  bindings_.leading(editor_,field,{.animatable=true,.addresses=[this,name] {
    std::vector<core::AnimationPropertyAddress> result;
    for (const auto& t : targets()) result.push_back({t.selection.definition,core::effect_animation_property(t.selection.effect,name)});
    return result;
  }},[this] { refresh(); changed_(); },failed_,this);
}
QWidget* RecursiveRepeatControls::control(const core::RecursiveProperty& p) {
  const auto mixed = [&p](const Entries& entries) {
    const auto first = p.read(entries.front().entry.recursive_repeat);
    return std::ranges::any_of(entries,[&](const auto& t) { return p.read(t.entry.recursive_repeat) != first; });
  };
  if (!p.choices.empty()) {
    auto* field = new QComboBox(this);
    for (const auto choice : p.choices) field->addItem(text(choice));
    field->setObjectName(text(p.id)); field->setAccessibleName(text(p.label));
    field->setPlaceholderText(QString(QChar(0x2014))); bind(field,std::string(p.id));
    if (p.id == "recursive_repeat.order") field->setToolTip("Opening order and brightness-ramp direction. Returning to Original reverses the opening order.");
    updates_.push_back([field,&p,mixed](const Entries& entries) {
      const bool is_mixed = mixed(entries); const QSignalBlocker blocker(field);
      field->setProperty("vectoMixed",is_mixed); field->setCurrentIndex(is_mixed ? -1 : int(p.read(entries.front().entry.recursive_repeat)));
    });
    connect(field,qOverload<int>(&QComboBox::currentIndexChanged),this,[this,&p](int value) { if (value >= 0) edit(p,value,false); });
    bind_property_default(field,int(p.default_value),[this,&p](int value) { edit(p,value,false); });
    auto* row = new QWidget(this); auto* layout = new QHBoxLayout(row); layout->setContentsMargins(0,0,0,0);
    auto* label = new QLabel(text(p.label),row); label->setBuddy(field);
    layout->addWidget(label); layout->addWidget(field,1); return row;
  }
  auto* wrapper = ui::make_numeric_field(text(p.label),p.default_value*p.display_scale,
      {.object_name=text(p.id),.accessible_name=QStringLiteral("Recursive Repeat ")+text(p.label),
       .minimum=p.minimum*p.display_scale,.maximum=p.maximum*p.display_scale,.decimals=p.integral ? 0 : 2,
       .step=1,.fine=p.integral ? std::optional<double>{1.} : std::nullopt},this);
  auto* field = wrapper->editor(); if (p.display_scale == 100) field->setSuffix("%");
  if (p.id == "recursive_repeat.brightness") field->setSuffix(" EV");
  if (p.id == "recursive_repeat.progress") field->setToolTip("0% Original → 100% Recursive. Zero preserves the exact input artwork.");
  else if (p.id == "recursive_repeat.brightness") field->setToolTip("Exposure stops per camera-relative level: negative darkens farther repeats, positive brightens them. Travel carries the light with the camera; Order reverses the ramp.");
  else if (p.id == "recursive_repeat.spiral_twist") field->setToolTip("Continuous winding between levels, independent of Turn per Level.");
  else if (p.field == core::RecursiveFieldSampling::repeat) field->setToolTip("Fields sample fixed source-space anchors, one per repeat.");
  bind(field,std::string(p.id));
  updates_.push_back([field,&p,mixed](const Entries& entries) {
    set_numeric_mixed(*field,mixed(entries),p.read(entries.front().entry.recursive_repeat)*p.display_scale);
  });
  connect(field,qOverload<double>(&QDoubleSpinBox::valueChanged),this,[this,&p](double value) {
    value /= p.display_scale; edit(p,p.integral ? std::round(value) : value,true);
  });
  connect(field,&QDoubleSpinBox::editingFinished,this,[this] { gesture_.commit(); });
  field->setEditingCanceledCallback([this] { gesture_.cancel(); }); return wrapper;
}
void RecursiveRepeatControls::setup() {
  const auto properties = core::recursive_properties();
  for (std::size_t i=0; i<properties.size(); ++i) {
    const auto* p = &properties[i];
    // The shared FX page title names the first (Repetition) section.
    if (i == 0 ? p->section != core::RecursiveSection::repetition : p->section != properties[i-1].section) {
      const auto label = p->section == core::RecursiveSection::repetition ? "Repetition" :
          p->section == core::RecursiveSection::portal ? "Portal" : "Transition · Original → Recursive";
      layout_->addWidget(new AttributeGroupTitle(QString::fromUtf8(label),this));
    }
    auto* widget = control(*p);
    if (p->id.ends_with("_x") && i+1 < properties.size()) {
      auto* pair = new QWidget(this); auto* layout = new QHBoxLayout(pair);
      layout->setContentsMargins(0,0,0,0); layout->setSpacing(5);
      layout->addWidget(widget,1); layout->addWidget(control(properties[++i]),1); widget = pair;
    }
    layout_->addWidget(widget); visibility_.push_back({widget,p});
  }
}
void RecursiveRepeatControls::edit(const core::RecursiveProperty& property, double value, bool streaming) {
  if (refreshing_) return;
  if (!streaming && gesture_) gesture_.commit();
  core::EffectProperties patch; property.patch(patch.recursive_repeat.emplace(),std::clamp(value,property.minimum,property.maximum));
  if (gesture_.begin_effects("Edit Recursive Repeat",[this] { return targets(); }) && gesture_.submit_effects(patch)) {
    if (streaming) previewed_(); else gesture_.commit();
  }
}
void RecursiveRepeatControls::finish(const core::ActionResult& result) {
  refresh(); if (!result.ok) failed_(QString::fromStdString(result.message)); else changed_();
}
void RecursiveRepeatControls::refresh_values() {
  if (gesture_) return;
  const auto entries = targets(); if (entries.empty()) return;
  const QScopedValueRollback guard(refreshing_,true);
  for (const auto& update : updates_) update(entries);
  for (const auto& [widget,p] : visibility_)
    widget->setVisible(std::ranges::any_of(entries,[&](const auto& t) { return core::recursive_property_visible(*p,t.entry.recursive_repeat); }));
  bindings_.refresh();
}
void RecursiveRepeatControls::refresh() {
  if (!active_ || gesture_) return;
  const QScopedValueRollback guard(refreshing_,true); std::vector<std::string> structure;
  for (const auto& t : targets()) { structure.push_back(t.selection.definition.text()); structure.push_back(t.selection.effect.text()); }
  if (!refresh_.update(editor_,{},std::move(structure),true)) refresh_.bind_sampled([this] { refresh_values(); });
}
} // namespace vecto::ui::windows
