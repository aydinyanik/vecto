#include "bevel_effect_controls.hpp"
#include "vecto/core/effect_commands.hpp"

namespace vecto::ui::windows {

BevelEffectControls::BevelEffectControls(core::EditorServices& editor,SelectionProvider selected,
    std::function<void()> changed,std::function<void()> previewed,
    std::function<void(QString)> failed,QWidget* parent)
  : QWidget(parent),editor_(editor),selected_(std::move(selected)),changed_(std::move(changed)),
      previewed_(std::move(previewed)),failed_(std::move(failed)) {
  setObjectName("BevelEffectControls");setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Maximum);
  layout_=new QVBoxLayout(this);layout_->setContentsMargins(0,0,0,0);
  layout_->setSpacing(5);layout_->setAlignment(Qt::AlignTop);setup();hide();
}

BevelEffectControls::~BevelEffectControls() {
  destroying_=true;for(auto* color:colors_) color->cancelEditing();
  if(gesture_ && editor_.session.transaction_active()) (void)editor_.session.cancel_transaction();
}

bool BevelEffectControls::gestureActive() const {
  return static_cast<bool>(gesture_) || std::ranges::any_of(profiles_,[](auto* p) {return p && p->gestureActive();});
}

void BevelEffectControls::setEffect(const core::EffectEntry* effect) {
  if(gestureActive() && editor_.session.transaction_active()) return;
  active_=effect && effect->type==core::EffectType::bevel_emboss;
  setVisible(active_);if(active_) refresh();
}

auto BevelEffectControls::targets() const -> Entries {
  Entries result;
  for(const auto& t:gesture_?gesture_.effects():selected_(core::EffectType::bevel_emboss)) {
    const auto* entries=editor_.session.displayed_document().effects.effect_entries(t.definition, t.effect);if(!entries) continue;
    const auto found=std::ranges::find(*entries,t.effect,&core::EffectEntry::id);
    if(found!=entries->end() && found->type==core::EffectType::bevel_emboss) result.push_back({t,*found});
  }
  return result;
}

std::vector<core::AnimationPropertyAddress> BevelEffectControls::addresses(const std::string& name) const {
  std::vector<core::AnimationPropertyAddress> result;
  for(const auto& t:targets()) result.push_back({t.selection.definition,core::effect_animation_property(t.selection.effect,name)});
  return result;
}

void BevelEffectControls::bind(QWidget* field,const char* name) {
  const auto id=std::string("bevel.")+name;
  field->setObjectName(QString::fromStdString(id));
  bindings_.leading(editor_,field,{.animatable=true,.addresses=[this,id] {return addresses(id);},.property=id},
      [this] {refresh();changed_();},failed_,this);
}

core::EffectProperties BevelEffectControls::properties(const P& patch) {core::EffectProperties p;p.bevel=patch;return p;}

QWidget* BevelEffectControls::add(QWidget* widget,Predicate predicate) {
  layout_->addWidget(widget);if(predicate) visibility_.push_back({widget,std::move(predicate)});return widget;
}

QWidget* BevelEffectControls::row(const char* label,QWidget* field) {
  auto* widget=new QWidget(this);auto* layout=new QHBoxLayout(widget);
  layout->setContentsMargins(0,0,0,0);layout->setSpacing(5);
  auto* caption=new QLabel(label,widget);caption->setBuddy(field);
  layout->addWidget(caption);layout->addWidget(field,1);return widget;
}

QWidget* BevelEffectControls::pair(QWidget* first,QWidget* second) {
  auto* widget=new QWidget(this);auto* layout=new QHBoxLayout(widget);
  layout->setContentsMargins(0,0,0,0);layout->setSpacing(5);
  layout->addWidget(first,1);layout->addWidget(second,1);return widget;
}

bool BevelEffectControls::begin() {
  return gesture_.begin_effects("Edit Bevel / Emboss",[this]() -> const Entries& {return gesture_start_=targets();});
}

bool BevelEffectControls::submit(const std::vector<core::EffectSelection>& selection,const core::EffectProperties& p) {
  return gesture_.check(editor_.effects.set_effect_properties(selection,p));
}

void BevelEffectControls::stream(const core::EffectProperties& p) {if(!refreshing_ && begin() && submit(gesture_.effects(),p)) previewed_();}

void BevelEffectControls::apply(const core::EffectProperties& p) {if(refreshing_) return;if(gesture_) commit();if(begin() && submit(gesture_.effects(),p)) commit();}

