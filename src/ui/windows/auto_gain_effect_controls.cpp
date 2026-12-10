#include "auto_gain_effect_controls.hpp"
#include "collapsible_attribute_section.hpp"
#include "control_default_values.hpp"
#include "vecto/core/effect_animation.hpp"
#include "vecto/core/effect_commands.hpp"
#include "vecto/core/profile_animation.hpp"
#include "vecto/core/published_frame.hpp"
#include "vecto/core/timeline_commands.hpp"
#include <QtCore/QSignalBlocker>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QLabel>
#include <QtWidgets/QPushButton>

namespace vecto::ui::windows {
AutoGainEffectControls::AutoGainEffectControls(core::EditorServices& editor, SelectionProvider selected,
    std::function<void()> changed, std::function<void()> previewed, std::function<void(QString)> failed, QWidget* parent)
    : QWidget(parent), editor_(editor), selected_(std::move(selected)), changed_(std::move(changed)),
      previewed_(std::move(previewed)), failed_(std::move(failed)) {
  setObjectName("AutoGainEffectControls"); setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Maximum);
  layout_ = new QVBoxLayout(this); layout_->setContentsMargins(0,0,0,0); layout_->setSpacing(5); layout_->setAlignment(Qt::AlignTop);
  auto* mode = new QComboBox(this); mode->addItems({"Luminosity","Saturation"});
  mode->setAccessibleName("Auto Gain Mode"); mode->setPlaceholderText(QString(QChar(0x2014))); bind(mode,"mode");
  auto* row = new QWidget(this); auto* row_layout = new QHBoxLayout(row); row_layout->setContentsMargins(0,0,0,0);
  auto* label = new QLabel("Mode",row); label->setBuddy(mode); row_layout->addWidget(label); row_layout->addWidget(mode,1); add(row);
  updates_.push_back([mode](const Entries& entries) {
    const auto first = entries.front().settings.mode;
    const bool mixed = std::ranges::any_of(entries,[&](const auto& t) { return t.settings.mode != first; });
    const QSignalBlocker block(mode); mode->setProperty("vectoMixed",mixed); mode->setCurrentIndex(mixed ? -1 : int(first));
  });
  connect(mode,&QComboBox::currentIndexChanged,this,[this](int value) {
    if (!refreshing_ && value >= 0) { P p; p.mode = static_cast<core::AutoGainMode>(value); apply(properties(p)); }
  });
  bind_property_default(mode,S{}.mode,[this](core::AutoGainMode value) { P p; p.mode=value; apply(properties(p)); });
  // Range is the shared page title; analysis options fold below the remap editor.
  auto* output_low = number("Output Low","output_low",&S::output_low,&P::output_low,100); add(output_low);
  auto* output_high = number("Output High","output_high",&S::output_high,&P::output_high,100); add(output_high);
  pair_property_rows(layout_,output_low,output_high);
  auto* trim_low = number("Low Trim","trim_low",&S::trim_low,&P::trim_low,100); add(trim_low);
  auto* trim_high = number("High Trim","trim_high",&S::trim_high,&P::trim_high,100); add(trim_high);
  pair_property_rows(layout_,trim_low,trim_high);
  add(number("Midtone","midtone",&S::midtone,&P::midtone,100));
  add(new QLabel("Remap",this)); setup_remap();
  histogram_ = new HistogramControls([this] {
      return std::pair{editor_.timeline.current_frame(),editor_.frame.scene().generation};
    },[this] { previewed_(); },[this](HistogramPresentation view) { remap_->setHistogram(std::move(view)); },this,"AutoGainHistogram");
  histogram_->setToolTip("Detected endpoints summarize global analysis; Local Adaptation uses neighborhood ranges. The histogram follows the reference frame when enabled.");
  add(histogram_);
  auto* top = layout_;
  auto* adaptation = new CollapsibleAttributeSection("Adaptation",[this](QWidget* parent) {
    auto* body = new QWidget(parent); layout_ = new QVBoxLayout(body);
    layout_->setContentsMargins(0,0,0,0); layout_->setSpacing(5); return body;
  },this);
  adaptation->setDefaultExpanded(false);
  const auto saturation = [](const S& s) { return s.mode == core::AutoGainMode::saturation; };
  add(check("Protect Neutrals","protect_neutrals",&S::protect_neutrals,&P::protect_neutrals),saturation);
  add(number("Neutral Threshold","neutral_threshold",&S::neutral_threshold,&P::neutral_threshold,100),
      [](const S& s) { return s.mode == core::AutoGainMode::saturation && s.protect_neutrals; });
  add(check("Local Adaptation","local_adaptation",&S::local_adaptation,&P::local_adaptation));
  auto* radius = number("Radius","radius",&S::radius,&P::radius);
  radius->setToolTip("Neighborhood radius in document units. Local analysis uses a quality-dependent sample grid.");
  add(radius,[](const S& s) { return s.local_adaptation; });
  auto* reference = check("Use Reference Frame","use_reference_frame",&S::use_reference_frame,&P::use_reference_frame);
  reference->setToolTip("Off analyzes every frame. On analyzes the saved reference frame, including upstream edits at that frame."); add(reference);
  add(number("Reference Frame","reference_frame",&S::reference_frame,&P::reference_frame),[](const S& s) { return s.use_reference_frame; });
  auto* capture = new QPushButton("Set to Current Frame",this); capture->setObjectName("auto_gain.set_reference_frame");
  capture->setToolTip("Use the current timeline frame as the reference and enable reference-frame analysis.");
  connect(capture,&QPushButton::clicked,this,[this] {
    P p; p.reference_frame=editor_.timeline.current_frame(); p.use_reference_frame=true; apply(properties(p));
  });
  auto* commands = new QHBoxLayout; commands->setContentsMargins(0,0,0,0);
  commands->addWidget(capture); commands->addStretch(1); layout_->addLayout(commands);
  layout_ = top; add(adaptation); hide();
}
AutoGainEffectControls::~AutoGainEffectControls() {
  destroying_=true;
  if (gesture_ && editor_.session.transaction_active()) (void)editor_.session.cancel_transaction();
}
bool AutoGainEffectControls::gestureActive() const { return bool(gesture_) || (remap_ && remap_->gestureActive()); }
void AutoGainEffectControls::setEffect(const core::EffectEntry* effect) {
  if (gestureActive() && editor_.session.transaction_active()) return;
  active_=effect && effect->type==core::EffectType::auto_gain; setVisible(active_); if (active_) refresh();
}
auto AutoGainEffectControls::targets() const -> Entries {
  Entries result;
  for (const auto& t : gesture_ ? gesture_.effects() : selected_(core::EffectType::auto_gain)) {
    if (std::ranges::any_of(result,[&](const auto& value) { return value.selection==t; })) continue;
    const auto* entries=editor_.session.displayed_document().effects.effect_entries(t.definition, t.effect); if (!entries) continue;
    const auto found=std::ranges::find(*entries,t.effect,&core::EffectEntry::id);
    if (found!=entries->end() && found->type==core::EffectType::auto_gain) result.push_back({t,found->auto_gain});
  }
  return result;
}
std::vector<core::AnimationPropertyAddress> AutoGainEffectControls::addresses(std::string_view name) const {
  std::vector<core::AnimationPropertyAddress> result;
  for (const auto& t : targets()) result.push_back({t.selection.definition,core::effect_animation_property(t.selection.effect,name)});
  return result;
}
void AutoGainEffectControls::bind(QWidget* field,const char* name) {
  const auto id=std::string("auto_gain.")+name; field->setObjectName(QString::fromStdString(id));
  bindings_.leading(editor_,field,{.animatable=true,.addresses=[this,id] { return addresses(id); },.property=id},
      [this] { refresh(); changed_(); },failed_,this);
}
core::EffectProperties AutoGainEffectControls::properties(const P& patch) { core::EffectProperties p; p.auto_gain=patch; return p; }
void AutoGainEffectControls::add(QWidget* widget,std::function<bool(const S&)> visible) {
  layout_->addWidget(widget); if (visible) visibility_.push_back({widget,std::move(visible)});
}
QWidget* AutoGainEffectControls::number(const char* label,const char* name,double S::* member,std::optional<double> P::* edit,double scale) {
  double minimum{},maximum{};
#define AUTO_GAIN_FIELD(TYPE,MEMBER,DEFAULT,LOW,HIGH) if (std::string_view(name)==#MEMBER) { minimum=LOW; maximum=HIGH; }
#include "vecto/core/auto_gain_fields.inc"
#undef AUTO_GAIN_FIELD
  auto* wrapper=ui::make_numeric_field(label,(S{}.*member)*scale,{.accessible_name=QStringLiteral("Auto Gain ")+label,
      .minimum=minimum*scale,.maximum=maximum*scale,.decimals=2,.step=1},this);
  auto* field=wrapper->editor(); bind(field,name); if (scale==100) field->setSuffix("%");
  updates_.push_back([field,member,scale](const Entries& entries) {
    const auto first=entries.front().settings.*member;
    set_numeric_mixed(*field,std::ranges::any_of(entries,[&](const auto& t) { return t.settings.*member!=first; }),first*scale);
  });
  connect(field,qOverload<double>(&QDoubleSpinBox::valueChanged),this,[this,edit,scale](double value) {
    if (!refreshing_) { P p; p.*edit=value/scale; stream(properties(p)); }
  });
  connect(field,&QDoubleSpinBox::editingFinished,this,[this] { gesture_.commit(); });
  field->setEditingCanceledCallback([this] { gesture_.cancel(); }); return wrapper;
}
QWidget* AutoGainEffectControls::check(const char* label,const char* name,bool S::* member,std::optional<bool> P::* edit) {
  auto* field=new MixedStateCheckBox(label,this,S{}.*member); field->setAccessibleName(QStringLiteral("Auto Gain ")+label); bind(field,name);
  updates_.push_back([field,member](const Entries& entries) {
    const bool first=entries.front().settings.*member;
    const bool mixed=std::ranges::any_of(entries,[&](const auto& t) { return t.settings.*member!=first; });
    const QSignalBlocker block(field); field->setCheckState(mixed ? Qt::PartiallyChecked : first ? Qt::Checked : Qt::Unchecked);
  });
  connect(field,&QCheckBox::checkStateChanged,this,[this,edit](Qt::CheckState value) {
    if (!refreshing_ && value!=Qt::PartiallyChecked) { P p; p.*edit=value==Qt::Checked; apply(properties(p)); }
  }); return field;
}
bool AutoGainEffectControls::begin() { return gesture_.begin_effects("Edit Auto Gain",[this]() -> const Entries& { return gesture_start_=targets(); }); }
bool AutoGainEffectControls::stream(const core::EffectProperties& p) {
  if (refreshing_ || !begin() || !gesture_.check(editor_.effects.set_effect_properties(gesture_.effects(),p))) return false;
  previewed_(); return true;
}
void AutoGainEffectControls::apply(const core::EffectProperties& p) {
  if (refreshing_) return;
  if (gesture_) gesture_.commit();
  if (stream(p)) gesture_.commit();
}
void AutoGainEffectControls::finish(const core::ActionResult& result) {
  if (destroying_) return;
  refresh(); if (!result.ok) failed_(QString::fromStdString(result.message)); else changed_();
}
void AutoGainEffectControls::refresh_values() {
  if (gestureActive()) return;
  const auto entries=targets(); if (entries.empty()) return;
  for (const auto& update : updates_) update(entries);
  for (const auto& [widget,visible] : visibility_)
    widget->setVisible(std::ranges::any_of(entries,[&](const auto& t) { return visible(t.settings); }));
  refresh_histogram(entries); bindings_.refresh();
}
void AutoGainEffectControls::refresh() {
  if (!active_ || gestureActive()) return;
  refreshing_=true; std::vector<std::string> structure;
  for (const auto& t : targets()) { structure.push_back(t.selection.definition.text()); structure.push_back(t.selection.effect.text()); }
  if (!refresh_.update(editor_,{},std::move(structure),true)) refresh_.bind_sampled([this] { refresh_values(); });
  refreshing_=false;
}
std::vector<core::AnimationPropertyAddress> AutoGainEffectControls::point_addresses() const {
  std::vector<core::AnimationPropertyAddress> result; const auto entries=targets(); if (entries.empty()) return result;
  const auto& primary=entries.front().settings.remap;
  for (const auto& id : remap_->selected_point_ids()) {
    const auto found=std::ranges::find(primary,id,&core::SplineProfilePoint::id); if (found==primary.end()) continue;
    const auto index=std::size_t(found-primary.begin());
    for (const auto& t : entries) {
      const auto& profile=t.settings.remap;
      const auto mapped=core::corresponding_profile_index(index,primary.size(),profile.size()); if (!mapped) return {};
#define PROFILE_FIELD(ID,MEMBER,LOW,HIGH) if (core::profile_animation_field_used(ID,*mapped,profile.size())) result.push_back({t.selection.definition,core::effect_animation_property(t.selection.effect,core::auto_gain_remap_field(profile[*mapped].id,ID))});
#include "vecto/core/profile_animation_fields.inc"
#undef PROFILE_FIELD
    }
  }
  return result;
}
void AutoGainEffectControls::setup_remap() {
  const auto apply_profile=[this](const std::vector<core::SplineProfilePoint>& points,bool whole) {
    const auto entries=targets(); if (entries.empty()) return core::ActionResult{false,"No selected Auto Gain filter"};
    std::vector<core::EffectSelection> selection; for (const auto& t : entries) selection.push_back(t.selection);
    core::EffectProperties p; p.auto_gain_remap=core::AutoGainRemapProperties{selection.front().effect,points,whole};
    return editor_.effects.set_effect_properties(selection,p,whole ? "Reset Auto Gain Remap" : "Edit Auto Gain Remap");
  };
  remap_=new SplineProfileEditor(editor_,SplineProfileEditor::Owner::effect,{},"Remap",{},0,1,{},
      [this](std::vector<core::Uuid>) { bindings_.refresh(); },[this] { refresh(); changed_(); },
      [this] { bindings_.refresh(); previewed_(); },failed_,this,
      [apply_profile](const auto& points,bool) { return apply_profile(points,false); });
  remap_->setObjectName("auto_gain.remap"); remap_->setDefaultValue(linear_profile_default(0,1));
  remap_->setWholeProfileApplyCallback([apply_profile](const auto& points,bool) { return apply_profile(points,true); });
  remap_->setGestureCallbacks({[this] { return begin(); },[this] { gesture_.commit(); },[this] { gesture_.cancel(); }});
  bindings_.leading(editor_,remap_,{.animatable=true,.label="Remap",.addresses=[this] { return point_addresses(); },.compound=true},
      [this] { refresh(); changed_(); },failed_,remap_);
  updates_.push_back([this](const Entries& entries) {
    const auto& first=entries.front().settings.remap; remap_->setProfile(first);
    auto count=first.size(); bool endpoints_only{},mixed{};
    for (const auto& t : entries) {
      const auto& next=t.settings.remap; count=std::min(count,next.size()); endpoints_only|=first.size()!=next.size();
      mixed|=!std::ranges::equal(first,next,[](const auto& a,const auto& b) {
        return a.position==b.position && a.value==b.value && a.in_handle==b.in_handle && a.out_handle==b.out_handle;
      });
    }
    remap_->setCorrespondingPointCount(count,endpoints_only); remap_->setProperty("vectoMixed",mixed);
  }); add(remap_);
}
void AutoGainEffectControls::refresh_histogram(const Entries& entries) {
  const auto& document=editor_.session.displayed_document(); std::vector<HistogramOwner> owners;
  for (const auto& entry : entries) {
    const auto& selection=entry.selection; auto nodes=document.appearance.style_owners(selection.definition);
    if (document.contains_node(selection.definition)) nodes.push_back(selection.definition);
    for (const auto& node : nodes) {
      const application::HistogramSource source{editor_.frame.scene().playback.session_id,node,selection.effect};
      if (std::ranges::any_of(owners,[&](const auto& owner) { return owner.source==source; })) continue;
      owners.push_back({source,QString::fromStdString(std::string(document.name_of(node)))+" · Auto Gain",
          entry.settings.mode==core::AutoGainMode::luminosity
              ? application::HistogramDomain::luminosity : application::HistogramDomain::saturation});
    }
  }
  histogram_->setOwners(std::move(owners));
}
}
