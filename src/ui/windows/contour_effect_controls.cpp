#include "contour_effect_controls.hpp"
#include "attribute_group_header.hpp"
#include "property_layout.hpp"
#include "vecto/core/effect_commands.hpp"

namespace vecto::ui::windows {

ContourEffectControls::ContourEffectControls(core::EditorServices& editor,SelectionProvider selected,
    std::function<void()> changed,std::function<void()> previewed,
    std::function<void(QString)> failed,QWidget* parent)
  : QWidget(parent),editor_(editor),selected_(std::move(selected)),changed_(std::move(changed)),
      previewed_(std::move(previewed)),failed_(std::move(failed)) {
  setObjectName("ContourEffectControls");setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Maximum);
  layout_=new QVBoxLayout(this);layout_->setContentsMargins(0,0,0,0);layout_->setSpacing(5);layout_->setAlignment(Qt::AlignTop);
  add(combo("Source","source",&S::source,&P::source,{"Luminosity","Hue","Saturation","R","G","B","A"}));
  // Contours is the shared FX page title; related values share rows, then Color and Source Remap.
  add(combo("Starting Point","start",&S::start,&P::start,{"Center","Max","Min"}));
  add(combo("Distribution","distribution",&S::distribution,&P::distribution,{"Divide","Spacing"}));
  auto* amount=number("Amount","amount",&S::amount,&P::amount,1,256,1);add(amount);
  auto* spacing=number("Spacing","spacing",&S::spacing,&P::spacing,0,1,.01);
  add(spacing,[](const S& c) {return c.distribution==core::ContourDistribution::spacing;});
  pair_property_rows(layout_,amount,spacing);
  auto* offset=number("Offset","offset",&S::offset,&P::offset,-100,100,.01);add(offset);
  auto* thickness=number("Thickness","thickness",&S::thickness,&P::thickness,0,1000,.1);add(thickness);
  pair_property_rows(layout_,offset,thickness);
  auto* wrap=check("Wrap Offset","wrap_offset",&S::wrap_offset,&P::wrap_offset);add(wrap);
  auto* remove=check("Remove Input","remove_input",&S::remove_input,&P::remove_input);add(remove);
  pair_property_rows(layout_,wrap,remove);
  add(new AttributeGroupTitle("Color",this));
  add(check("Gradient Ramp","gradient",&S::gradient,&P::gradient));
  setup_colors();
  add(number("Ramp Repetitions","ramp_repetitions",&S::ramp_repetitions,&P::ramp_repetitions,.01,100,.1),[](const S& c) {return c.gradient;});
  layout_->addWidget(new AttributeGroupTitle("Source Remap",this));setup_remap();hide();
}

ContourEffectControls::~ContourEffectControls() {
  destroying_=true;gradient_tools_->cancelSampling();
  for(auto* color:{color_,stop_color_}) if(color) color->cancelEditing();
  if(gesture_ && editor_.session.transaction_active()) (void)editor_.session.cancel_transaction();
}

bool ContourEffectControls::gestureActive() const {return static_cast<bool>(gesture_) || (remap_ && remap_->gestureActive());}

void ContourEffectControls::setEffect(const core::EffectEntry* effect) {
  if(gestureActive() && editor_.session.transaction_active()) return;
  active_=effect && effect->type==core::EffectType::contour_lines;
  if(!active_) gradient_tools_->cancelSampling();
  setVisible(active_);if(active_) refresh();
}

auto ContourEffectControls::targets() const -> Entries {
  Entries result;
  for(const auto& t:gesture_?gesture_.effects():selected_(core::EffectType::contour_lines)) {
    if(std::ranges::any_of(result,[&](const auto& value) {return value.selection==t;})) continue;
    const auto* entries=editor_.session.displayed_document().effects.effect_entries(t.definition, t.effect);if(!entries) continue;
    const auto found=std::ranges::find(*entries,t.effect,&core::EffectEntry::id);
    if(found!=entries->end() && found->type==core::EffectType::contour_lines) result.push_back({t,found->contour});
  }
  return result;
}

std::vector<core::AnimationPropertyAddress> ContourEffectControls::addresses(std::string_view name) const {
  std::vector<core::AnimationPropertyAddress> result;
  for(const auto& t:targets()) result.push_back({t.selection.definition,core::effect_animation_property(t.selection.effect,name)});
  return result;
}

