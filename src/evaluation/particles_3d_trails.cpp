#include "particles_3d_trails.hpp"
#include "particles_3d_operators.hpp"
#include "vecto/core/document_intents.hpp"
#include "vecto/core/gradient_color.hpp"
#include "vecto/core/field_layer_evaluation.hpp"
#include "vecto/core/spatial.hpp"
#include <algorithm>
#include <cmath>
namespace vecto::core {
namespace {
// Length and Points (an integral Step value) at `frame`, clamped as authored.
Particle3DTrailTick recording(const AnimationTrack* length_track,const AnimationTrack* points_track,
    const Particle3DIntent& base,double frame) {
  double length=base.trail_length,points=base.trail_points;
  const auto number=[&](const AnimationTrack* track,double& value) {
    if(!track)return;
    const auto sampled=sample_track(*track,frame);if(!sampled)return;
    if(const auto* real=std::get_if<double>(&*sampled))value=*real;
    if(const auto* whole=std::get_if<std::int64_t>(&*sampled))value=double(*whole);
  };
  number(length_track,length);number(points_track,points);
  length=std::clamp(length,0.,60.);points=std::round(std::clamp(points,2.,kParticle3DTrailMaximumPoints));
  return {float(length),float(length/(points-1)),std::uint32_t(points)};
}
// Population 0 is the unused system default (particles_3d_operators.cpp); inside a Particle
// Group the object's scope holds the populations of that group and the groups nested in it
// (1 each), elsewhere every population (empty).
std::vector<float> scope_populations(const Document& current,const Uuid& system,const Uuid& id,std::span<const Uuid> groups) {
  std::vector<float> populations;
  for(auto owner=current.parent_of(id);owner && *owner!=system;owner=current.parent_of(*owner))
    if(const auto* parent=current.find_group(*owner);parent && parent->particles_3d && parent->particles_3d->role==Particle3DRole::group) {
      populations.assign(groups.size(),0);
      for(std::size_t p=1;p<groups.size();++p)
        for(auto member=std::optional{groups[p]};member;member=current.parent_of(*member))
          if(*member==*owner){populations[p]=1;break;}
      break;
    }
  return populations;
}
}
std::vector<Particle3DTrail> particle_3d_trails(const Document& current,const Document& shaping,
    const Uuid& system,double frame,double fps,std::span<const Uuid> groups,const ChunkedHistory<Particle3DForceTick>& ticks) {
  std::vector<Particle3DTrail> result;
  const auto* root=current.find_group(system);if(!root)return result;
  std::vector<Uuid> pending(root->children.rbegin(),root->children.rend());
  while(!pending.empty()) {
    const auto id=pending.back();pending.pop_back();
    const auto* group=current.find_group(id);
    if(!group || group->visibility==Visibility::off)continue;
    if(group->particles_3d) {
      const auto role=group->particles_3d->role;
      if(role==Particle3DRole::system || particle_3d_emitter(role))continue;
      if(role==Particle3DRole::trail) {
        if(!particle_3d_enabled_at(current,*group,frame))continue;
        auto& trail=result.emplace_back();trail.id=id;
        trail.populations=scope_populations(current,system,id,groups);
        const auto* length_track=current.find_raw_only_animation_track(id,"particles3d.trail_length");
        const auto* points_track=current.find_raw_only_animation_track(id,"particles3d.trail_points");
        if(length_track && !length_track->enabled)length_track=nullptr;
        if(points_track && !points_track->enabled)points_track=nullptr;
        const auto& base=*group->particles_3d;
        if(!length_track && !points_track)trail.ticks.push_back(recording(nullptr,nullptr,base,frame));
        else {
          trail.ticks.reserve(std::max<std::size_t>(ticks.size(),1));
          for(std::size_t tick=0;tick<ticks.size();++tick)
            trail.ticks.push_back(recording(length_track,points_track,base,std::as_const(ticks)[tick].start*fps));
          if(trail.ticks.empty())trail.ticks.push_back(recording(length_track,points_track,base,frame));
        }
        for(const auto& tick:trail.ticks)trail.ring=std::max(trail.ring,tick.points);
        const auto value=particle_3d_sample(current,*group,frame);
        const auto drawn=recording(length_track,points_track,base,frame);
        trail.length=drawn.length;trail.points=drawn.points;trail.width=value.trail_width;trail.opacity=value.trail_opacity;
        trail.intensity=value.trail_intensity;trail.blend=value.trail_blend;trail.color=value.trail_color;
        const auto* shaped=shaping.find_group(id);
        const auto& look=shaped && shaped->particles_3d?*shaped->particles_3d:value;
        auto stops=look.trail_gradient;
        std::stable_sort(stops.begin(),stops.end(),[](const auto& a,const auto& b){return a.offset<b.offset;});
        for(std::size_t i=0;i<trail.along.size();++i) {
          const double at=double(i)/double(trail.along.size()-1);
          auto& entry=trail.along[i];
          entry.width=float(evaluate_spline_profile(look.trail_width_profile,at).value_or(1));
          entry.opacity=float(evaluate_spline_profile(look.trail_opacity_profile,at).value_or(1));
          Color color{255,255,255,255};
          if(!stops.empty()) {
            const auto upper=std::upper_bound(stops.begin(),stops.end(),at,[](double t,const auto& stop){return t<stop.offset;});
            color=upper==stops.begin()?stops.front().color:stops.back().color;
            if(upper!=stops.begin() && upper!=stops.end()) {
              const auto& lower=*(upper-1);
              color=interpolate_gradient_color(lower.color,upper->color,
                  gradient_stop_blend(*upper,(at-lower.offset)/(upper->offset-lower.offset)),BlendColorSpace::linear_srgb);
            }
          }
          const auto linear=color_in_space(color,ColorSpace::linear_srgb);
          entry.color={float(linear.red),float(linear.green),float(linear.blue),float(linear.alpha)};
        }
        continue;
      }
    }
    for(auto it=group->children.rbegin();it!=group->children.rend();++it)pending.push_back(*it);
  }
  return result;
}
std::vector<Particle3DConnect> particle_3d_connects(const Document& current,const Document& shaping,
    const Uuid& system,double frame,std::span<const Uuid> groups) {
  std::vector<Particle3DConnect> result;
  const auto* root=current.find_group(system);if(!root)return result;
  std::vector<Uuid> pending(root->children.rbegin(),root->children.rend());
  while(!pending.empty()) {
    const auto id=pending.back();pending.pop_back();
    const auto* group=current.find_group(id);
    if(!group || group->visibility==Visibility::off)continue;
    if(group->particles_3d) {
      const auto role=group->particles_3d->role;
      if(role==Particle3DRole::system || particle_3d_emitter(role))continue;
      if(role==Particle3DRole::connect) {
        if(!particle_3d_enabled_at(current,*group,frame))continue;
        const auto value=particle_3d_sample(current,*group,frame);
        // Nothing to draw: no line can be longer than zero or wider than nothing.
        if(!(value.connect_distance>value.connect_min_distance) || !(value.connect_width>0) || !(value.connect_opacity>0))continue;
        auto& connect=result.emplace_back();connect.id=id;
        connect.populations=scope_populations(current,system,id,groups);
        connect.distance=value.connect_distance;connect.min_distance=value.connect_min_distance;
        connect.maximum=std::uint32_t(std::clamp(value.connect_maximum,1.,kParticle3DConnectMaximum));
        connect.width=value.connect_width;connect.opacity=value.connect_opacity;connect.intensity=value.connect_intensity;
        connect.fade=value.connect_fade;connect.fade_start=std::min(value.connect_fade_start,value.connect_distance);
        connect.blend=value.connect_blend;connect.color_mode=value.connect_color_mode;
        const auto* shaped=shaping.find_group(id);
        const auto color=shaped && shaped->particles_3d?shaped->particles_3d->connect_color:value.connect_color;
        const auto linear=color_in_space(color,ColorSpace::linear_srgb);
        connect.color={float(linear.red),float(linear.green),float(linear.blue),float(linear.alpha)};
        continue;
      }
    }
    for(auto it=group->children.rbegin();it!=group->children.rend();++it)pending.push_back(*it);
  }
  return result;
}
std::vector<Particle3DKaleidoscope> particle_3d_kaleidoscopes(const Document& current,
    const Uuid& system,double frame,std::span<const Uuid> groups) {
  std::vector<Particle3DKaleidoscope> result;
  const auto* root=current.find_group(system);if(!root)return result;
  std::vector<Uuid> pending(root->children.rbegin(),root->children.rend());
  while(!pending.empty()) {
    const auto id=pending.back();pending.pop_back();
    const auto* group=current.find_group(id);
    if(!group || group->visibility==Visibility::off)continue;
    if(group->particles_3d) {
      const auto role=group->particles_3d->role;
      if(role==Particle3DRole::system || particle_3d_emitter(role))continue;
      if(role==Particle3DRole::kaleidoscope) {
        if(!particle_3d_enabled_at(current,*group,frame))continue;
        const auto value=particle_3d_sample(current,*group,frame);
        const bool mirrors=std::ranges::any_of(value.kaleidoscope_mirror,
            [](auto mirror){return mirror!=Particle3DKaleidoscopeMirror::off;});
        // Nothing to copy: every mirror and Radial off.
        if(!mirrors && value.kaleidoscope_radial==Particle3DKaleidoscopeRadial::off)continue;
        const auto placement=spatial_world(current,id);if(!placement)continue;
        auto& kaleidoscope=result.emplace_back();kaleidoscope.id=id;
        kaleidoscope.populations=scope_populations(current,system,id,groups);
        kaleidoscope.output_from_object=*placement;
        kaleidoscope.mirror=value.kaleidoscope_mirror;kaleidoscope.radial=value.kaleidoscope_radial;
        kaleidoscope.axis=value.kaleidoscope_axis;
        kaleidoscope.sectors=std::uint32_t(std::clamp(std::round(value.kaleidoscope_sectors),2.,kParticle3DKaleidoscopeSectors));
        kaleidoscope.alternate=value.kaleidoscope_alternate;
        continue;
      }
    }
    for(auto it=group->children.rbegin();it!=group->children.rend();++it)pending.push_back(*it);
  }
  return result;
}
}
