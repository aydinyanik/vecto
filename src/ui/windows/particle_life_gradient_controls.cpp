#include "particle_life_gradient_controls.hpp"
#include "gradient_ramp_control.hpp"
#include "gradient_swatch_link_ui.hpp"
#include "compact_appearance_color_control.hpp"
#include "attribute_help.hpp"
#include "inspector_refresh.hpp"
#include "vecto/core/field_commands.hpp"
#include "vecto/core/color_commands.hpp"
#include "vecto/core/node_profile_animation.hpp"
#include "../numeric_field.hpp"
#include <QtCore/QSignalBlocker>
#include <QtCore/QTimer>
#include <QtWidgets/QVBoxLayout>
#include <QtWidgets/QFormLayout>
namespace vecto::ui::windows {
ParticleLifeGradientControls::ParticleLifeGradientControls(core::EditorServices& editor,
    std::function<void()> changed,std::function<void()> preview,std::function<void(QString)> failed,QWidget* parent,bool trail)
    :QWidget(parent),editor_(editor),trail_(trail),changed_(std::move(changed)),preview_(std::move(preview)),failed_(std::move(failed)),
      edit_(editor_,failed_,[this](const core::ActionResult& result){
        if(!result.ok)failed_(QString::fromStdString(result.message));
        QTimer::singleShot(0,this,[this]{refresh();changed_();});
      }) {
  const QString name=trail_?QStringLiteral("ParticleTrailGradient"):QStringLiteral("ParticleLifeGradient");
  const std::string help=trail_?"particles3d.trail_gradient":"particles3d.look_life";
  const char* gradient_edit=trail_?"Edit Particle Trail Gradient":"Edit Particle Life Gradient";
  setObjectName(name+"Controls");
  auto* layout=new QVBoxLayout(this);layout->setContentsMargins(4,4,4,4);layout->setAlignment(Qt::AlignTop);
  ramp_=new GradientRampControl({
      [this](const core::Uuid& id){selected_=id;refresh();},
      [this](double offset,core::Color value){
        auto next=stops_;
        core::GradientStop stop{core::make_uuid_v7(),offset,value};
        stop.interpolation=core::inserted_stop_interpolation(stops_,offset);
        next.insert(next.end()-1,stop);
        submit(next);
      },
      [this,gradient_edit]{return edit_.begin(gradient_edit);},
      [this](const core::Uuid& id,double offset){move(id,offset);},
      [this](const core::Uuid& id){auto next=stops_;std::erase_if(next,[&](const auto& stop){return stop.id==id;});submit(next);},
      [this]{edit_.commit();},[this]{edit_.cancel();},
      [this](const auto& value){return submit(value,true);},
      [this](const core::Uuid& id,double midpoint){shape(id,{},midpoint);}},this,
      {{{},0,{255,255,255,255}},{{},1,{255,255,255,255}}});
  bind_gradient_swatch_copy(editor_,*ramp_);
  ramp_->setObjectName(name+"Ramp");ramp_->setInterpolation(core::BlendColorSpace::linear_srgb);
  bind_attribute_help(ramp_,QString::fromStdString(trail_?help:help+".gradient"));layout->addWidget(ramp_);
  color_=new CompactAppearanceColorControl(trail_?"Trail Stop Color":"Life Stop Color",false,
      {[this]{return edit_.begin(trail_?"Edit Particle Trail Color":"Edit Particle Life Color");},[this](core::Color value){color(value);},
       [this]{edit_.commit();},[this]{edit_.cancel();},{}},this,{255,255,255,255});
  color_->setObjectName(name+"Color");
  color_->setSamplePreview([this](core::Color value){color(value,true);});
  color_->configureAnimation(editor_,[this]{return addresses("color");},changed_,failed_);
  bind_attribute_help(color_,QString::fromStdString(help+".stop.item.color"));layout->addWidget(color_);
  position_=new ui::ScrubbableDoubleSpinBox(this);position_->setObjectName(name+"Position");
  position_->setFieldLabel(trail_?"Trail Stop Position":"Life Stop Position");position_->setRange(0,100);position_->setDecimals(2);
  position_->setSuffix("%");position_->setDefaultValue(0);
  auto* form=new QFormLayout;form->setContentsMargins(0,0,0,0);form->addRow(trail_?"Along":"Age",position_);layout->addLayout(form);
  bindings_.formRow(editor_,*form,position_,{.animatable=true,.addresses=[this]{return addresses("offset");},
      .property=help+".stop.item.offset"},changed_,failed_);
  bindings_.leading(editor_,ramp_,{.animatable=true,.addresses=[this]{
      auto result=addresses("offset");auto colors=addresses("color");result.insert(result.end(),colors.begin(),colors.end());return result;
    },.property=trail_?help:help+".gradient",.compound=true},changed_,failed_,this);
  connect(position_,qOverload<double>(&QDoubleSpinBox::valueChanged),this,[this](double value){
    if(edit_.begin(trail_?"Move Particle Trail Stop":"Move Particle Life Stop"))move(selected_,value/100.);
  });
  connect(position_,&QDoubleSpinBox::editingFinished,this,[this]{edit_.commit();});
  position_->setEditingCanceledCallback([this]{edit_.cancel();});
  interpolation_=gradient_stop_interpolation_combo(this);
  interpolation_->setObjectName(name+"Interpolation");
  form->addRow(QStringLiteral("Blend"),interpolation_);
  bindings_.formRow(editor_,*form,interpolation_,{.animatable=true,.addresses=[this]{return addresses("interpolation");},
      .property=help+".stop.item.interpolation"},changed_,failed_);
  midpoint_=gradient_stop_midpoint_field(this);
  midpoint_->setObjectName(name+"Midpoint");
  form->addRow(QStringLiteral("Midpoint"),midpoint_);
  bindings_.formRow(editor_,*form,midpoint_,{.animatable=true,.addresses=[this]{return addresses("midpoint");},
      .property=help+".stop.item.midpoint"},changed_,failed_);
  connect(interpolation_,&QComboBox::activated,this,[this](int index){
    if(!edit_.begin(trail_?"Set Particle Trail Stop Interpolation":"Set Particle Life Stop Interpolation"))return;
    shape(selected_,gradient_stop_interpolation_at(interpolation_,index),{});
    edit_.commit();
  });
  connect(midpoint_,qOverload<double>(&QDoubleSpinBox::valueChanged),this,[this](double value){
    if(edit_.begin(trail_?"Set Particle Trail Stop Midpoint":"Set Particle Life Stop Midpoint"))
      shape(selected_,{},value/100.);
  });
  connect(midpoint_,&QDoubleSpinBox::editingFinished,this,[this]{edit_.commit();});
  midpoint_->setEditingCanceledCallback([this]{edit_.cancel();});
}
void ParticleLifeGradientControls::shape(const core::Uuid& id,std::optional<core::GradientStopInterpolation> interpolation,
                                         std::optional<double> midpoint) {
  auto next=stops_;
  const auto found=std::ranges::find(next,id,&core::GradientStop::id);
  if(found==next.end())return;
  if(interpolation)found->interpolation=*interpolation;
  if(midpoint)found->midpoint=std::clamp(*midpoint,core::kGradientMidpointMinimum,core::kGradientMidpointMaximum);
  submit(next);
}
const std::vector<core::GradientStop>* ParticleLifeGradientControls::stops(const core::Uuid& owner) const {
  const auto* group=editor_.session.displayed_document().find_group(owner);
  if(!group || !group->particles_3d)return nullptr;
  if(trail_)return group->particles_3d->role==core::Particle3DRole::trail?&group->particles_3d->trail_gradient:nullptr;
  return core::particle_3d_has_appearance(group->particles_3d->role)?&group->particles_3d->look_color_life:nullptr;
}
std::vector<core::AnimationPropertyAddress> ParticleLifeGradientControls::addresses(std::string_view field) const {
  const auto found=std::ranges::find(stops_,selected_,&core::GradientStop::id);
  if(found==stops_.end())return {};
  const auto index=std::size_t(found-stops_.begin());
  std::vector<core::AnimationPropertyAddress> result;
  for(const auto& owner:targets_) {
    const auto* values=stops(owner);if(!values)return {};
    const auto mapped=core::corresponding_profile_index(index,stops_.size(),values->size());if(!mapped)return {};
    const auto& id=(*values)[*mapped].id;
    result.push_back({owner,trail_?core::particle_trail_stop_property(id,field):core::particle_look_stop_property(id,field)});
  }
  return result;
}
bool ParticleLifeGradientControls::submit(const std::vector<core::GradientStop>& value,bool replace) {
  const bool active=bool(edit_);
  if(!active && !edit_.begin(trail_?"Edit Particle Trail Gradient":"Edit Particle Life Gradient"))return false;
  const bool ok=edit_.check(editor_.fields.set_particle_look_gradient(targets_,value,replace,trail_));
  if(ok){preview_();if(!active)edit_.commit();}
  return ok;
}
void ParticleLifeGradientControls::move(const core::Uuid& id,double offset) {
  auto next=stops_;const auto found=std::ranges::find(next,id,&core::GradientStop::id);
  if(found==next.end())return;
  found->offset=offset;submit(next);
}
void ParticleLifeGradientControls::color(core::Color value,bool rgb_only) {
  std::vector<core::AnimationSample> samples;
  for(const auto& address:addresses("color")) {
    auto next=value;
    if(rgb_only)if(const auto shown=core::animation_base_value(editor_.session.displayed_document(),address.owner,address.property))
      next.alpha=std::get<core::Color>(*shown).alpha;
    samples.push_back({{},address.owner,address.property,next});
  }
  if(edit_.check(editor_.colors.edit_color_values(samples,trail_?"Edit Particle Trail Color":"Edit Particle Life Color")))preview_();
}
void ParticleLifeGradientControls::refresh() {
  if(edit_ && editor_.session.transaction_active()){bindings_.refresh();return;}
  edit_.release();
  std::vector<core::Uuid> targets;
  const auto add=[&](const core::Uuid& id){
    if(stops(id) && std::ranges::find(targets,id)==targets.end())targets.push_back(id);
  };
  if(editor_.session.inspected_selection().primary)add(*editor_.session.inspected_selection().primary);
  for(const auto& id:editor_.session.inspected_selection().ordered)add(id);
  if(targets!=targets_){color_->cancelEditing();selected_={};}targets_=std::move(targets);
  setEnabled(!targets_.empty());if(targets_.empty())return;
  stops_=*stops(targets_.front());
  ramp_->setStops(stops_,selected_);selected_=ramp_->selectedStop();
  const auto colors=addresses("color");color_->setEnabled(!colors.empty());position_->setEnabled(!colors.empty());
  std::optional<core::Color> first;bool mixed=false;
  for(const auto& address:colors)if(const auto value=core::animation_base_value(editor_.session.displayed_document(),address.owner,address.property)) {
    const auto color=std::get<core::Color>(*value);if(!first)first=color;else mixed|=color!=*first;
  }
  if(first)color_->setColor(*first);
  color_->setMixedColor(mixed);
  {const QSignalBlocker blocker(position_);show_component_numeric_mixed(*position_,editor_.session.displayed_document(),addresses("offset"),100.);}
  bool shape_mixed=false;
  if(const auto selected=std::ranges::find(stops_,selected_,&core::GradientStop::id);selected!=stops_.end())
    for(const auto& owner:targets_) {
      const auto& other=*stops(owner);
      const auto index=core::corresponding_profile_index(std::size_t(selected-stops_.begin()),stops_.size(),other.size());
      if(index)shape_mixed|=other[*index].interpolation!=selected->interpolation || other[*index].midpoint!=selected->midpoint;
    }
  show_gradient_stop_shape(interpolation_,midpoint_,stops_,selected_,shape_mixed);
  bool gradient_mixed=false;
  for(const auto& owner:targets_) {
    const auto& other=*stops(owner);
    if(other.size()!=stops_.size()){gradient_mixed=true;continue;}
    for(std::size_t i=0;i<stops_.size();++i)
      gradient_mixed|=other[i].offset!=stops_[i].offset || other[i].color!=stops_[i].color ||
          other[i].interpolation!=stops_[i].interpolation || other[i].midpoint!=stops_[i].midpoint;
  }
  ramp_->setMixedValue(gradient_mixed);bindings_.refresh();InspectorRefresh::refresh_animation(color_);
}
}
