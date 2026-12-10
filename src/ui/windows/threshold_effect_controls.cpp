#include "threshold_effect_controls.hpp"
#include "attribute_group_header.hpp"
#include "mixed_value_widgets.hpp"
#include "property_layout.hpp"
#include "../numeric_field_factory.hpp"
#include "vecto/core/effect_animation.hpp"
#include "vecto/core/effect_commands.hpp"
#include "vecto/core/color_commands.hpp"
#include <QtCore/QChar>
#include <QtCore/QSignalBlocker>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QLabel>

namespace vecto::ui::windows {
ThresholdEffectControls::ThresholdEffectControls(core::EditorServices& editor, SelectionProvider selected,
    std::function<void()> changed, std::function<void()> previewed, std::function<void(QString)> failed, QWidget* parent)
    : QWidget(parent), editor_(editor), selected_(std::move(selected)), changed_(std::move(changed)),
      previewed_(std::move(previewed)), failed_(std::move(failed)) {
  setObjectName("ThresholdEffectControls");
  setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Maximum);
  layout_ = new QVBoxLayout(this);
  layout_->setContentsMargins(0, 0, 0, 0); layout_->setSpacing(5); layout_->setAlignment(Qt::AlignTop);
  const auto rgb=[](const S& s){return s.input==core::ThresholdInput::rgb||s.input==core::ThresholdInput::luminance_rgb;};
  const auto scalar=[](const S& s){return s.input!=core::ThresholdInput::rgb&&s.input!=core::ThresholdInput::luminance_rgb;};
  const auto range=[](const S& s){return s.mode==core::ThresholdMode::inside||s.mode==core::ThresholdMode::outside;};
  add(combo("Input","input",&S::input,&P::input,core::threshold_input_labels));
  add(combo("Mode","mode",&S::mode,&P::mode,core::threshold_mode_labels));
  add(number("Threshold","threshold",&S::threshold,&P::threshold));
  add(number("Upper Threshold","upper",&S::upper,&P::upper),range);
  add(number("Softness","softness",&S::softness,&P::softness));
  add(number("RGB Split","rgb_split",&S::rgb_split,&P::rgb_split),rgb);
  add(combo("Channel Order","order",&S::order,&P::order,core::threshold_order_labels),rgb);
  add(combo("RGB Output","rgb_output",&S::rgb_output,&P::rgb_output,core::threshold_rgb_output_labels),rgb);
  add(combo("Output","output",&S::output,&P::output,core::threshold_output_labels),scalar);
  const auto colors=[](const S& s){return s.input!=core::ThresholdInput::rgb&&s.input!=core::ThresholdInput::luminance_rgb&&s.output==core::ThresholdOutput::colors;};
  add(color("Rejected Color","low_color",&S::low_color),colors);
  add(color("Accepted Color","high_color",&S::high_color),colors);
  hide();
}

