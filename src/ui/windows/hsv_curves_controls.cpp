#include "hsv_curves_controls.hpp"
#include "collapsible_attribute_section.hpp"
#include "../numeric_field_factory.hpp"
#include "vecto/core/effect_commands.hpp"
#include "vecto/core/published_frame.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/timeline_commands.hpp"
#include <QtCore/QSignalBlocker>

namespace vecto::ui::windows {
HsvCurvesControls::HsvCurvesControls(core::EditorServices& editor,SelectionProvider selected,
    std::function<void()> changed,std::function<void()> previewed,std::function<void(QString)> failed,QWidget* parent)
    :QWidget(parent),editor_(editor),selected_(std::move(selected)),changed_(std::move(changed)),previewed_(std::move(previewed)),failed_(std::move(failed)) {
  setObjectName("HsvCurvesControls");setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Maximum);
  layout_=new QVBoxLayout(this);layout_->setContentsMargins(0,0,0,0);layout_->setSpacing(5);layout_->setAlignment(Qt::AlignTop);
  channel_=new QComboBox(this);channel_->setObjectName("HsvCurveChannel");channel_->setAccessibleName("Editable HSV curve");
  for (const auto label:core::kHsvCurveLabels) channel_->addItem(QString::fromUtf8(label.data(),qsizetype(label.size())));layout_->addWidget(channel_);
  graph_=new HsvCurveGraph(editor_,[this] {return targets();},[this](core::HsvCurveEdit edit) {
    core::EffectProperties p;p.hsv_curve=std::move(edit);std::vector<core::EffectSelection> selected;
    for (const auto& t:targets()) selected.push_back(t.selection);
    return editor_.effects.set_effect_properties(selected,p,"Edit HSV Curve");
  },{[this] {return begin();},[this] {commit();},[this] {cancel();}},[this] {refresh();changed_();},previewed_,failed_,this);
  layout_->addWidget(graph_);
  std::size_t amount{},enabled{};
#define HSV_UI_double(MEMBER,LOW,HIGH) if (std::string_view(#MEMBER).ends_with("_amount")) amounts_[amount++]=number("Curve Amount",#MEMBER,&S::MEMBER,&P::MEMBER,LOW,HIGH,100);
#define HSV_UI_bool(MEMBER,LOW,HIGH) if (std::string_view(#MEMBER).ends_with("_enabled")) enables_[enabled++]=check("Enable Curve",#MEMBER,&S::MEMBER,&P::MEMBER);
#define HSV_FIELD(TYPE,MEMBER,DEFAULT,LOW,HIGH) HSV_UI_##TYPE(MEMBER,LOW,HIGH)
#include "vecto/core/hsv_curves_fields.inc"
#undef HSV_FIELD
#undef HSV_UI_double
#undef HSV_UI_bool
  // Each curve's enable toggle shares a row with its amount.
  for (std::size_t i=0;i<6;++i) {layout_->addWidget(enables_[i]);layout_->addWidget(amounts_[i]);pair_property_rows(layout_,enables_[i],amounts_[i]);}
  layout_->addWidget(number("Hue Range Shift","hue_range_shift",&S::hue_range_shift,&P::hue_range_shift,-360,360));
  auto* protection=new CollapsibleAttributeSection("Protection",[this](QWidget* parent) {
    auto* body=new QWidget(parent);auto* column=new QVBoxLayout(body);column->setContentsMargins(0,0,0,0);column->setSpacing(5);
    column->addWidget(number("Protect Neutrals","protect_neutrals",&S::protect_neutrals,&P::protect_neutrals,0,1,100));
    column->addWidget(number("Protect Shadows","protect_shadows",&S::protect_shadows,&P::protect_shadows,0,1,100));
    column->addWidget(check("Preserve Luminance on Hue / Saturation","preserve_luminance",&S::preserve_luminance,&P::preserve_luminance));
    column->addWidget(check("Brightness as Exposure (otherwise HSV Value)","exposure",&S::exposure,&P::exposure));
    return body;
  },this);
  protection->setDefaultExpanded(false);layout_->addWidget(protection);
  auto* compare_row=new QHBoxLayout;
  for (bool mask:{false,true}) {
    auto* button=new HoldCompareButton([this,mask] {return compare(mask);},[this] {end_compare();},this);
    button->setText(mask?"Affected Range":"Before");button->setObjectName(mask?"HsvAffectedRange":"HsvBefore");compare_row->addWidget(button);
  }layout_->addLayout(compare_row);
  analysis_=new ColorAnalysisControls([this] {return std::pair{editor_.timeline.current_frame(),editor_.frame.scene().generation};},previewed_,
      [this](HistogramPresentation view) {graph_->setHistogram(std::move(view));},
      [this](auto hsv,double luminance,bool insert) {graph_->sample(hsv,luminance,insert);},this);layout_->addWidget(analysis_);
  connect(channel_,qOverload<int>(&QComboBox::currentIndexChanged),this,[this] {if (gesture_) commit();refresh_values();});hide();
}
HsvCurvesControls::~HsvCurvesControls() {destroying_=true;end_compare();if (gesture_ && editor_.session.transaction_active()) (void)editor_.session.cancel_transaction();}
bool HsvCurvesControls::gestureActive() const {return static_cast<bool>(gesture_) || (graph_ && graph_->gestureActive());}
void HsvCurvesControls::setEffect(const core::EffectEntry* effect) {
  if (gestureActive() && editor_.session.transaction_active()) return;
  active_=effect && effect->type==core::EffectType::hsv_curves;setVisible(active_);if (active_) refresh();else end_compare();
}
auto HsvCurvesControls::targets() const -> Entries {
  Entries result;for (const auto& t:gesture_?gesture_.effects():selected_(core::EffectType::hsv_curves)) {
    if (std::ranges::any_of(result,[&](const auto& entry) {return entry.selection==t;})) continue;
    const auto* entries=editor_.session.displayed_document().effects.effect_entries(t.definition, t.effect);if (!entries) continue;
    const auto found=std::ranges::find(*entries,t.effect,&core::EffectEntry::id);
    if (found!=entries->end() && found->type==core::EffectType::hsv_curves) result.push_back({t,found->hsv});
  }return result;
}
std::vector<core::AnimationPropertyAddress> HsvCurvesControls::addresses(std::string_view name) const {
  std::vector<core::AnimationPropertyAddress> result;for (const auto& t:targets()) result.push_back({t.selection.definition,core::effect_animation_property(t.selection.effect,name)});return result;
}
void HsvCurvesControls::bind(QWidget* widget,const char* name) {
  const auto id=std::string("hsv.")+name;widget->setObjectName(QString::fromStdString(id));
  bindings_.leading(editor_,widget,{.animatable=true,.addresses=[this,id] {return addresses(id);},.property=id},[this] {refresh();changed_();},failed_,this);
}
core::EffectProperties HsvCurvesControls::properties(const P& patch) {core::EffectProperties p;p.hsv=patch;return p;}
QWidget* HsvCurvesControls::number(const char* label,const char* name,double S::* member,std::optional<double> P::* edit,double low,double high,double scale) {
  auto* wrapper=ui::make_numeric_field(label,S{}.*member*scale,{.accessible_name=QString("HSV ")+label,.minimum=low*scale,.maximum=high*scale,.decimals=2,.step=1},this);
  auto* field=wrapper->editor();if (scale==100) field->setSuffix("%");else field->setSuffix("°");bind(field,name);
  updates_.push_back([field,member,scale](const Entries& entries) {
    const auto first=entries.front().settings.*member;set_numeric_mixed(*field,std::ranges::any_of(entries,[&](const auto& t) {return t.settings.*member!=first;}),first*scale);
  });
  connect(field,qOverload<double>(&QDoubleSpinBox::valueChanged),this,[this,edit,scale](double value) {if (refreshing_) return;P p;p.*edit=value/scale;stream(properties(p));});
  connect(field,&QDoubleSpinBox::editingFinished,this,[this] {commit();});field->setEditingCanceledCallback([this] {cancel();});return wrapper;
}
QWidget* HsvCurvesControls::check(const char* label,const char* name,bool S::* member,std::optional<bool> P::* edit) {
  auto* field=new MixedStateCheckBox(label,this,S{}.*member);bind(field,name);
  updates_.push_back([field,member](const Entries& entries) {
    const bool first=entries.front().settings.*member;const bool mixed=std::ranges::any_of(entries,[&](const auto& t) {return t.settings.*member!=first;});
    const QSignalBlocker block(field);field->setCheckState(mixed?Qt::PartiallyChecked:first?Qt::Checked:Qt::Unchecked);
  });
  connect(field,&QCheckBox::checkStateChanged,this,[this,edit](Qt::CheckState state) {if (refreshing_ || state==Qt::PartiallyChecked) return;P p;p.*edit=state==Qt::Checked;apply(properties(p));});return field;
}
bool HsvCurvesControls::begin() {end_compare();return gesture_.begin_effects("Edit HSV Curves",[this]() -> const Entries& {return gesture_start_=targets();});}
void HsvCurvesControls::commit() {gesture_.commit();}
void HsvCurvesControls::cancel() {gesture_.cancel();}
void HsvCurvesControls::finish(const core::ActionResult& result) {if (destroying_) return;refresh();if (!result.ok) failed_(QString::fromStdString(result.message));else changed_();}
bool HsvCurvesControls::stream(const core::EffectProperties& p) {if (refreshing_ || !begin() || !gesture_.check(editor_.effects.set_effect_properties(gesture_.effects(),p))) return false;previewed_();return true;}
void HsvCurvesControls::apply(const core::EffectProperties& p) {if (refreshing_) return;if (gesture_) commit();if (stream(p)) commit();}
void HsvCurvesControls::refresh_values() {
  if (gestureActive()) return;const auto entries=targets();if (entries.empty()) return;
  refreshing_=true;for (const auto& update:updates_) update(entries);const auto channel=std::size_t(std::max(0,channel_->currentIndex()));
  for (std::size_t i=0;i<6;++i) {enables_[i]->setVisible(i==channel);amounts_[i]->setVisible(i==channel);}
  graph_->refresh(channel);bindings_.refresh();refresh_analysis();refreshing_=false;
}
void HsvCurvesControls::refresh() {
  if (!active_ || gestureActive()) return;std::vector<std::string> structure;
  for (const auto& t:targets()) {structure.push_back(t.selection.definition.text());structure.push_back(t.selection.effect.text());}
  if (!refresh_.update(editor_,{},std::move(structure),true)) refresh_.bind_sampled([this] {refresh_values();});
}
void HsvCurvesControls::refresh_analysis() {
  std::vector<HistogramOwner> owners;const auto& document=editor_.session.displayed_document();
  for (const auto& t:targets()) {
    auto nodes=document.appearance.style_owners(t.selection.definition);if (document.contains_node(t.selection.definition)) nodes.push_back(t.selection.definition);
    for (const auto& node:nodes) {
      const application::HistogramSource source{editor_.frame.scene().playback.session_id,node,t.selection.effect};
      if (std::ranges::any_of(owners,[&](const auto& owner) {return owner.source==source;})) continue;
      owners.push_back({source,QString::fromStdString(std::string(document.name_of(node)))});
    }
  }
  analysis_->setOwners(std::move(owners));const auto channel=channel_->currentIndex();analysis_->setComponent(channel<3?0:channel==3?2:1);
}
bool HsvCurvesControls::compare(bool mask) {
  const auto result=editor_.effects.begin_effect_compare(selected_(core::EffectType::hsv_curves),mask);
  if (!result.ok) {failed_(QString::fromStdString(result.message));return false;}
  compare_token_=editor_.effects.effect_compare_token();previewed_();return compare_token_!=0;
}
void HsvCurvesControls::end_compare() {const auto token=std::exchange(compare_token_,0);if (!token) return;editor_.effects.end_effect_compare(token);if (!destroying_) previewed_();}
} // namespace vecto::ui::windows