void ContourEffectControls::bind(QWidget* field,const char* name) {
  const auto id=std::string("contour.")+name;field->setObjectName(QString::fromStdString(id));
  bindings_.leading(editor_,field,{.animatable=true,.addresses=[this,id] {return addresses(id);},.property=id},
      [this] {refresh();changed_();},failed_,this);
}

core::EffectProperties ContourEffectControls::properties(const P& patch) {core::EffectProperties p;p.contour=patch;return p;}

void ContourEffectControls::add(QWidget* widget,std::function<bool(const S&)> predicate) {
  layout_->addWidget(widget);if(predicate) visibility_.push_back({widget,std::move(predicate)});
}

QWidget* ContourEffectControls::row(const char* label,QWidget* field) {
  auto* widget=new QWidget(this);auto* layout=new QHBoxLayout(widget);layout->setContentsMargins(0,0,0,0);layout->setSpacing(5);
  auto* caption=new QLabel(label,widget);caption->setBuddy(field);layout->addWidget(caption);layout->addWidget(field,1);return widget;
}

bool ContourEffectControls::begin() {
  return gesture_.begin_effects("Edit Contour Lines",[this]() -> const Entries& {return gesture_start_=targets();});
}

bool ContourEffectControls::submit(const std::vector<core::EffectSelection>& selection,const core::EffectProperties& p) {
  return gesture_.check(editor_.effects.set_effect_properties(selection,p));
}

bool ContourEffectControls::stream(const core::EffectProperties& p) {
  if(refreshing_ || !begin() || !submit(gesture_.effects(),p)) return false;previewed_();return true;
}

void ContourEffectControls::apply(const core::EffectProperties& p) {if(refreshing_) return;if(gesture_) commit();if(stream(p)) commit();}

void ContourEffectControls::finish(const core::ActionResult& result) {
  if(destroying_) return;refresh();if(!result.ok) failed_(QString::fromStdString(result.message));else changed_();
}

void ContourEffectControls::commit() {gesture_.commit();}

void ContourEffectControls::cancel() {gesture_.cancel();}

void ContourEffectControls::refresh_values() {
  if(gestureActive()) return;const auto entries=targets();if(entries.empty()) return;
  for(const auto& update:updates_) update(entries);
  for(const auto& [widget,predicate]:visibility_)
    widget->setVisible(std::ranges::all_of(entries,[&](const auto& t) {return predicate(t.settings);}));
  bindings_.refresh();
}

void ContourEffectControls::refresh() {
  if(!active_ || gestureActive()) return;refreshing_=true;std::vector<std::string> structure;
  for(const auto& t:targets()) {structure.push_back(t.selection.definition.text());structure.push_back(t.selection.effect.text());}
  if(!refresh_.update(editor_,{},std::move(structure),true)) refresh_.bind_sampled([this] {refresh_values();});
  refreshing_=false;
}

std::vector<core::AnimationPropertyAddress> ContourEffectControls::stop_addresses(std::string_view field) const {
  std::vector<core::AnimationPropertyAddress> result;
  const auto stop=std::ranges::find(stops_,selected_stop_,&core::GradientStop::id);if(stop==stops_.end()) return result;
  const auto index=std::size_t(stop-stops_.begin());
  for(const auto& t:targets()) {
    if(t.settings.stops.size()!=stops_.size()) return {};
    result.push_back({t.selection.definition,core::effect_animation_property(t.selection.effect,
        core::noise_texture_stop_field(t.settings.stops[index].id,field))});
  }return result;
}

