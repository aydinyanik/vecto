#include "vecto/core/editor_core.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/authored_property.hpp"
#include "vecto/core/field_commands.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/node_profile_animation.hpp"
#include "vecto/application/authored_color_edit.hpp"
#include <algorithm>

namespace vecto::core {
namespace {
template<class D> auto* stops_in(D& doc,const Uuid& owner,bool trail) {
  auto* group=find_in<GroupIntent>(doc,owner);
  using Stops=decltype(&group->particles_3d->look_color_life);
  if(!group || !group->particles_3d)return Stops{};
  if(trail)return group->particles_3d->role==Particle3DRole::trail?&group->particles_3d->trail_gradient:Stops{};
  return particle_3d_has_appearance(group->particles_3d->role)?&group->particles_3d->look_color_life:Stops{};
}
const std::vector<GradientStop>* stops(const Document& doc,const Uuid& owner,bool trail) {return stops_in(doc,owner,trail);}
std::optional<std::vector<GradientStop>> corresponding(const std::vector<GradientStop>& primary,
    const std::vector<GradientStop>& target,const std::vector<GradientStop>& requested,bool first,bool replace) {
  if(replace)return profile_replacement_with_ids(requested,target,first);
  if(primary.size()!=target.size()) {
    if(requested.size()!=primary.size())return {};
    auto result=target;
    for(std::size_t i=0;i<primary.size();++i) {
      if(requested[i].id!=primary[i].id)return {};
      if(requested[i]==primary[i])continue;
      const auto index=corresponding_profile_index(i,primary.size(),target.size());if(!index)return {};
      if(requested[i].offset!=primary[i].offset)result[*index].offset=requested[i].offset;
      if(requested[i].color!=primary[i].color)result[*index].color=requested[i].color;
      if(requested[i].interpolation!=primary[i].interpolation)result[*index].interpolation=requested[i].interpolation;
      if(requested[i].midpoint!=primary[i].midpoint)result[*index].midpoint=requested[i].midpoint;
    }
    return result;
  }
  auto result=requested;
  for(auto& stop:result) {
    const auto found=std::ranges::find(primary,stop.id,&GradientStop::id);
    if(found==primary.end()) {if(!first)stop.id=make_uuid_v7();continue;}
    const auto& peer=target[std::size_t(found-primary.begin())];stop.id=peer.id;
    if(stop.offset==found->offset)stop.offset=peer.offset;
    if(stop.color==found->color)stop.color=peer.color;
    if(stop.interpolation==found->interpolation)stop.interpolation=peer.interpolation;
    if(stop.midpoint==found->midpoint)stop.midpoint=peer.midpoint;
  }
  return result;
}
}
ActionResult FieldCommands::set_particle_look_gradient(const std::vector<Uuid>& targets,
    const std::vector<GradientStop>& requested,bool replace_values,bool trail) {
  const auto failure=[](std::string message){return ActionResult{false,std::move(message)};};
  if(!editor_.session_.document_open || targets.empty())return failure(trail?"Select a 3D particle Trail":"Select a 3D particle Emitter or Group");
  const auto stop_property=[trail](const Uuid& stop,std::string_view field) {
    return trail?particle_trail_stop_property(stop,field):particle_look_stop_property(stop,field);
  };
  const auto& source=editor_.session_.document;
  const auto& displayed=editor_.session.evaluated_document();
  const auto* primary=stops(displayed,targets.front(),trail);
  if(!primary || requested.size()<2 || requested.size()>256)return failure("A gradient needs 2–256 stops");
  Document candidate=source;
  for(const auto& owner:targets) {
    const auto* base=stops(source,owner,trail);const auto* shown=stops(displayed,owner,trail);
    if(!base || !shown || source.effective_lock(owner,LockScope::full_branch) ||
        source.effective_lock(owner,LockScope::hierarchy))return failure("A selected Look is missing or locked");
    auto mapped=corresponding(*primary,*shown,requested,owner==targets.front(),replace_values);
    if(!mapped)return failure("Gradient edits need corresponding stops; topology needs matching stop counts");
    for(const auto& old:*base) if(std::ranges::find(*mapped,old.id,&GradientStop::id)==mapped->end()) {
      const auto prefix=stop_property(old.id,{});
      if(std::ranges::any_of(source.base_animation_tracks(),[&](const auto& track){return track.owner==owner && track.property.starts_with(prefix);}))
        return failure("Cannot remove a gradient stop with retained animation, including disabled tracks");
    }
    auto& next=*stops_in(candidate,owner,trail);
    next=*mapped;
    // First restore every companion to authored intent, then stage only edited
    // coordinates. A sampled colour/offset is never baked by its neighbour edit.
    for(auto& stop:next)if(const auto old=std::ranges::find(*base,stop.id,&GradientStop::id);old!=base->end()) {
      stop.offset=old->offset;stop.color=old->color;
      stop.interpolation=old->interpolation;stop.midpoint=old->midpoint;
    }
    for(const auto& desired:*mapped) {
      const auto visible=std::ranges::find(*shown,desired.id,&GradientStop::id);
      auto& value=*std::ranges::find(next,desired.id,&GradientStop::id);
      if(visible==shown->end())continue; // New topology establishes its own base.
      if(desired.offset!=visible->offset) {
        const auto property=stop_property(desired.id,"offset");
        const auto binding=bind_authored_property(property);
        AnimationValue number=desired.offset;
        if(!binding || !binding.property->accepts(number))return failure("Invalid gradient stop position");
        const auto* track=candidate.find_base_animation_track(owner,property);
        if(track?track->enabled:editor_.timeline_.auto_key) {
          if(!candidate.upsert_animation_key(owner,property,editor_.timeline_.current_frame,number,
              editor_.timeline_.default_interpolation))return failure("Gradient offset key rejected");
        } else value.offset=desired.offset;
      }
      // Section shape: a choice key holds (Step); a midpoint key uses the default interpolation.
      const auto stage_shape=[&](std::string_view field,AnimationValue wanted,AnimationInterpolation interpolation,
                                 const auto& assign) -> std::optional<ActionResult> {
        const auto property=stop_property(desired.id,field);
        const auto binding=bind_authored_property(property);
        if(!binding || !binding.property->accepts(wanted))return failure("Invalid gradient stop shape");
        const auto* track=candidate.find_container_animation_track(owner,property);
        if(track?track->enabled:editor_.timeline_.auto_key) {
          if(!candidate.upsert_animation_key(owner,property,editor_.timeline_.current_frame,wanted,interpolation))
            return failure("Gradient stop shape key rejected");
        } else assign();
        return std::nullopt;
      };
      if(desired.interpolation!=visible->interpolation)
        if(auto refused=stage_shape("interpolation",std::string(gradient_stop_interpolation_name(desired.interpolation)),
               AnimationInterpolation::step,[&]{value.interpolation=desired.interpolation;}))return *refused;
      if(desired.midpoint!=visible->midpoint)
        if(auto refused=stage_shape("midpoint",desired.midpoint,editor_.timeline_.default_interpolation,
               [&]{value.midpoint=desired.midpoint;}))return *refused;
      if(desired.color!=visible->color) {
        const auto result=application::stage_authored_color_edit(candidate,
            {owner,stop_property(desired.id,"color")},visible->color,desired.color,
            editor_.timeline_.auto_key,editor_.timeline_.current_frame,editor_.timeline_.default_interpolation);
        if(!result.ok)return result;
      }
    }
  }
  if(!candidate.finite())return failure("Invalid gradient values or identities");
  if(candidate==source)return {true,{}};
  const auto before=editor_.session_.transaction?std::optional<Snapshot>{}:std::optional{editor_.snapshot()};
  publish_component_edit(editor_.session_.document,std::move(candidate),targets);editor_.evaluate();
  if(before)editor_.push_history(trail?"Edit Particle Trail Gradient":"Edit Particle Life Gradient",*before);
  return {true,{}};
}
}
