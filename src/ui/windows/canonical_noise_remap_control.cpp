#include "canonical_noise_remap_control.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/appearance_commands.hpp"
#include "vecto/core/effect_commands.hpp"

namespace vecto::ui::windows {

CanonicalNoiseRemapControl::CanonicalNoiseRemapControl(core::EditorServices& editor,NoiseAnimationAddresses addresses,
    std::function<void()> changed,std::function<void()> preview,std::function<void(QString)> failed,QWidget* parent,
    std::function<core::ActionResult(const core::ScalarNoiseProperties&)> apply_override)
  : QWidget(parent),editor_(editor),addresses_(std::move(addresses)),changed_(std::move(changed)),
      preview_(std::move(preview)),failed_(std::move(failed)),apply_override_(std::move(apply_override)) {
  setObjectName(QStringLiteral("CanonicalNoiseRemap"));
  layout_=new QVBoxLayout(this); layout_->setContentsMargins(0,0,0,0); layout_->setAlignment(Qt::AlignTop);
  layout_->addWidget(new QLabel(QStringLiteral("Remap"),this));
}

void CanonicalNoiseRemapControl::refresh() {
  if(curve_ && curve_->gestureActive()) {if(key_) key_->refresh(); return;}
  std::vector<core::AnimationPropertyAddress> targets;
  for(auto address:addresses_("frequency")) {
    if(!address.property.ends_with("frequency")) continue;
    address.property.resize(address.property.size()-std::string_view("frequency").size());
    if(core::canonical_noise_target(editor_.session.displayed_document(),address.owner,address.property) &&
        std::ranges::find(targets,address)==targets.end()) targets.push_back(std::move(address));
  }
  setVisible(!targets.empty());
  if(targets.empty()) return;
  const auto target=targets.front();
  const auto profile=core::canonical_noise_target(editor_.session.displayed_document(),target.owner,target.property)->remap;
  std::vector<std::string> structure;
  for(const auto& address:targets) {structure.push_back(address.owner.text());structure.push_back(address.property);}
  if(refresh_.update(editor_, {}, std::move(structure), true)) {
    refresh_profile(targets);
    if(key_) key_->refresh();
    return;
  }
  std::vector<core::Uuid> selection;
  if(curve_) {
    if(current_==target) selection=curve_->selected_point_ids();
    layout_->removeWidget(curve_); curve_->hide(); curve_->deleteLater();
  }
  if(current_!=target) empty_profile_=default_points_with_ids(linear_profile_default(-1.0,1.0),{});
  current_=target;
  const auto visible=profile.empty() ? empty_profile_ : profile;
  curve_=new SplineProfileEditor(editor_,SplineProfileEditor::Owner::noise,target.owner,"noise.remap",visible,
      -1.0,1.0,std::move(selection),[this](auto){if(key_) key_->refresh();},
      [this] {QTimer::singleShot(0,this,[this] {
        const QPointer<CanonicalNoiseRemapControl> alive(this); changed_(); if(alive) refresh();
      });},[this] { if(key_) key_->refresh(); preview_(); },failed_,this,
      [this,targets](const auto& points,bool) {return apply(targets,points);});
  curve_->setWholeProfileApplyCallback([this,targets](const auto& points,bool) {return apply(targets,points,true);});
  refresh_profile(targets);
  key_=bind_authored_key(editor_,{.animatable=true,.label=QStringLiteral("Noise Remap"),
    .addresses=[this,targets] {
      std::vector<core::AnimationPropertyAddress> result;
      if(!curve_ || !curve_->isEnabled()) return result;
      const auto& target=targets.front();
      const auto* noise=core::canonical_noise_target(editor_.session.document(),target.owner,target.property);
      if(!noise) return result;
      for(const auto& id:curve_->selected_point_ids()) {
        const auto found=std::ranges::find(noise->remap,id,&core::SplineProfilePoint::id);
        if(found==noise->remap.end()) continue;
        const auto index=static_cast<std::size_t>(found-noise->remap.begin());
        for(const auto& address:targets) {
          const auto* other=core::canonical_noise_target(editor_.session.document(),address.owner,address.property);
          if(!other || other->remap.size()<2) return std::vector<core::AnimationPropertyAddress>{};
          const auto corresponding=core::corresponding_profile_index(index,noise->remap.size(),other->remap.size());
          if(!corresponding) return std::vector<core::AnimationPropertyAddress>{};
          const auto mapped=*corresponding;
#define PROFILE_FIELD(ID,MEMBER,LOW,HIGH) if(core::profile_animation_field_used(ID,mapped,other->remap.size())) result.push_back({address.owner,address.property+core::noise_profile_field(other->remap[mapped].id,ID)});
#include "vecto/core/profile_animation_fields.inc"
#undef PROFILE_FIELD
        }
      }
      return result;
    },.compound=true},[this]{changed_();},failed_,curve_,curve_);
  layout_->addWidget(curve_); key_->refresh();
}

void CanonicalNoiseRemapControl::refresh_profile(const std::vector<core::AnimationPropertyAddress>& targets) {
  const auto& doc=editor_.session.displayed_document();
  const auto& first=*core::canonical_noise_target(doc,targets.front().owner,targets.front().property);
  bool compatible=true,mixed=false,endpoints_only=false;
  auto shared_count=first.remap.size();
  for(const auto& address:targets) {
    const auto* other=core::canonical_noise_target(doc,address.owner,address.property);
    if(!other) {compatible=false;continue;}
    shared_count=std::min(shared_count,other->remap.size());
    if(other->remap.size()!=first.remap.size()) {
      endpoints_only=true;
      compatible&=first.remap.size()>=2 && other->remap.size()>=2;
      continue;
    }
    for(std::size_t i=0;i<first.remap.size();++i) {
      auto point=other->remap[i];point.id=first.remap[i].id;
      mixed|=point!=first.remap[i];
    }
  }
  curve_->setProfile(first.remap.empty() ? empty_profile_ : first.remap);
  curve_->setEnabled(compatible);
  curve_->setCorrespondingPointCount(shared_count,endpoints_only);
  curve_->setProperty("vectoMixed",mixed || endpoints_only || !compatible);
  curve_->setToolTip(!compatible ? QStringLiteral("Materialize empty Noise remaps before editing them with authored profiles.") :
      endpoints_only ? QStringLiteral("Different point counts: endpoints and shared interior ordinals edit/key together; unmatched points stay owner-local. Reset cannot remove animated points.") :
      QStringLiteral("Signed Noise output remap"));
}

core::ActionResult CanonicalNoiseRemapControl::apply(const std::vector<core::AnimationPropertyAddress>& targets,
    const std::vector<core::SplineProfilePoint>& points,bool replace_values) {
  core::ScalarNoiseProperties patch; patch.remap=points;patch.remap_replace_values=replace_values;
  if(apply_override_) return apply_override_(patch);
  std::vector<core::AppearanceEntrySelection> fills,strokes;
  std::vector<core::EffectSelection> effects;
  std::optional<core::EffectType> effect_type;
  for(const auto& target:targets) {
    bool found=false;
    const core::AppearanceTarget appearance{editor_.session.document().appearance.find_style_definition(target.owner)
        ? core::AppearanceOwnerKind::style_definition : core::AppearanceOwnerKind::base,target.owner};
    if(const auto* entries=editor_.session.document().appearance.appearance_entries(appearance)) for(const auto& entry:*entries)
      if(target.property==core::material_noise_animation_property(entry.id,{})) {
        (entry.kind==core::AppearanceEntryKind::stroke ? strokes : fills).push_back({appearance,entry.id});found=true;break;
      }
    if(const auto* entries=editor_.session.document().effects.effect_entries(target.owner)) for(const auto& effect:*entries)
      if(target.property=="effect."+effect.id.text()+".noise.") {
        if (effect_type && *effect_type != effect.type) return {false,"Select compatible Noise remap targets"};
        effect_type = effect.type;
        effects.push_back({target.owner,effect.id});found=true;break;
      }
    if(!found) return {false,"Noise remap target is no longer available"};
  }
  if(!fills.empty() && effects.empty() && strokes.empty())
    return editor_.appearance.set_material_properties(fills,{.noise_settings=patch},"Edit Noise Remap");
  if(!strokes.empty() && effects.empty() && fills.empty())
    return editor_.appearance.set_path_gradient_properties(strokes,{.noise_settings=patch});
  if(!effects.empty() && fills.empty() && strokes.empty()) {
    core::EffectProperties properties;
    if (effect_type == core::EffectType::transition) properties.transition_noise_settings = patch;
    else if (effect_type == core::EffectType::organic_flow) properties.organic_flow_noise_settings = patch;
    else if (effect_type == core::EffectType::noise) properties.texture_noise_settings = patch;
    else properties.noise_deform_settings = patch;
    return editor_.effects.set_effect_properties(effects,properties,"Edit Noise Remap");
  }
  return {false,"Select compatible Noise remap targets"};
}

}  // namespace vecto::ui::windows
