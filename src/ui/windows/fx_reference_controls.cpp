#include "fx_reference_controls.hpp"
#include "fx_source_picker.hpp"
#include <QtWidgets/QLabel>
#include "attribute_help.hpp"
#include "vecto/core/effect_animation.hpp"
#include "vecto/core/effect_commands.hpp"

namespace vecto::ui::windows {
FxReferenceControls::FxReferenceControls(core::EditorServices& editor, SelectionProvider selected,
    std::function<void()> changed, std::function<void()> previewed, std::function<void(QString)> failed, QWidget* parent)
    : QWidget(parent), editor_(editor), selected_(std::move(selected)), changed_(std::move(changed)),
      previewed_(std::move(previewed)), failed_(std::move(failed)) {
  setObjectName("FxReferenceControls"); setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Maximum);
  layout_ = new QVBoxLayout(this);
  layout_->setContentsMargins(0,0,0,0); layout_->setSpacing(5); layout_->setAlignment(Qt::AlignTop);
  const auto row = [this](const QString& label, QWidget* field) {
    auto* wrapper = new QWidget(this); auto* layout = new QHBoxLayout(wrapper);
    layout->setContentsMargins(0,0,0,0); layout->setSpacing(5);
    auto* caption = new QLabel(label,wrapper); caption->setBuddy(field);
    layout->addWidget(caption); layout->addWidget(field,1); layout_->addWidget(wrapper);
  };
  auto* source = make_fx_source_picker(editor_,this,"fx_reference.source","FX Filter / Group Output",
      &core::EffectProperties::fx_reference_source,[this](const auto& p) { apply(p); });
  bind(source,"fx_reference.source"); row("Source",source);
  updates_.push_back([source](const Entries& entries) {
    const auto first = entries.front().source;
    source->setReference(first);
    source->setMixed(std::ranges::any_of(entries,[&](const auto& t) { return t.source != first; }));
  });
  hide();
}
FxReferenceControls::~FxReferenceControls() {
  destroying_ = true;
  if (gesture_ && editor_.session.transaction_active()) (void)editor_.session.cancel_transaction();
}
bool FxReferenceControls::gestureActive() const { return static_cast<bool>(gesture_); }
void FxReferenceControls::setEffect(const core::EffectEntry* effect) {
  if (gestureActive() && editor_.session.transaction_active()) return;
  active_ = effect && effect->type == core::EffectType::fx_reference;
  setVisible(active_); if (active_) refresh();
}
auto FxReferenceControls::targets() const -> Entries {
  Entries result;
  for (const auto& t : gesture_ ? gesture_.effects() : selected_(core::EffectType::fx_reference)) {
    if (std::ranges::any_of(result, [&](const auto& value) { return value.selection == t; })) continue;
    const auto* entries = editor_.session.displayed_document().effects.effect_entries(t.definition, t.effect);
    if (!entries) continue;
    const auto found = std::ranges::find(*entries, t.effect, &core::EffectEntry::id);
    if (found != entries->end() && found->type == core::EffectType::fx_reference) result.push_back({t, found->fx_reference_source});
  }
  return result;
}
std::vector<core::AnimationPropertyAddress> FxReferenceControls::addresses(std::string_view property) const {
  std::vector<core::AnimationPropertyAddress> result;
  for (const auto& t : targets()) result.push_back({t.selection.definition, core::effect_animation_property(t.selection.effect, property)});
  return result;
}
void FxReferenceControls::bind(QWidget* field, const std::string& property) {
  field->setObjectName(QString::fromStdString(property));
  bindings_.leading(editor_, field, {.animatable = true, .addresses = [this,property] { return addresses(property); },
      .property = property}, [this] { refresh(); changed_(); }, failed_, this);
  bind_attribute_help(field,QStringLiteral("effect.item.") + QString::fromStdString(property));
}
void FxReferenceControls::apply(const core::EffectProperties& properties) {
  if (refreshing_) return;
  if (gesture_) gesture_.commit();
  if (!gesture_.begin_effects("Edit FX Reference",[this]() -> const Entries& { return gesture_start_ = targets(); })) return;
  if (gesture_.check(editor_.effects.set_effect_properties(gesture_.effects(),properties))) gesture_.commit();
}
void FxReferenceControls::finish(const core::ActionResult& result) {
  if (destroying_) return;
  refresh(); if (!result.ok) failed_(QString::fromStdString(result.message)); else changed_();
}
void FxReferenceControls::refresh_values() {
  if (gestureActive()) return;
  const auto entries = targets(); if (entries.empty()) return;
  for (const auto& update : updates_) update(entries);
  bindings_.refresh();
}
void FxReferenceControls::refresh() {
  if (!active_ || gestureActive()) return;
  refreshing_ = true; std::vector<std::string> structure;
  for (const auto& t : targets()) { structure.push_back(t.selection.definition.text()); structure.push_back(t.selection.effect.text()); }
  if (!refresh_.update(editor_, {}, std::move(structure), true)) refresh_.bind_sampled([this] { refresh_values(); });
  refreshing_ = false;
}
} // namespace vecto::ui::windows