void ContourEffectControls::setup_colors() {
  color_=new CompactAppearanceColorControl("Contour Color",false,{[this] {return begin();},
      [this](core::Color value) {P p;p.color=value;stream(properties(p));},
      [this] {commit();},[this] {cancel();},{},{}},this,S{}.color);
  color_->setObjectName("contour.color");
  color_->configureAnimation(editor_,[this] {return addresses("contour.color");},[this] {refresh();changed_();},failed_);
  color_->setSamplePreview([this](core::Color value) {
    if(!begin()) return;
    for(const auto& t:gesture_start_) {auto sample=value;sample.alpha=t.settings.color.alpha;P p;p.color=sample;
      if(!submit({t.selection},properties(p))) return;}
    previewed_();
  });
  add(row("Color",color_),[](const S& c) {return !c.gradient;});
  auto* colors=new QWidget(this);auto* layout=new QVBoxLayout(colors);layout->setContentsMargins(0,0,0,0);layout->setSpacing(5);
  add(colors,[](const S& c) {return c.gradient;});
  ramp_=new GradientRampControl({
      [this](const core::Uuid& id) {selected_stop_=id;refresh_values();},
      [this](double offset,core::Color color) {
        auto next=stops_;const auto id=core::make_uuid_v7();
        core::GradientStop stop{id,offset,color};
        stop.interpolation=core::inserted_stop_interpolation(stops_,offset);
        next.push_back(stop);
        if(stream({.contour_stops=next})) {selected_stop_=id;commit();}
      },[this] {return begin();},
      [this](const core::Uuid& id,double value) {stream({.contour_stop=core::NoiseTextureStopProperties{.stop=id,.offset=value}});},
      [this](const core::Uuid& id) {auto next=stops_;std::erase_if(next,[&](const auto& stop) {return stop.id==id;});stream({.contour_stops=next});},
      [this] {commit();},[this] {cancel();},
      [this](const auto& value) {return stream({.contour_stops=default_points_with_ids(value,stops_),.contour_stops_replace_values=true});},
      [this](const core::Uuid& id,double value) {
        stream({.contour_stop=core::NoiseTextureStopProperties{.stop=id,.midpoint=value}});
      }
    },colors,core::default_gradient_stops({0,0,0,255}));
  ramp_->setObjectName("contour.ramp");
  gradient_tools_=new EffectGradientTools(editor_,ramp_,{
      [this] {std::vector<core::EffectSelection> result;for(const auto& t:targets()) result.push_back(t.selection);return result;},
      [this] {return begin();},[this](const auto& edit) {return stream(edit);},
      [this] {commit();},[this] {cancel();},[this] {refresh();changed_();},failed_,
      [this](const core::GradientStop& stop) {
        auto next=stops_;next.push_back(stop);
        if(!stream({.contour_stops=next})) return false;
        selected_stop_=stop.id;
        return true;
      }},colors);
  layout->addWidget(gradient_tools_);
  stop_color_=new CompactAppearanceColorControl("Contour Stop",false,{[this] {return begin();},
      [this](core::Color value) {stream({.contour_stop=core::NoiseTextureStopProperties{.stop=selected_stop_,.color=value}});},
      [this] {commit();},[this] {cancel();},{},{}},colors,core::GradientStop{}.color);
  stop_color_->setObjectName("contour.stop.color");layout->addWidget(stop_color_);
  stop_color_->configureAnimation(editor_,[this] {return stop_addresses("color");},[this] {refresh();changed_();},failed_);
  stop_color_->setSamplePreview([this](core::Color value) {
    if(!begin()) return;const auto found=std::ranges::find(stops_,selected_stop_,&core::GradientStop::id);
    if(found==stops_.end()) return;const auto index=std::size_t(found-stops_.begin());
    for(const auto& t:gesture_start_) {const auto& stop=t.settings.stops[index];auto sample=value;sample.alpha=stop.color.alpha;
      if(!submit({t.selection},{.contour_stop=core::NoiseTextureStopProperties{.stop=stop.id,.color=sample}})) return;}
    previewed_();
  });
  position_=new ui::ScrubbableDoubleSpinBox(colors);position_->setObjectName("contour.stop.offset");
  position_->setFieldLabel("Position");position_->setAccessibleName("Contour Stop Position");position_->setRange(0,1);
  position_->setDecimals(3);position_->setDefaultValue(0);position_->setSingleStep(.01);
  position_->setScrubStep(.01);position_->setScrubModifierSteps(.001,.1);layout->addWidget(position_);
  bindings_.leading(editor_,position_,{.animatable=true,.addresses=[this] {return stop_addresses("offset");}},
      [this] {refresh();changed_();},failed_,colors);
  connect(position_,qOverload<double>(&QDoubleSpinBox::valueChanged),this,[this](double value) {
    if(!refreshing_) stream({.contour_stop=core::NoiseTextureStopProperties{.stop=selected_stop_,.offset=value}});
  });
  connect(position_,&QDoubleSpinBox::editingFinished,this,[this] {commit();});position_->setEditingCanceledCallback([this] {cancel();});
  auto* shape_row = new QHBoxLayout;
  shape_row->setContentsMargins(0, 0, 0, 0);
  shape_row->setSpacing(5);
  interpolation_ = gradient_stop_interpolation_combo(colors);
  interpolation_->setObjectName("contour.stop.interpolation");
  midpoint_ = gradient_stop_midpoint_field(colors);
  midpoint_->setObjectName("contour.stop.midpoint");
  if (auto* key = bindings_.leading(editor_, interpolation_, {.animatable = true,
          .addresses = [this] { return stop_addresses("interpolation"); }},
          [this] { refresh(); changed_(); }, failed_, colors))
    shape_row->addWidget(key);
  shape_row->addWidget(interpolation_, 1);
  if (auto* key = bindings_.leading(editor_, midpoint_, {.animatable = true,
          .addresses = [this] { return stop_addresses("midpoint"); }},
          [this] { refresh(); changed_(); }, failed_, colors))
    shape_row->addWidget(key);
  shape_row->addWidget(midpoint_, 1);
  layout->addLayout(shape_row);
  connect(interpolation_, &QComboBox::activated, this, [this](int index) {
    apply({.contour_stop = core::NoiseTextureStopProperties{.stop = selected_stop_,
        .interpolation = gradient_stop_interpolation_at(interpolation_, index)}});
  });
  connect(midpoint_, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this](double value) {
    if (!refreshing_) stream({.contour_stop = core::NoiseTextureStopProperties{.stop = selected_stop_, .midpoint = value / 100}});
  });
  connect(midpoint_, &QDoubleSpinBox::editingFinished, this, [this] { commit(); });
  midpoint_->setEditingCanceledCallback([this] { cancel(); });
  updates_.push_back([this,colors](const Entries& entries) {
    gradient_tools_->refresh();
    const auto& first=entries.front().settings;color_->setColor(first.color);
    color_->setMixedColor(std::ranges::any_of(entries,[&](const auto& t) {return t.settings.color!=first.color;}));
    const bool compatible=std::ranges::all_of(entries,[&](const auto& t) {return t.settings.stops.size()==first.stops.size();});
    colors->setEnabled(compatible);colors->setToolTip(compatible?"":"Select matching ramp stop counts to edit ramps together.");
    stops_=first.stops;ramp_->setStops(stops_,selected_stop_);selected_stop_=ramp_->selectedStop();
    bool mixed=!compatible;
    if(compatible) for(const auto& t:entries) for(std::size_t i=0;i<stops_.size();++i)
      mixed|=stops_[i].offset!=t.settings.stops[i].offset || stops_[i].color!=t.settings.stops[i].color ||
          stops_[i].interpolation!=t.settings.stops[i].interpolation || stops_[i].midpoint!=t.settings.stops[i].midpoint;
    ramp_->setProperty("vectoMixed",mixed);
    const auto stop=std::ranges::find(stops_,selected_stop_,&core::GradientStop::id);if(stop==stops_.end()) return;
    const auto index=std::size_t(stop-stops_.begin());bool mixed_color{},mixed_position{};
    if(compatible) for(const auto& t:entries) {mixed_color|=stop->color!=t.settings.stops[index].color;mixed_position|=stop->offset!=t.settings.stops[index].offset;}
    stop_color_->setColor(stop->color);stop_color_->setMixedColor(mixed_color);set_numeric_mixed(*position_,mixed_position,stop->offset);
    bool mixed_shape{};
    if (compatible)
      for (const auto& t : entries)
        mixed_shape |= stop->interpolation != t.settings.stops[index].interpolation ||
            stop->midpoint != t.settings.stops[index].midpoint;
    show_gradient_stop_shape(interpolation_, midpoint_, stops_, selected_stop_, mixed_shape);
  });
}

