#include "delta_keyer_controls.hpp"
#include "vecto/core/color_commands.hpp"
#include "vecto/core/effect_animation.hpp"
#include "vecto/core/effect_commands.hpp"

namespace vecto::ui::windows {
DeltaKeyerControls::~DeltaKeyerControls() {
  destroying_=true;for (const auto& color:colors_) color.control->cancelEditing();
  if (gesture_ && editor_.session.transaction_active()) (void)editor_.session.cancel_transaction();
}
bool DeltaKeyerControls::gestureActive() const {return static_cast<bool>(gesture_);}
void DeltaKeyerControls::setEffect(const core::EffectEntry* effect) {
  release_stale_gesture();if (gestureActive() && editor_.session.transaction_active()) return;
  active_=effect && effect->type==core::EffectType::delta_keyer;setVisible(active_);if (active_) refresh();
}
auto DeltaKeyerControls::targets() const -> Entries {
  Entries result;
  for (const auto& selection:gesture_?gesture_.effects():selected_(core::EffectType::delta_keyer)) {
    if (std::ranges::any_of(result,[&](const auto& t) {return t.selection==selection;})) continue;
    const auto* entries=editor_.session.displayed_document().effects.effect_entries(selection.definition, selection.effect);if (!entries) continue;
    const auto found=std::ranges::find(*entries,selection.effect,&core::EffectEntry::id);
    if (found!=entries->end() && found->type==core::EffectType::delta_keyer)
      result.push_back({selection,found->delta_keyer,found->keyer_clean_plate,found->keyer_solid_source,found->keyer_garbage_source});
  }return result;
}
std::vector<core::AnimationPropertyAddress> DeltaKeyerControls::addresses(std::string_view name) const {
  std::vector<core::AnimationPropertyAddress> result;
  if (active_) for (const auto& t:targets()) result.push_back({t.selection.definition,core::effect_animation_property(t.selection.effect,name)});
  return result;
}
QWidget* DeltaKeyerControls::color(const char* label,const char* property,core::Color Settings::*member,QWidget* parent) {
  auto* control=new CompactAppearanceColorControl(label,false,
      {[this] {return begin();},[this,property,member](core::Color value) {preview_color(value,property,member);},
       [this] {gesture_.commit();},[this] {gesture_.cancel();},{},{}},parent,Settings{}.*member,true);
  colors_.push_back({control,property,member});control->setObjectName(property);control->setStableSamplingSource(true);
  control->setEffectInputSampling([this] {
    std::vector<core::EffectSelection> effects;for (const auto& t:targets()) effects.push_back(t.selection);return effects;
  });
  control->setToolTip("Click to edit, or drag to sample the artwork before this keyer. Swatch alpha is ignored; sampling preserves its authored value.");
  control->configureAnimation(editor_,[this,property] {return addresses(property);},[this] {refresh();changed_();},failed_);
  control->setPickerSamplingCallbacks([this,property] {picker_sample_.begin(editor_,addresses(property));},[this] {
    const auto result=picker_sample_.preview(editor_,0.0);picker_sample_.clear();
    if (!gesture_.check(result)) return;refresh_colors();previewed_();
  });
  control->setSamplePreview([this,property,member](core::Color value) {preview_color(value,property,member,true);});return control;
}
void DeltaKeyerControls::preview_color(core::Color value,const char* property,core::Color Settings::*member,bool rgb_only) {
  if (!begin()) return;std::vector<core::AnimationSample> values;
  for (const auto& t:targets()) {
    if (rgb_only) value.alpha=(t.settings.*member).alpha;
    values.push_back({{},t.selection.definition,core::effect_animation_property(t.selection.effect,property),value});
  }
  if (!gesture_.check(editor_.colors.edit_color_values(values,"Edit Delta Keyer Color"))) return;
  refresh_colors();previewed_();
}
void DeltaKeyerControls::release_stale_gesture() {
  if (!gesture_.stale()) return;
  gesture_.release();gesture_start_.clear();picker_sample_.clear();for (const auto& c:colors_) c.control->cancelEditing();
}
bool DeltaKeyerControls::begin() {
  release_stale_gesture();return gesture_.begin_effects("Edit Delta Keyer",[this]() -> const Entries& {return gesture_start_=targets();});
}
bool DeltaKeyerControls::stream(const core::EffectProperties& properties) {
  if (refreshing_ || !begin() || !gesture_.check(editor_.effects.set_effect_properties(gesture_.effects(),properties))) return false;
  previewed_();return true;
}
void DeltaKeyerControls::apply(const core::EffectProperties& properties) {
  if (refreshing_) return;if (gesture_) gesture_.commit();if (stream(properties)) gesture_.commit();
}
void DeltaKeyerControls::finish(const core::ActionResult& result) {
  if (destroying_) return;refresh();if (!result.ok) failed_(QString::fromStdString(result.message));else changed_();
}
void DeltaKeyerControls::refresh_colors() {
  const auto entries=targets();if (entries.empty()) return;
  for (const auto& c:colors_) {
    const auto first=entries.front().settings.*c.member;c.control->setColor(first);
    c.control->setMixedColor(std::ranges::any_of(entries,[&](const auto& t) {return t.settings.*c.member!=first;}));
  }
}
void DeltaKeyerControls::refresh_values() {
  if (gestureActive()) return;const auto entries=targets();if (entries.empty()) return;
  for (const auto& update:updates_) update(entries);refresh_colors();bindings_.refresh();
}
void DeltaKeyerControls::refresh() {
  if (!active_ || gestureActive()) return;refreshing_=true;std::vector<std::string> structure;
  for (const auto& t:targets()) {structure.push_back(t.selection.definition.text());structure.push_back(t.selection.effect.text());}
  if (!refresh_.update(editor_,{},std::move(structure),true)) refresh_.bind_sampled([this] {refresh_values();});
  refreshing_=false;
}
} // namespace vecto::ui::windows
