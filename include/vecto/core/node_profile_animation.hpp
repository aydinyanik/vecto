#pragma once
#include "vecto/core/document.hpp"
#include "vecto/core/profile_animation.hpp"
#include "vecto/core/graph_profiles.hpp"
#include "vecto/core/radial_deformer.hpp"
#include "vecto/core/physics_force.hpp"
#include <array>
#include <utility>

namespace vecto::core {
inline constexpr std::array<std::string_view,29> kNodeProfileNames{
    "remap","along-remap","noise-remap","step-remap","shader-remap","sampler-remap",
    "pinch-scale","pinch-rotation","spline-scale","spline-rotation","trim-count","trim-length","trim-speed","spirograph-radius","sound-envelope","sound-response",
    "blend-fill","blend-stroke","blend-shape","halftone-remap","trail-thickness","trail-speed",
    "flow-noise-remap","force-noise-remap","particle-size-life","particle-opacity-life","curve-map",
    "particle-trail-width","particle-trail-opacity"};
// Noise value remaps span -1..1.
inline bool noise_node_profile(std::string_view name) {
  name = profile_kind(name);
  return name=="noise-remap" || name=="shader-remap" || name=="flow-noise-remap" || name=="force-noise-remap";
}
inline double node_profile_minimum(std::string_view name) {
  return noise_node_profile(name) ? -1.0 : 0.0;
}
inline double node_profile_maximum(std::string_view name) {
  name = profile_kind(name);
  if (name == "trail-thickness") return 4.0;
  return name=="trim-count" ? kMaximumTrimsPerIteration : 1.0;
}
template <class D> [[nodiscard]] match_const_t<D, std::vector<SplineProfilePoint>>* node_profile_in(D& doc,const Uuid& owner,std::string_view name) {
  if (auto* group = find_in<GroupIntent>(doc, owner); group && group->particles_3d && particle_3d_has_appearance(group->particles_3d->role)) {
    if (name == "particle-size-life") return &group->particles_3d->look_size_life;
    if (name == "particle-opacity-life") return &group->particles_3d->look_opacity_life;
  }
  if (auto* group = find_in<GroupIntent>(doc, owner); group && group->particles_3d && group->particles_3d->role == Particle3DRole::trail) {
    if (name == "particle-trail-width") return &group->particles_3d->trail_width_profile;
    if (name == "particle-trail-opacity") return &group->particles_3d->trail_opacity_profile;
  }
  if (name.starts_with(kNodeGraphPrefix)) return graph_profile_in(doc, owner, name);
  if (auto* generate = find_in<GenerateModifierIntent>(doc, owner); generate && generate->kind == GenerateModifierKind::trail) {
    if (name == "trail-thickness") return &generate->trail.thickness_remap;
    if (name == "trail-speed") return &generate->trail.speed_remap;
  }
  if (auto* generate = find_in<GenerateModifierIntent>(doc, owner);
      generate && generate->kind == GenerateModifierKind::halftone && name == "halftone-remap")
    return &generate->halftone.remap;
  if (auto* generate = find_in<GenerateModifierIntent>(doc, owner);
      generate && generate->kind == GenerateModifierKind::flow_trails && name == "flow-noise-remap")
    return &generate->trail_noise.remap;
  if (auto* force = find_in<PhysicsForceIntent>(doc, owner); force && name == "force-noise-remap") return &force->noise.remap;
  if(auto* field=find_in<FieldIntent>(doc, owner)) {
    if(name=="remap") return &field->remap;
    if(name=="along-remap") return &field->path_along_remap;
    if(name=="noise-remap") return &field->noise.remap;
    if(name=="sound-envelope") return &field->sound_envelope;
    if(name=="sound-response") return &field->sound_response;
  }
  if(auto* effector=find_in<EffectorIntent>(doc, owner)) {
    if(name=="step-remap") return &effector->step_progress_remap;
    if(name=="shader-remap") return &effector->shader_noise.remap;
    if(name=="sampler-remap") return &effector->sampler_remap;
    if(name=="sound-envelope" && effector->kind==EffectorKind::sound) return &effector->sound_envelope;
    if(name=="sound-response" && effector->kind==EffectorKind::sound) return &effector->sound_response;
  }
  if(auto* bend=find_in<BendIntent>(doc, owner); bend && bend->kind==DeformerKind::bulge_pinch) {
    if(name=="pinch-scale") return &bend->radial_scale_profile;
    if(name=="pinch-rotation") return &bend->radial_rotation_profile;
  }
  if(auto* bend=find_in<BendIntent>(doc, owner); bend && bend->kind==DeformerKind::spline) {
    if(name=="spline-scale") return &bend->spline_scale_profile;
    if(name=="spline-rotation") return &bend->spline_rotation_profile;
  }
  if(auto* bend=find_in<BendIntent>(doc, owner); bend && bend->kind==DeformerKind::spirograph && name=="spirograph-radius")
    return &bend->spirograph.radius_profile;
  if(auto* generate=find_in<GenerateModifierIntent>(doc, owner); generate && generate->kind==GenerateModifierKind::trim) {
    if(name=="trim-count") return &generate->trim.count_profile;
    if(name=="trim-length") return &generate->trim.length_profile;
    if(name=="trim-speed") return &generate->trim.speed_profile;
  }
  if (auto* blend = find_in<BlendIntent>(doc, owner)) {
    if (name == "blend-fill") return &blend->fill_profile;
    if (name == "blend-stroke") return &blend->stroke_profile;
    if (name == "blend-shape") return &blend->shape_profile;
  }
  return nullptr;
}
[[nodiscard]] inline const std::vector<SplineProfilePoint>* node_profile(const Document& doc,const Uuid& owner,std::string_view name) { return node_profile_in(doc, owner, name); }
[[nodiscard]] inline std::vector<SplineProfilePoint>* mutable_node_profile(Document& doc,const Uuid& owner,std::string_view name) { return node_profile_in(doc, owner, name); }
inline std::string node_profile_property(std::string_view name,const Uuid& point,std::string_view field) {
  if (name.starts_with(kNodeGraphPrefix)) return graph_profile_property(name, point, field);
  // Appended in place: GCC 14 reports a false -Wstringop-overflow on the chained operator+ form.
  std::string property("profile.");
  property.append(name);
  property.append(".point.");
  property.append(point.text());
  property.append(".");
  property.append(field);
  return property;
}
inline void bound_node_profiles(Document& doc,const Uuid& owner) {
  for(const auto name:kNodeProfileNames) if(auto* points=mutable_node_profile(doc,owner,name))
    bound_sampled_profile(*points,node_profile_minimum(name),node_profile_maximum(name),false,
        name.starts_with("particle-") || name.starts_with("trail-") || name.starts_with("pinch-") || name.starts_with("trim-") || name.starts_with("blend-") || name=="spirograph-radius" ? 0.0 : -1.0);
}
} // namespace vecto::core