QWidget* ContourEffectControls::check(const char* label,const char* name,bool S::* member,std::optional<bool> P::* edit) {
  auto* field=new MixedStateCheckBox(label,this,S{}.*member);field->setAccessibleName(label);bind(field,name);
  updates_.push_back([field,member](const Entries& entries) {
    const bool first=entries.front().settings.*member;
    const bool mixed=std::ranges::any_of(entries,[&](const auto& t) {return t.settings.*member!=first;});
    const QSignalBlocker blocker(field);field->setCheckState(mixed?Qt::PartiallyChecked:first?Qt::Checked:Qt::Unchecked);
  });
  connect(field,&QCheckBox::checkStateChanged,this,[this,edit](Qt::CheckState value) {
    if(refreshing_ || value==Qt::PartiallyChecked) return;P p;p.*edit=value==Qt::Checked;apply(properties(p));
  });return field;
}

std::vector<core::AnimationPropertyAddress> ContourEffectControls::point_addresses() const {
  std::vector<core::AnimationPropertyAddress> result;const auto entries=targets();if(entries.empty()) return result;
  const auto& primary=entries.front().settings.remap;
  for(const auto& id:remap_->selected_point_ids()) {
    const auto found=std::ranges::find(primary,id,&core::SplineProfilePoint::id);if(found==primary.end()) continue;
    const auto index=std::size_t(found-primary.begin());
    for(const auto& t:entries) {
      const auto& profile=t.settings.remap;
      const auto mapped=core::corresponding_profile_index(index,primary.size(),profile.size());if(!mapped) return {};
#define PROFILE_FIELD(ID,MEMBER,LOW,HIGH) if(core::profile_animation_field_used(ID,*mapped,profile.size())) result.push_back({t.selection.definition,core::effect_animation_property(t.selection.effect,core::contour_remap_field(profile[*mapped].id,ID))});
#include "vecto/core/profile_animation_fields.inc"
#undef PROFILE_FIELD
    }
  }return result;
}