void BevelEffectControls::finish(const core::ActionResult& result) {
  if(destroying_) return;refresh();if(!result.ok) failed_(QString::fromStdString(result.message));else changed_();
}

void BevelEffectControls::commit() {gesture_.commit();}

void BevelEffectControls::cancel() {gesture_.cancel();}

void BevelEffectControls::refresh_values() {
  if(gestureActive()) return;const auto entries=targets();if(entries.empty()) return;
  for(const auto& update:updates_) update(entries);
  for(const auto& [widget,predicate]:visibility_)
    widget->setVisible(std::ranges::all_of(entries,[&](const auto& t) {return predicate(t.entry.bevel);}));
  bindings_.refresh();
}

void BevelEffectControls::refresh() {
  if(!active_ || gestureActive()) return;refreshing_=true;std::vector<std::string> structure;
  for(const auto& t:targets()) {structure.push_back(t.selection.definition.text());structure.push_back(t.selection.effect.text());}
  if(!refresh_.update(editor_,{},std::move(structure),true)) refresh_.bind_sampled([this] {refresh_values();});
  refreshing_=false;
}

QWidget* BevelEffectControls::check(const char* label,const char* name,bool S::* member,std::optional<bool> P::* edit) {
  auto* field=new MixedStateCheckBox(label,this,S{}.*member);field->setAccessibleName(label);bind(field,name);
  updates_.push_back([field,member](const Entries& entries) {
    const bool first=entries.front().entry.bevel.*member;
    const bool mixed=std::ranges::any_of(entries,[&](const auto& t) {return t.entry.bevel.*member!=first;});
    const QSignalBlocker blocker(field);field->setCheckState(mixed?Qt::PartiallyChecked:first?Qt::Checked:Qt::Unchecked);
  });
  connect(field,&QCheckBox::checkStateChanged,this,[this,edit](Qt::CheckState value) {
    if(refreshing_ || value==Qt::PartiallyChecked) return;P p;p.*edit=value==Qt::Checked;apply(properties(p));
  });return field;
}

QWidget* BevelEffectControls::blend(const char* label,const char* name,core::BlendMode S::* member,std::optional<core::BlendMode> P::* edit) {
  auto* field=new BlendModeButton(this);field->setAllowPassThrough(false);field->setDefaultValue(S{}.*member);bind(field,name);
  const auto preview=[this,edit](core::BlendMode mode) {P p;p.*edit=mode;stream(properties(p));};
  field->setCallbacks(preview,[this] {cancel();},[this,preview](core::BlendMode mode) {preview(mode);commit();});
  updates_.push_back([field,member](const Entries& entries) {
    const auto first=entries.front().entry.bevel.*member;
    field->setMode(first,std::ranges::any_of(entries,[&](const auto& t) {return t.entry.bevel.*member!=first;}));
  });return row(label,field);
}

QWidget* BevelEffectControls::color(const char* label,const char* name,core::Color S::* member,std::optional<core::Color> P::* edit) {
  const auto preview=[this,edit](core::Color value) {P p;p.*edit=value;stream(properties(p));};
  auto* field=new CompactAppearanceColorControl(QStringLiteral("Bevel ")+label,false,
      {[this] {return begin();},preview,[this] {commit();},[this] {cancel();},{},{}},this,S{}.*member);
  colors_.push_back(field);const auto id=std::string("bevel.")+name;field->setObjectName(QString::fromStdString(id));
  field->configureAnimation(editor_,[this,id] {return addresses(id);},[this] {refresh();changed_();},failed_);
  field->setSamplePreview([this,member,edit](core::Color value) {
    if(!begin()) return;
    for(const auto& t:gesture_start_) {auto sampled=value;sampled.alpha=(t.entry.bevel.*member).alpha;
      P p;p.*edit=sampled;if(!submit({t.selection},properties(p))) return;}
    previewed_();
  });
  updates_.push_back([field,member](const Entries& entries) {
    const auto first=entries.front().entry.bevel.*member;field->setColor(first);
    field->setMixedColor(std::ranges::any_of(entries,[&](const auto& t) {return t.entry.bevel.*member!=first;}));
  });return row(label,field);
}