ThresholdEffectControls::~ThresholdEffectControls() {
  destroying_ = true;
  for(auto* color:colors_) color->cancelEditing();
  if (gesture_ && editor_.session.transaction_active()) (void)editor_.session.cancel_transaction();
}
bool ThresholdEffectControls::gestureActive() const { return static_cast<bool>(gesture_); }
void ThresholdEffectControls::setEffect(const core::EffectEntry* effect) {
  if (gestureActive() && editor_.session.transaction_active()) return;
  active_ = effect && effect->type == core::EffectType::threshold;
  setVisible(active_); if (active_) refresh();
}
auto ThresholdEffectControls::targets() const -> Entries {
  Entries result;
  for (const auto& t : gesture_ ? gesture_.effects() : selected_(core::EffectType::threshold)) {
    if (std::ranges::any_of(result, [&](const auto& value) { return value.selection == t; })) continue;
    const auto* entries = editor_.session.displayed_document().effects.effect_entries(t.definition, t.effect);
    if (!entries) continue;
    const auto found = std::ranges::find(*entries, t.effect, &core::EffectEntry::id);
    if (found != entries->end() && found->type == core::EffectType::threshold) result.push_back({t, found->threshold});
  }
  return result;
}
std::vector<core::AnimationPropertyAddress> ThresholdEffectControls::addresses(std::string_view name) const {
  std::vector<core::AnimationPropertyAddress> result;
  for (const auto& t : targets())
    result.push_back({t.selection.definition, core::effect_animation_property(t.selection.effect, name)});
  return result;
}
void ThresholdEffectControls::bind(QWidget* field, const char* name) {
  const auto id = std::string("threshold.") + name; field->setObjectName(QString::fromStdString(id));
  bindings_.leading(editor_, field, {.animatable = true, .addresses = [this, id] { return addresses(id); }, .property = id},
      [this] { refresh(); changed_(); }, failed_, this);
}
core::EffectProperties ThresholdEffectControls::properties(const P& patch) {
  core::EffectProperties p; p.threshold = patch; return p;
}
void ThresholdEffectControls::add(QWidget* widget,std::function<bool(const S&)> visible) {
  layout_->addWidget(widget);if(visible) visibility_.push_back({widget,std::move(visible)});
}
QWidget* ThresholdEffectControls::row(const char* label,QWidget* field) {
  auto* wrapper=new QWidget(this);auto* layout=new QHBoxLayout(wrapper);
  layout->setContentsMargins(0,0,0,0);layout->setSpacing(5);
  auto* caption=new QLabel(label,wrapper);caption->setBuddy(field);
  layout->addWidget(caption);layout->addWidget(field,1);return wrapper;
}
QWidget* ThresholdEffectControls::number(const char* label, const char* name, double S::* member,
    std::optional<double> P::* edit) {
  core::EffectEntry defaults; defaults.type=core::EffectType::threshold;
  double minimum{},maximum{};
  (void)core::visit_effect_animation_field(defaults,std::string("threshold.")+name,
      [&](const auto&,double low,double high){minimum=low*100;maximum=high*100;return true;});
  auto* wrapper = ui::make_numeric_field(label, (S{}.*member)*100,
      {.accessible_name = QStringLiteral("Threshold ") + label, .minimum = minimum, .maximum = maximum,
       .decimals = 1, .step = 1, .suffix = QStringLiteral(" %")}, this);
  auto* field = wrapper->editor(); bind(field, name);
  updates_.push_back([field, member](const Entries& entries) {
    const auto first = entries.front().settings.*member;
    set_numeric_mixed(*field, std::ranges::any_of(entries, [&](const auto& t) { return t.settings.*member != first; }), first*100);
  });
  connect(field, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this, edit](double value) {
    if (refreshing_) return;
    P patch; patch.*edit = value/100; stream(properties(patch));
  });
  connect(field, &QDoubleSpinBox::editingFinished, this, [this] { gesture_.commit(); });
  field->setEditingCanceledCallback([this] { gesture_.cancel(); });
  return wrapper;
}
QWidget* ThresholdEffectControls::color(const char* label,const char* name,core::Color S::*member) {
  const auto id=std::string("threshold.")+name;
  auto* control=new CompactAppearanceColorControl(label,false,
      {[this]{return begin();},[this,id,member](core::Color v){preview_color(id,member,v,false);},
       [this]{gesture_.commit();},[this]{gesture_.cancel();},{},{}},this,S{}.*member,true);
  control->setObjectName(QString::fromStdString(id));control->setStableSamplingSource(true);
  control->configureAnimation(editor_,[this,id]{return addresses(id);},[this]{refresh();changed_();},failed_);
  control->setPickerSamplingCallbacks([this,id]{picker_sample_.begin(editor_,addresses(id));},[this]{
    const auto result=picker_sample_.preview(editor_,0.0);picker_sample_.clear();
    if(!gesture_.check(result)) return;refresh_values();previewed_();
  });
  control->setSamplePreview([this,id,member](core::Color v){preview_color(id,member,v,true);});
  updates_.push_back([control,member](const Entries& entries){
    const auto first=entries.front().settings.*member;control->setColor(first);
    control->setMixedColor(std::ranges::any_of(entries,[&](const auto& t){return t.settings.*member!=first;}));
  });
  colors_.push_back(control);return control;
}
void ThresholdEffectControls::preview_color(const std::string& id,core::Color S::*member,core::Color value,bool rgb_only) {
  if(!begin()) return;
  std::vector<core::AnimationSample> values;
  for(const auto& t:targets()) {
    auto next=value;if(rgb_only) next.alpha=(t.settings.*member).alpha;
    values.push_back({{},t.selection.definition,core::effect_animation_property(t.selection.effect,id),next});
  }
  if(!gesture_.check(editor_.colors.edit_color_values(values,"Edit Threshold Color"))) return;
  refresh_values();previewed_();
}
bool ThresholdEffectControls::begin() {
  return gesture_.begin_effects("Edit Threshold", [this]() -> const Entries& { return gesture_start_ = targets(); });
}
bool ThresholdEffectControls::stream(const core::EffectProperties& p) {
  if (refreshing_ || !begin() || !gesture_.check(editor_.effects.set_effect_properties(gesture_.effects(), p))) return false;
  previewed_(); return true;
}
void ThresholdEffectControls::apply(const core::EffectProperties& p) {
  if (refreshing_) return;
  if (gesture_) gesture_.commit();
  if (stream(p)) gesture_.commit();
}
void ThresholdEffectControls::finish(const core::ActionResult& result) {
  if (destroying_) return;
  refresh(); if (!result.ok) failed_(QString::fromStdString(result.message)); else changed_();
}
void ThresholdEffectControls::refresh_values() {
  const auto entries = targets(); if (entries.empty()) return;
  const bool previous=refreshing_;refreshing_=true;
  for (const auto& update : updates_) update(entries);
  for (const auto& [widget, visible] : visibility_)
    widget->setVisible(std::ranges::all_of(entries, [&](const auto& t) { return visible(t.settings); }));
  bindings_.refresh();refreshing_=previous;
}
void ThresholdEffectControls::refresh() {
  if (!active_ || gestureActive()) return;
  refreshing_ = true; std::vector<std::string> structure;
  for (const auto& t : targets()) { structure.push_back(t.selection.definition.text()); structure.push_back(t.selection.effect.text()); }
  if (!refresh_.update(editor_, {}, std::move(structure), true)) refresh_.bind_sampled([this] { if(!gestureActive()) refresh_values(); });
  refreshing_ = false;
}
} // namespace vecto::ui::windows
