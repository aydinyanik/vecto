#include "displayed_owner_inputs.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/property_commands.hpp"
#include "vecto/core/creation_commands.hpp"
#include "vecto/core/physics_commands.hpp"
#include "vecto/core/physics_force_animation.hpp"
#include "vecto/core/particle_physics.hpp"
#include "vecto/core/physics_force.hpp"
#include "vecto/core/particles_3d.hpp"
#include <algorithm>
#include <cmath>
namespace vecto::core {
ActionResult PhysicsCommands::edit_force_number(std::string_view property,double value) {
  return edit_force_property(property,value);
}
ActionResult PhysicsCommands::edit_force_property(std::string_view property,AnimationValue value) {
  auto candidate=editor_.session_.document;std::size_t count{};
  const auto targets=editor_.properties.animation_property_targets(property);
  // Noise edits validate the sampled noise settings; numeric ranges follow the sampled kind.
  const auto displayed_forces=[&](const Document& source) {
    auto forces=targets;
    std::erase_if(forces,[&](const Uuid& id) { return !source.physics.find_physics_force(id); });
    return forces;
  };
  const DisplayedOwnerInputs displayed{editor_,displayed_forces};
  for(const auto& id:targets) {
    const auto* f=candidate.physics.find_physics_force(id);
    if(!f||candidate.effective_lock(id,LockScope::transform))continue;
    if(property.starts_with(kForceTargetPrefix)&&!force_setting_base(*f,property))continue;
    auto copy=*f;
    if(force_setting_base(copy,property)) {
      if(!apply_force_setting(copy,property,value,false))return {false,"Invalid force scope or target value"};
    } else if(property.starts_with(kForceNoisePrefix)) {
      const auto field=force_noise_animation_field(property);
      const auto* shown=displayed.get().physics.find_physics_force(id);
      auto requested=shown?shown->noise:f->noise;
      if(field.empty()||!apply_noise_animation_value(requested,field,value))
        return {false,"Invalid force Noise value"};
      normalize_sampled_noise(requested);
      if(!valid_scalar_noise_settings(requested))return {false,"Invalid force Noise value"};
      // Stage only the edited member; sampled companions never become base intent.
      if(!apply_noise_animation_value(copy.noise,field,value))return {false,"Invalid force Noise property"};
    } else if(property==kForceKind) {
      const auto* kind=std::get_if<std::int64_t>(&value);
      if(!kind||*kind<0||*kind>=kForceKindCount)return {false,"Invalid force kind"};
      copy.kind=static_cast<ForceKind>(*kind);
    } else {
      const auto* n=std::get_if<double>(&value);auto* target=force_number(copy,property);
      const auto* shown=displayed.get().physics.find_physics_force(id);
      const auto [lo,hi]=force_range(shown?shown->kind:f->kind,property);
      if(!target||!n||!std::isfinite(*n)||*n<lo||*n>hi)return {false,"Invalid force value"};
      *target=*n;
    }
    for(const auto& target:copy.targets)if((particle_physics_owner(candidate,target.owner)||is_particle_3d_target(candidate,target.owner))&&
        (target.application!=ForceApplication::center||target.tag))
      return {false,"Particle Force targets require whole-particle center application"};
    const auto* track=editor_.session_.document.find_base_animation_track(id,property);
    if(track?track->enabled:editor_.timeline_.auto_key) {
      if(!candidate.upsert_animation_key(id,std::string(property),editor_.timeline_.current_frame,value,editor_.timeline_.default_interpolation))
        return {false,"Invalid force animation value"};
    } else {
      // An unkeyed output change retains the canonical base invariant. Keyed
      // output changes constrain only their disposable sample, never a companion.
      if(force_noise_animation_field(property)=="cellular_output"&&copy.noise.cellular_output==ScalarNoiseCellularOutput::distance_to_edge)
        copy.noise.cellular_metric=ScalarNoiseCellularMetric::euclidean;
      if(property==kForceKind) {
        const auto [lo,hi]=force_range(copy.kind,kForceProperties[0]);
        copy.magnitude=std::clamp(copy.magnitude,lo,hi);
      }
      if(!candidate.physics.replace_physics_force(copy))return {false,"Invalid force edit; no forces changed"};
    }
    ++count;
  }
  if(!count)return {false,"No eligible force selected"};
  if(candidate==editor_.session_.document)return {true,{}};
  const auto before=editor_.snapshot();editor_.timeline_.playing=false;editor_.session_.document=std::move(candidate);
  if(!editor_.session_.transaction)editor_.push_history("Edit Force",before);
  editor_.evaluate();return {true,{}};
}
ActionResult PhysicsCommands::create_force(ForceKind kind,CreationMode mode) {
  if(force_kind_name(kind).empty())return {false,"Unknown force kind"};
  return editor_.creation.create_node(NodeKind::physics_force,mode,ConstraintKind::hinge,nullptr,kind);
}
ActionResult PhysicsCommands::edit_physics_forces(const std::function<void(PhysicsForceIntent&)>& edit) {
  auto candidate=editor_.session_.document;std::size_t count{};
  for(const auto& id:editor_.session_.selection.ordered) {
    const auto* source=candidate.physics.find_physics_force(id);
    if(!source||candidate.effective_lock(id,LockScope::transform))continue;
    auto copy=*source;edit(copy);
    if(copy.id!=id||!candidate.physics.replace_physics_force(copy))return {false,"Invalid force edit; no forces changed"};
    ++count;
  }
  if(!count)return {false,"No unlocked forces selected"};
  if(candidate==editor_.session_.document)return {true,{}};
  const auto before=editor_.snapshot();editor_.timeline_.playing=false;editor_.session_.document=std::move(candidate);
  if(!editor_.session_.transaction)editor_.push_history("Edit Forces",before);
  editor_.evaluate();
  return {true,{}};
}
} // namespace vecto::core
