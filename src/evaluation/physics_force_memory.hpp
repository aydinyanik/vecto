#pragma once
#include "vecto/core/physics_evaluation.hpp"
#include "vecto/core/physics_force.hpp"

namespace vecto::core {
// Graph batches have already consumed their animation tracks. Account their
// sampled values and bounded Field histories alongside the retained solver.
inline std::size_t sampled_physics_force_bytes(std::span<const PhysicsForce> forces) {
  std::size_t bytes=forces.size()*sizeof(PhysicsForce);
  const auto noise_bytes=[](const ScalarNoiseSettings& noise) {
    std::size_t result=noise.remap.capacity()*sizeof(SplineProfilePoint);
    for(const auto& point:noise.remap)result+=point.id.text().capacity();
    return result;
  };
  const auto field_bytes=[&](const PhysicsForceField& field) {
    std::size_t result=sizeof(field)+noise_bytes(field.intent.noise)+noise_bytes(field.noise_base)+
        field.motion.capacity()*sizeof(PhysicsTransformInput)+field.intent.remap.capacity()*sizeof(SplineProfilePoint)+
        field.assignment.remap.capacity()*sizeof(SplineProfilePoint);
    result+=field.assignment.id.text().capacity()+field.assignment.field_id.text().capacity();
    for(const auto& property:field.assignment.target_properties)result+=sizeof(property)+property.capacity();
    for(const auto* profile:{&field.intent.remap,&field.assignment.remap})
      for(const auto& point:*profile)result+=point.id.text().capacity();
    return result;
  };
  for(const auto& force:forces) {
    bytes+=force.intent.id.text().capacity()+force.intent.name.capacity()+noise_bytes(force.intent.noise)+
        force.intent.targets.capacity()*sizeof(ForceTarget)+force.sites.capacity()*sizeof(PhysicsForce::Site)+
        force.particles.capacity()*sizeof(PhysicsForce::ParticleTarget)+force.motion.capacity()*sizeof(PhysicsTransformInput);
    for(const auto& target:force.intent.targets)bytes+=target.owner.text().capacity();
    for(const auto& target:force.particles)bytes+=target.owner.text().capacity();
    for(const auto& field:force.fields)bytes+=field_bytes(field);
    bytes+=force.field_history.capacity()*sizeof(std::vector<PhysicsForceField>);
    for(const auto& history:force.field_history)for(const auto& field:history)bytes+=field_bytes(field);
  }
  return bytes;
}
} // namespace vecto::core
