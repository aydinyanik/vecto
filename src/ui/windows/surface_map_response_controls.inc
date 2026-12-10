std::vector<core::AnimationPropertyAddress> SurfaceMapEffectControls::point_addresses() const {
  std::vector<core::AnimationPropertyAddress> result;const auto entries=targets();if (entries.empty()) return result;
  const auto& primary=entries.front().settings.response;
  for (const auto& id:response_->selected_point_ids()) {
    const auto found=std::ranges::find(primary,id,&core::SplineProfilePoint::id);if (found==primary.end()) continue;
    const auto index=std::size_t(found-primary.begin());
    for (const auto& t:entries) {
      const auto& profile=t.settings.response;
      const auto mapped=core::corresponding_profile_index(index,primary.size(),profile.size());if (!mapped) return {};
#define PROFILE_FIELD(ID,MEMBER,LOW,HIGH) if(core::profile_animation_field_used(ID,*mapped,profile.size())) result.push_back({t.selection.definition,core::effect_animation_property(t.selection.effect,core::surface_response_field(profile[*mapped].id,ID))});
#include "vecto/core/profile_animation_fields.inc"
#undef PROFILE_FIELD
    }
  }return result;
}
void SurfaceMapEffectControls::setup_response() {
  const auto apply_profile=[this](const std::vector<core::SplineProfilePoint>& points,bool whole) {
    const auto entries=targets();if (entries.empty()) return core::ActionResult{false,"No selected Surface Map filter"};
    std::vector<core::EffectSelection> selection;for (const auto& t:entries) selection.push_back(t.selection);
    core::EffectProperties p;p.surface_response=core::SurfaceResponseProperties{selection.front().effect,points,whole};
    return editor_.effects.set_effect_properties(selection,p,whole?"Reset Reflection Response":"Edit Reflection Response");
  };
  response_=new SplineProfileEditor(editor_,SplineProfileEditor::Owner::effect,{},"Reflection Response",{},0,1,{},
      [this](std::vector<core::Uuid>) {bindings_.refresh();},[this] {refresh();changed_();},
      [this] {bindings_.refresh();previewed_();},failed_,this,
      [apply_profile](const auto& points,bool) {return apply_profile(points,false);});
  response_->setObjectName("surface_map.response");response_->setDefaultValue(core::default_surface_response());
  response_->setToolTip("X: face-on to grazing surface angle. Y: reflected fraction, from 0 to 1, scaled by Reflection Amount in both modes. In Refraction, reflection replaces transmission. This is not distance to the outline.");
  response_->setCurvePresentation(QPen(QColor("#C2C8C4"),2),{},true,true);
  response_->setWholeProfileApplyCallback([apply_profile](const auto& points,bool) {return apply_profile(points,true);});
  response_->setGestureCallbacks({[this] {return begin();},[this] {commit();},[this] {cancel();}});
  bindings_.leading(editor_,response_,{.animatable=true,.label="Reflection Response",.addresses=[this] {return point_addresses();},.compound=true},
      [this] {refresh();changed_();},failed_,response_);
  updates_.push_back([this](const Entries& entries) {
    const auto& first=entries.front().settings.response;response_->setProfile(first);auto count=first.size();bool endpoints_only{},mixed{};
    for (const auto& t:entries) {
      const auto& next=t.settings.response;count=std::min(count,next.size());endpoints_only|=first.size()!=next.size();
      mixed|=!std::ranges::equal(first,next,[](const auto& a,const auto& b) {
        return a.position==b.position && a.value==b.value && a.in_handle==b.in_handle && a.out_handle==b.out_handle;
      });
    }
    response_->setCorrespondingPointCount(count,endpoints_only);response_->setProperty("vectoMixed",mixed);
  });add(response_);
}