std::vector<core::AnimationPropertyAddress> BevelEffectControls::point_addresses(std::size_t channel) const {
  std::vector<core::AnimationPropertyAddress> result;const auto entries=targets();if(entries.empty()) return result;
  const auto& primary=entries.front().entry.bevel_profiles[channel];
  for(const auto& id:profiles_[channel]->selected_point_ids()) {
    const auto found=std::ranges::find(primary,id,&core::SplineProfilePoint::id);if(found==primary.end()) continue;
    const auto index=std::size_t(found-primary.begin());
    for(const auto& t:entries) {
      const auto& profile=t.entry.bevel_profiles[channel];
      const auto mapped=core::corresponding_profile_index(index,primary.size(),profile.size());if(!mapped) return {};
#define PROFILE_FIELD(ID,MEMBER,LOW,HIGH) if(core::profile_animation_field_used(ID,*mapped,profile.size())) result.push_back({t.selection.definition,core::effect_animation_property(t.selection.effect,core::effect_bevel_point_field(channel,profile[*mapped].id,ID))});
#include "vecto/core/profile_animation_fields.inc"
#undef PROFILE_FIELD
    }
  }
  return result;
}

QWidget* BevelEffectControls::profile(std::size_t channel,const char* label) {
  const auto apply_profile=[this,channel](const std::vector<core::SplineProfilePoint>& points,bool whole) {
    const auto entries=targets();if(entries.empty()) return core::ActionResult{false,"No selected bevel"};
    std::vector<core::EffectSelection> selection;for(const auto& t:entries) selection.push_back(t.selection);
    core::EffectProperties p;p.bevel_profile=core::BevelProfileProperties{channel,selection.front().effect,points,whole};
    return editor_.effects.set_effect_properties(selection,p,whole?"Reset Bevel Profile":"Edit Bevel Profile");
  };
  auto* curve=new SplineProfileEditor(editor_,SplineProfileEditor::Owner::effect,{},label,{},0,1,{},
      [this](std::vector<core::Uuid>) {bindings_.refresh();},[this] {refresh();changed_();},
      [this] {bindings_.refresh();previewed_();},failed_,this,
      [apply_profile](const auto& points,bool) {return apply_profile(points,false);});
  profiles_[channel]=curve;curve->setObjectName(QStringLiteral("bevel.profile.%1").arg(QString::fromUtf8(core::kBevelProfileNames[channel].data())));
  curve->setDefaultValue(linear_profile_default(0,1));
  curve->setWholeProfileApplyCallback([apply_profile](const auto& points,bool) {return apply_profile(points,true);});
  curve->setGestureCallbacks({[this] {return begin();},[this] {commit();},[this] {cancel();}});
  bindings_.leading(editor_,curve,{.animatable=true,.label=label,.addresses=[this,channel] {return point_addresses(channel);},.compound=true},
      [this] {refresh();changed_();},failed_,curve);
  updates_.push_back([curve,channel](const Entries& entries) {
    const auto& first=entries.front().entry.bevel_profiles[channel];curve->setProfile(first);
    auto count=first.size();bool endpoints_only{},mixed{};
    for(const auto& t:entries) {
      const auto& next=t.entry.bevel_profiles[channel];count=std::min(count,next.size());endpoints_only|=first.size()!=next.size();
      mixed|=!std::ranges::equal(first,next,[](const auto& a,const auto& b) {
        return a.position==b.position && a.value==b.value && a.in_handle==b.in_handle && a.out_handle==b.out_handle;
      });
    }
    curve->setCorrespondingPointCount(count,endpoints_only);curve->setProperty("vectoMixed",mixed);
  });return curve;
}

