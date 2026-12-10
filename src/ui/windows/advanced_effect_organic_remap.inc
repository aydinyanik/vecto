std::vector<core::AnimationPropertyAddress> AdvancedEffectControls::organic_point_addresses() const {
  std::vector<core::AnimationPropertyAddress> result;
  if (!effect_ || effect_->type!=core::EffectType::organic_flow) return result;
  const auto entries=selected_intents(); const auto targets=selected_(effect_->type);
  if (entries.size()!=targets.size() || entries.empty()) return result;
  const auto& primary=entries.front()->organic_flow.source_remap;
  for (const auto& id:organic_source_remap_->selected_point_ids()) {
    const auto at=std::ranges::find(primary,id,&core::SplineProfilePoint::id); if (at==primary.end()) continue;
    for (std::size_t i=0;i<entries.size();++i) {
      const auto& profile=entries[i]->organic_flow.source_remap;
      const auto mapped=core::corresponding_profile_index(std::size_t(at-primary.begin()),primary.size(),profile.size());
      if (!mapped) return {};
#define PROFILE_FIELD(ID,MEMBER,LOW,HIGH) if (core::profile_animation_field_used(ID,*mapped,profile.size())) result.push_back({targets[i].definition,core::effect_animation_property(targets[i].effect,core::organic_source_remap_field(profile[*mapped].id,ID))});
#include "vecto/core/profile_animation_fields.inc"
#undef PROFILE_FIELD
    }
  }
  return result;
}
void AdvancedEffectControls::setup_organic_source_remap(QVBoxLayout* layout) {
  const auto apply=[this](const std::vector<core::SplineProfilePoint>& points,bool whole) {
    const auto targets=selected_(core::EffectType::organic_flow);
    if (targets.empty()) return core::ActionResult{false,"No selected Organic Flow effect"};
    core::EffectProperties p; p.organic_source_remap=core::OrganicSourceRemapProperties{targets.front().effect,points,whole};
    return editor_.effects.set_effect_properties(targets,p,whole?"Reset Source Remap":"Edit Source Remap");
  };
  organic_source_remap_=new SplineProfileEditor(editor_,SplineProfileEditor::Owner::effect,{},"Source Remap",{},0,1,{},
      [this](std::vector<core::Uuid>) {animation_controls_.refresh();},[this] {refresh_after_edit();},
      [this] {animation_controls_.refresh(); previewed_();},failed_,organic_flow_,
      [apply](const auto& points,bool) {return apply(points,false);});
  organic_source_remap_->setObjectName("organic_flow.source_remap");
  organic_source_remap_->setDefaultValue({{core::make_uuid_v7(),0,0,{}, {1.0/3,1.0/3}},
      {core::make_uuid_v7(),1,1,{-1.0/3,-1.0/3},{}}});
  organic_source_remap_->setToolTip("Maps the selected source channel to reaction influence. The output keeps the source image colors.");
  organic_source_remap_->setWholeProfileApplyCallback([apply](const auto& points,bool) {return apply(points,true);});
  organic_source_remap_->setGestureCallbacks({[this] {return begin_gesture();},[this] {commit_gesture();},[this] {cancel_gesture();}});
  animation_controls_.leading(editor_,organic_source_remap_,{.animatable=true,.label="Source Remap",
      .addresses=[this] {return organic_point_addresses();},.compound=true},[this] {refresh_after_edit();},failed_,organic_source_remap_);
  layout->addWidget(organic_source_remap_);
}
