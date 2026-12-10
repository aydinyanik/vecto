#pragma once
#include "rope_loom_pin_sampler.hpp"
#include "vecto/core/document_codec.hpp"
#include "vecto/core/geometry_output_intent.hpp"
#include "vecto/core/rope.hpp"
#include <set>

namespace vecto::core {
inline PhysicsDefinition::LoomPinInput loom_pin_input(const Document& rest,const Uuid& artboard) {
  PhysicsDefinition::LoomPinInput input;
  if(std::ranges::none_of(rest.physics.ropes(),[&](const auto& r){
    const auto* board=rest.owning_artboard(r.owner);
    return board&&board->id==artboard&&loom_rope_source(rest,r.owner)&&!r.pin_outputs.empty();
  }))return input;
  if(std::ranges::none_of(rest.raw_only_animation_tracks(),[](const auto& t){return t.enabled&&!t.keys.empty();}))return input;
  // Account conservatively for intent, its animation copy, and container overhead.
  auto encoded=DocumentCodec::encode(rest);const auto bytes=encoded.size();
  if(bytes>kPhysicsDefinitionBudgetBytes/8)throw std::runtime_error("Animated Loom pin inputs exceed the physics snapshot budget");
  auto snapshot=rest;prepare_loom_rope_sources(snapshot,artboard);
  std::set<std::string> looms,visible;
  for(const auto& r:rest.physics.ropes())if(loom_rope_source(rest,r.owner)&&rest.owning_artboard(r.owner)&&rest.owning_artboard(r.owner)->id==artboard) {
    looms.insert(r.owner.text());
    for(auto id=std::optional{r.owner};id&&!rest.find_artboard(*id);id=rest.parent_of(*id))visible.insert(id->text());
  }
  // Mode/topology and output conversion belong to the start-frame material.
  // Other source tracks remain live, including curve geometry and effectors.
  for(const auto& t:rest.raw_only_animation_tracks()) {
    const auto& property=t.property;
    if((looms.contains(t.owner.text())&&(property==kLoomConnection||property==kLoomClosed||property==kGeometryOutput))||
       (visible.contains(t.owner.text())&&(property==kNodeVisibility||property==kNodeEnabled)))
      (void)snapshot.set_animation_track_enabled(t.id,false);
  }
  // Ordinary frame evaluation must not start another physics worker or sample
  // simulated geometry as an input to its own constraints.
  for(const auto& r:rest.physics.ropes())(void)snapshot.physics.remove_rope(r.owner);
  for(const auto& b:rest.physics.rigid_bodies())(void)snapshot.physics.remove_rigid_body(b.owner);
  bool animated=false;
  for(const auto& t:snapshot.raw_only_animation_tracks())if(t.enabled&&!t.keys.empty()&&
      animatable_property_type(snapshot,t.owner,t.property)==std::optional{t.value_type}) {
    animated=true;
    for(std::size_t i=1;i<t.keys.size();++i)
      if(t.keys[i-1].interpolation==AnimationInterpolation::step&&t.keys[i-1].value!=t.keys[i].value)
        input.step_frames.push_back(t.keys[i].frame);
  }
  if(!animated)return {};
  std::ranges::sort(input.step_frames);
  input.step_frames.erase(std::unique(input.step_frames.begin(),input.step_frames.end()),input.step_frames.end());
  input.retained_bytes=bytes*8+input.step_frames.size()*sizeof(double);
  if(input.retained_bytes>kPhysicsDefinitionBudgetBytes)throw std::runtime_error("Animated Loom pin inputs exceed the physics snapshot budget");
  input.source_key=std::make_shared<const std::string>(std::move(encoded));
  input.make_sampler=[document=std::make_shared<const Document>(std::move(snapshot)),artboard]{
    return make_loom_pin_sampler(document,artboard);
  };
  return input;
}
}