void ContourEffectControls::setup_remap() {
  const auto apply_profile=[this](const std::vector<core::SplineProfilePoint>& points,bool whole) {
    const auto entries=targets();if(entries.empty()) return core::ActionResult{false,"No selected Contour Lines filter"};
    std::vector<core::EffectSelection> selection;for(const auto& t:entries) selection.push_back(t.selection);
    core::EffectProperties p;p.contour_remap=core::ContourRemapProperties{selection.front().effect,points,whole};
    return editor_.effects.set_effect_properties(selection,p,whole?"Reset Contour Remap":"Edit Contour Remap");
  };
  remap_=new SplineProfileEditor(editor_,SplineProfileEditor::Owner::effect,{},"Source Remap",{},0,1,{},
      [this](std::vector<core::Uuid>) {bindings_.refresh();},[this] {refresh();changed_();},
      [this] {bindings_.refresh();previewed_();},failed_,this,
      [apply_profile](const auto& points,bool) {return apply_profile(points,false);});
  remap_->setObjectName("contour.remap");remap_->setDefaultValue(linear_profile_default(0,1));
  remap_->setCurvePresentation(QPen(QColor("#C2C8C4"),2),{},true,true);
  remap_->setWholeProfileApplyCallback([apply_profile](const auto& points,bool) {return apply_profile(points,true);});
  remap_->setGestureCallbacks({[this] {return begin();},[this] {commit();},[this] {cancel();}});
  bindings_.leading(editor_,remap_,{.animatable=true,.label="Source Remap",.addresses=[this] {return point_addresses();},.compound=true},
      [this] {refresh();changed_();},failed_,remap_);
  updates_.push_back([this](const Entries& entries) {
    const auto& first=entries.front().settings.remap;remap_->setProfile(first);auto count=first.size();bool endpoints_only{},mixed{};
    for(const auto& t:entries) {
      const auto& next=t.settings.remap;count=std::min(count,next.size());endpoints_only|=first.size()!=next.size();
      mixed|=!std::ranges::equal(first,next,[](const auto& a,const auto& b) {
        return a.position==b.position && a.value==b.value && a.in_handle==b.in_handle && a.out_handle==b.out_handle;
      });
    }
    remap_->setCorrespondingPointCount(count,endpoints_only);remap_->setProperty("vectoMixed",mixed);
  });add(remap_);
}

}  // namespace vecto::ui::windows
