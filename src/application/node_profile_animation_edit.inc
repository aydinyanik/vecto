#include "profile_point_animation_edit.inc"
bool prepare_node_profile_edit(Document& candidate,const Document& source,const Document& displayed,
    const Uuid& owner,std::string_view name,const std::vector<SplineProfilePoint>& requested,
    bool auto_key,std::int32_t frame,AnimationInterpolation interpolation) {
  if(source.effective_lock(owner,LockScope::full_branch) || source.effective_lock(owner,LockScope::hierarchy)) return false;
  const auto* before=node_profile(source,owner,name);
  const auto* shown=node_profile(displayed,owner,name);
  if(!before || !shown) return false;
  // Use existing validators and ID checks before staging any keys.
  if (name.starts_with(kNodeGraphPrefix)) {
    auto* profile = mutable_graph_profile(candidate, owner, name);
    if (!profile) return false;
    const auto kind = profile_kind(name);
    if (std::ranges::find(kGraphFieldProfiles, kind) != kGraphFieldProfiles.end()) {
      if (!valid_graph_field_profile(kind, requested)) return false;
    } else if (!valid_trim_profile(requested, node_profile_maximum(name))) return false;
    *profile = requested;
  } else if (const auto* group=candidate.find_group(owner); group && group->particles_3d &&
      (particle_3d_has_appearance(group->particles_3d->role) || group->particles_3d->role==Particle3DRole::trail)) {
    if (!valid_trim_profile(requested, 1.0)) return false;
    auto* profile=mutable_node_profile(candidate,owner,name);
    if (!profile) return false;
    *profile=requested;
  } else if(const auto* field=candidate.find_field(owner)) {
    auto next=*field;
    if(name=="remap") next.remap=requested;
    else if(name=="along-remap") next.path_along_remap=requested;
    else if(name=="noise-remap") next.noise.remap=requested;
    else if(name=="sound-envelope") next.sound_envelope=requested;
    else if(name=="sound-response") next.sound_response=requested;
    else return false;
    if(next!=*field && !candidate.replace_field(owner,std::move(next))) return false;
  } else if(const auto* effector=candidate.find_effector(owner)) {
    auto next=*effector;
    if(name=="step-remap") next.step_progress_remap=requested;
    else if(name=="shader-remap") next.shader_noise.remap=requested;
    else if(name=="sampler-remap") next.sampler_remap=requested;
    else if(name=="sound-envelope" && next.kind==EffectorKind::sound) next.sound_envelope=requested;
    else if(name=="sound-response" && next.kind==EffectorKind::sound) next.sound_response=requested;
    else return false;
    if(next!=*effector && !candidate.replace_effector(owner,std::move(next))) return false;
  } else if(const auto* bend=candidate.find_bend(owner)) {
    auto next=*bend;
    if(name=="pinch-scale") next.radial_scale_profile=requested;
    else if(name=="pinch-rotation") next.radial_rotation_profile=requested;
    else if(name=="spline-scale") next.spline_scale_profile=requested;
    else if(name=="spline-rotation") next.spline_rotation_profile=requested;
    else if(name=="spirograph-radius") next.spirograph.radius_profile=requested;
    else return false;
    if(next!=*bend && !candidate.replace_bend(owner,std::move(next))) return false;
  } else if(const auto* generate=candidate.find_generate_modifier(owner)) {
    auto next=*generate;
    if(name=="trim-count") next.trim.count_profile=requested;
    else if(name=="trim-length") next.trim.length_profile=requested;
    else if(name=="trim-speed") next.trim.speed_profile=requested;
    else if(name=="halftone-remap" && next.kind==GenerateModifierKind::halftone) next.halftone.remap=requested;
    else if(name=="trail-thickness" && next.kind==GenerateModifierKind::trail) next.trail.thickness_remap=requested;
    else if(name=="trail-speed" && next.kind==GenerateModifierKind::trail) next.trail.speed_remap=requested;
    else if(name=="flow-noise-remap" && next.kind==GenerateModifierKind::flow_trails) next.trail_noise.remap=requested;
    else return false;
    if(next!=*generate && !candidate.replace_generate_modifier(owner,std::move(next))) return false;
  } else if (const auto* blend = candidate.find_blend(owner)) {
    auto next = *blend;
    if (name == "blend-fill") next.fill_profile = requested;
    else if (name == "blend-stroke") next.stroke_profile = requested;
    else if (name == "blend-shape") next.shape_profile = requested;
    else return false;
    if (next != *blend && !candidate.replace_blend(owner, std::move(next))) return false;
  } else if (const auto* force = candidate.physics.find_physics_force(owner); force && name == "force-noise-remap") {
    auto next = *force;
    next.noise.remap = requested;
    if (next != *force && !candidate.physics.replace_physics_force(std::move(next))) return false;
  } else return false;
  if(!candidate.finite()) return false;
  auto& points=*mutable_node_profile(candidate,owner,name);
  std::vector<AnimationSample> keys;
  if(!stage_profile_point_animation(candidate,source,owner,points,*before,*shown,
      [&](const Uuid& point,std::string_view field){return node_profile_property(name,point,field);},auto_key,keys)) return false;
  for(const auto& key:keys) if(!candidate.upsert_animation_key(key.owner,key.property,frame,key.value,interpolation)) return false;
  return candidate.finite();
}