void BevelEffectControls::setup() {
  using Profile=core::BevelProfile;
  const QStringList profiles{"Round","Chamfer","Concave","Knife Ridge","Stepped","Double Ridge","Groove","Custom"};
  const auto outer=[](const S& s) {return core::bevel_spans_outline(s.mode) && s.separate_outer;};
  add(combo("Mode","mode",&S::mode,&P::mode,{"Inner Bevel","Outer Bevel","Emboss","Pillow Emboss","Stroke Emboss"}));
  add(combo("Profile","profile",&S::profile,&P::profile,profiles));
  add(profile(0,"Bevel Profile"),[](const S& s) {return s.profile==Profile::custom;});
  add(pair(number("Width","width",&S::width,&P::width,0,10000),number("Depth","depth",&S::depth,&P::depth,0,10000)));
  add(check("Recessed","recessed",&S::recessed,&P::recessed));
  add(new AttributeGroupTitle(QStringLiteral("Light"),this));
  add(pair(number("Light angle","azimuth",&S::azimuth,&P::azimuth,-3600,3600),
      number("Elevation","elevation",&S::elevation,&P::elevation,0,90)));
  section("Profile shaping",[&] {
    add(combo("Technique","technique",&S::technique,&P::technique,{"Smooth","Chisel Hard","Chisel Soft"}));
    add(number("Soften","soften",&S::soften,&P::soften,0,1000));
    add(number("Range","profile_range",&S::profile_range,&P::profile_range,.01,1,1,100));
    add(number("Steps","steps",&S::steps,&P::steps,2,16),[outer](const S& s) {
      return s.profile==Profile::stepped || (outer(s) && s.outer_profile==Profile::stepped);
    });
  });
  section("Outer edge",[&] {
    add(check("Separate outer bevel","separate_outer",&S::separate_outer,&P::separate_outer));
    add(pair(number("Width","outer_width",&S::outer_width,&P::outer_width,0,10000),
        number("Depth","outer_depth",&S::outer_depth,&P::outer_depth,0,10000)),outer);
    add(combo("Profile","outer_profile",&S::outer_profile,&P::outer_profile,profiles),outer);
    add(profile(1,"Outer Bevel Profile"),[outer](const S& s) {return outer(s) && s.outer_profile==Profile::custom;});
  },[](const S& s) {return core::bevel_spans_outline(s.mode);});
  section("Corners",[&] {
    add(combo("Outer joins","corner",&S::corner,&P::corner,{"Miter","Bevel","Round"}),[](const S& s) {return core::bevel_has_outer(s.mode);});
    add(number("Miter limit","miter_limit",&S::miter_limit,&P::miter_limit,1,16,.1),[](const S& s) {
      return core::bevel_has_outer(s.mode) && s.corner==core::BevelCorner::miter;
    });
    add(check("Preserve thin faces","preserve_face",&S::preserve_face,&P::preserve_face),[](const S& s) {return s.mode!=Mode::outer;});
  });
  section("Edge lighting",[&] {
    add(number("Gloss","gloss",&S::gloss,&P::gloss,1,256));
    add(check("Custom gloss contour","use_gloss_profile",&S::use_gloss_profile,&P::use_gloss_profile));
    add(profile(2,"Gloss Contour"),[](const S& s) {return s.use_gloss_profile;});
    add(color("Highlight","highlight_color",&S::highlight_color,&P::highlight_color));
    add(number("Highlight opacity","highlight_opacity",&S::highlight_opacity,&P::highlight_opacity,0,1,1,100));
    add(blend("Highlight blend","highlight_blend",&S::highlight_blend,&P::highlight_blend));
    add(color("Shadow","shadow_color",&S::shadow_color,&P::shadow_color));
    add(pair(number("Shadow opacity","shadow_opacity",&S::shadow_opacity,&P::shadow_opacity,0,1,1,100),
        number("Shadow strength","shadow_strength",&S::shadow_strength,&P::shadow_strength,0,10,.1)));
    add(blend("Shadow blend","shadow_blend",&S::shadow_blend,&P::shadow_blend));
    add(check("Second light","second_light",&S::second_light,&P::second_light));
    const auto second=[](const S& s) {return s.second_light;};
    add(pair(number("Angle","second_azimuth",&S::second_azimuth,&P::second_azimuth,-3600,3600),
        number("Elevation","second_elevation",&S::second_elevation,&P::second_elevation,0,90)),second);
    add(color("Second light","second_color",&S::second_color,&P::second_color),second);
    add(number("Intensity","second_intensity",&S::second_intensity,&P::second_intensity,0,2,1,100),second);
  });
  section("Edge texture",[&] {
    add(check("Height texture","texture_enabled",&S::texture_enabled,&P::texture_enabled));
    const auto texture=[](const S& s) {return s.texture_enabled;};
    add(number("Depth","texture_amount",&S::texture_amount,&P::texture_amount,-1,1,1,100),texture);
    add(number("Scale","texture_scale",&S::texture_scale,&P::texture_scale,.1,10000),texture);
    add(number("Seed","texture_seed",&S::texture_seed,&P::texture_seed,0,2147483647),texture);
    add(number("Evolution","texture_evolution",&S::texture_evolution,&P::texture_evolution,0,1000,.1),texture);
  });
}

}  // namespace vecto::ui::windows
