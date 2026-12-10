  std::vector<PhysicsForce> force_inputs;
  PhysicsForceSampler graph_force_sampler;
  std::size_t graph_force_bytes{};
  std::string graph_force_warning;
  std::vector<bool> impulse_fired; // immutable stable-id slots, including disabled graph inputs
  std::vector<bool> force_active;
  std::vector<std::size_t> pending_impulses;
  double force_frame{};
  AffineTransform force_transform(const std::vector<PhysicsTransformInput>& inputs,double frame) {
    AffineTransform result;
    for(const auto& input:inputs) {
      auto t=input.base;
      for(const auto& track:input.tracks)if(const auto value=sample_track(track,frame)) {
        if(track.property==kSpatialEnabled||spatial_number(track.property))continue;
        const auto* n=std::get_if<double>(&*value);
        if(!n||!std::isfinite(*n))throw std::runtime_error("Invalid force placement animation");
        if(track.property==kTransformPositionX)t.position.x=*n;
        if(track.property==kTransformPositionY)t.position.y=*n;
        if(track.property==kTransformRotation)t.rotation=*n;
        if(track.property==kTransformScaleX)t.scale.x=*n;
        if(track.property==kTransformScaleY)t.scale.y=*n;
        if(track.property==kTransformOriginX)t.origin.x=*n;
        if(track.property==kTransformOriginY)t.origin.y=*n;
        t.affine.reset();
      }
      result=compose(result,affine_from(t));
    }
    return result;
  }
  void apply_forces(double frame,std::stop_token stop={}) {
    force_frame = frame;
    if(graph_force_sampler) {
      auto sampled=graph_force_sampler(definition,frame,stop);
      if(stop.stop_requested())return;
      if(sampled.forces.size()!=definition.force_graph_input.identities.size())
        throw std::runtime_error("Graph Force sampler changed its stable identity slots");
      for(std::size_t i=0;i<sampled.forces.size();++i)
        if(sampled.forces[i].intent.id!=definition.force_graph_input.identities[i])
          throw std::runtime_error("Graph Force sampler changed a Force identity");
      const auto baseline=std::max(retained_memory,particle_bytes());
      if(baseline>session_budget||sampled.retained_bytes>session_budget-baseline)
        throw std::runtime_error("Graph Force sampling exceeds the shared 2 GiB session budget");
      graph_force_bytes=sampled.retained_bytes;graph_force_warning=std::move(sampled.warning);
      force_inputs=std::move(sampled.forces);
    }
    pending_impulses.clear();
    std::fill(force_active.begin(),force_active.end(),false);
    for(std::size_t index=0;index<force_inputs.size();++index) {
      auto& f=force_inputs[index];
      if(!graph_force_sampler)f.intent=definition.forces[index].intent;
      if(!f.intent.enabled)continue;
      if(f.kind_track)if(const auto v=sample_track(*f.kind_track,frame))if(const auto* k=std::get_if<std::int64_t>(&*v))
        if(*k>=0&&*k<kForceKindCount)f.intent.kind=static_cast<ForceKind>(*k);
      for(std::size_t i=0;i<kForceProperties.size();++i)if(f.tracks[i]) {
        const auto [lo,hi]=force_range(f.intent.kind,kForceProperties[i]);
        if(const auto v=sample_track(*f.tracks[i],frame))if(const auto* n=std::get_if<double>(&*v))
          *force_number(f.intent,kForceProperties[i])=std::clamp(*n,lo,hi);
      }
      for(const auto& track:f.noise_tracks)if(const auto value=sample_track(track,frame))
        apply_noise_animation_value(f.intent.noise,force_noise_animation_field(track.property),*value);
      for(const auto& track:f.remap_tracks)if(const auto value=sample_track(track,frame))
        apply_noise_animation_value(f.intent.noise,track.property,*value,true);
      for(const auto& track:f.setting_tracks)if(const auto value=sample_track(track,frame))
        apply_force_setting(f.intent,track.property,*value);
      normalize_sampled_noise(f.intent.noise);
      const auto& intent=f.intent;
      const auto [magnitude_low,magnitude_high]=force_range(intent.kind,kForceProperties[0]);
      f.intent.magnitude=std::clamp(intent.magnitude,magnitude_low,magnitude_high);
      f.intent.noise.speed=std::clamp(f.intent.noise.speed,-(definition.world.tick_rate/4.0),definition.world.tick_rate/4.0);
      const bool impulse=intent.kind==ForceKind::impulse;
      if(impulse) {
        const double scheduled=(intent.event_frame-definition.world.start_frame)*definition.world.tick_rate/definition.fps;
        // Do not fire early at fractional frames, retroactively, or again if an
        // animated event frame later matches another tick in this replay.
        if(scheduled<0||std::ceil(scheduled-1e-9)!=double(tick))continue;
      }
      if(!f.motion.empty())f.transform=force_transform(f.motion,frame);
      for(auto& field:f.fields) {
        sample_physics_field_layer(field,frame);
        if(!field.motion.empty())field.transform=force_transform(field.motion,frame);
        sample_physics_field_noise(field,frame);
      }
      f.intent.noise.w=std::clamp(f.intent.noise.w+double(tick)/definition.world.tick_rate*intent.noise.speed,-1e6,1e6);
      if(impulse) {
        if(!impulse_fired[index])pending_impulses.push_back(index);
        impulse_fired[index]=true; // ordinary bodies consume once per world replay
      }
      else apply_force_sites(f);
      force_active[index]=true;
    }
    // Wind and drag must observe start-of-tick velocity, before any impulse
    // changes it. All impulse sites/masks also use the unchanged tick-start pose.
    for(const auto index:pending_impulses)apply_force_sites(force_inputs[index]);
    apply_particle_forces(stop);
  }
  void apply_force_sites(const PhysicsForce& f) {
      if(!f.intent.enabled)return;
      if(!f.sites.empty())validate_particle_force(f,particle_force_transform(f,force_frame),ParticleDimension::planar,false);
      const auto to_force=inverse(f.transform);
      if(!to_force)return;
      const PhysicsForceFieldSampler fields{f.fields, force_frame, f.field_history};
      if(!fields)return;
      const double units=definition.world.units_per_meter;
      const auto& intent=f.intent;
      const bool impulse=intent.kind==ForceKind::impulse;
      Point direction=intent.direction;
      if(intent.local_direction)direction={f.transform.a*direction.x+f.transform.c*direction.y,
        f.transform.b*direction.x+f.transform.d*direction.y};
      const double length=std::hypot(direction.x,direction.y);
      if(length>1e-12){direction.x/=length;direction.y/=length;}else direction={};
      // A broken Breakable body's loads act on each live fragment at its center of
      // mass; absolute loads split by fragment mass, accelerations apply in full.
      const auto apply_site=[&](const PhysicsForce::Site& site,b2BodyId body,const ForceTarget* target,double mass_share,bool fragment) {
        const auto offset=target&&site.application==ForceApplication::local_point?
          transform_point(site.local_frame,target->point):site.offset;
        const auto position=site.center||fragment?b2Body_GetWorldCenterOfMass(body):b2Body_GetWorldPoint(body,
          {float(offset.x/units),float(-offset.y/units)});
        const Point artboard{definition.world.origin.x+position.x*units,definition.world.origin.y-position.y*units};
        double influence=fields(artboard,site.key)*(target?target->multiplier:1)*
          (site.distributed&&intent.kind!=ForceKind::directional&&!impulse?site.acceleration_share:site.share);
        if(impulse||intent.kind==ForceKind::torque||intent.kind==ForceKind::directional)influence*=mass_share;
        if(influence==0)return;
        if(impulse) {
          const Point load{direction.x*intent.magnitude*influence,direction.y*intent.magnitude*influence};
          if(load.x!=0||load.y!=0)b2Body_ApplyLinearImpulse(body,{float(load.x),float(-load.y)},position,true);
          const double angular=-intent.angular_impulse*influence;
          if(!site.distributed&&angular!=0)b2Body_ApplyAngularImpulse(body,float(angular),true);
          return;
        }
        const double mass=b2Body_GetMass(body);
        if(intent.kind==ForceKind::torque) {
          const double torque=-intent.magnitude*influence;
          if(torque!=0)b2Body_ApplyTorque(body,float(torque),true);
          return;
        }
        Point load{direction.x*intent.magnitude,direction.y*intent.magnitude};
        if(intent.kind==ForceKind::wind||intent.kind==ForceKind::drag) {
          const auto v=b2Body_GetWorldPointVelocity(body,position);
          const auto medium=intent.kind==ForceKind::wind?intent.velocity:Point{};
          load={(medium.x-v.x)*intent.drag_rate,(medium.y+v.y)*intent.drag_rate};
        } else if(intent.kind==ForceKind::attractor||intent.kind==ForceKind::vortex) {
          // Physical radii live in artboard meters; source scale cannot stretch the load.
          const Point delta{(artboard.x-f.transform.tx)/units,(artboard.y-f.transform.ty)/units};
          const double radius=std::hypot(delta.x,delta.y);
          if(radius==0||radius>=intent.range)return;
          const double t=radius/intent.range;
          const double weight=(1-t)*(1-t)*(1+2*t)/std::hypot(radius,intent.core_radius);
          const double radial=intent.kind==ForceKind::attractor?intent.magnitude:intent.radial_acceleration;
          const double spin=intent.kind==ForceKind::vortex?intent.magnitude:0;
          // Document Y points down: positive spin is clockwise, positive radial is inward.
          load={(-delta.x*radial-delta.y*spin)*weight,(-delta.y*radial+delta.x*spin)*weight};
        } else if(intent.kind==ForceKind::turbulence) {
          const auto local=intent.noise.mapping==ScalarNoiseMapping::canvas ?
              transform_point(f.canvas_transform,artboard) : transform_point(*to_force,artboard);
          const Point p{local.x/units,-local.y/units};
          if(intent.turbulence_mode==TurbulenceMode::curl) {
            const auto& mapping=intent.noise.mapping==ScalarNoiseMapping::canvas?f.canvas_transform:*to_force;
            const auto o=transform_point(mapping,{}),x=transform_point(mapping,{1,0}),y=transform_point(mapping,{0,1});
            const std::array<SpatialPoint,3> axes{{{x.x-o.x,-(x.y-o.y),0},{y.x-o.x,-(y.y-o.y),0},{0,0,1}}};
            const auto curl=sample_turbulence_curl(intent.noise,{p.x,p.y,0},axes,false);
            if(!curl)return;
            load={curl->x*intent.magnitude,curl->y*intent.magnitude};
          } else {
            const auto x=sample_scalar_noise(intent.noise,{1.,1.},p);
            const auto y=sample_scalar_noise(intent.noise,{1.,1.},
              {p.x+19.193*1.,p.y-73.731*1.});
            if(!x||!y)return;
            load={*x*intent.magnitude,*y*intent.magnitude};
          }
        }
        if(intent.kind==ForceKind::wind||intent.kind==ForceKind::drag||
            intent.kind==ForceKind::attractor||intent.kind==ForceKind::vortex) {
          const double magnitude=std::hypot(load.x,load.y);
          if(magnitude>intent.acceleration_cap&&magnitude>0) {
            load.x*=intent.acceleration_cap/magnitude;load.y*=intent.acceleration_cap/magnitude;
          }
        }
        const double multiplier=influence*(intent.kind==ForceKind::directional?1:mass);
        load.x*=multiplier;load.y*=multiplier;
        if(!std::isfinite(load.x)||!std::isfinite(load.y))throw std::runtime_error("Nonfinite force load");
        if(load.x!=0||load.y!=0)b2Body_ApplyForce(body,{float(load.x),float(-load.y)},position,true);
      };
      for(const auto& site:f.sites) {
        if(site.all_bodies!=intent.all_bodies)continue;
        const auto* target=site.target?&intent.targets.at(*site.target):nullptr;
        if(target&&target->application!=site.application)continue;
        if(site.body>=bodies.size())throw std::runtime_error("Invalid force body index");
        if(fracture.broken(site.body)) {
          fracture.for_each_fragment(site.body,[&](b2BodyId body,double share){apply_site(site,body,target,share,true);});
          continue;
        }
        const auto body=bodies[site.body];
        if(b2Body_GetType(body)!=b2_dynamicBody||(site.distributed&&intent.kind==ForceKind::torque))continue;
        apply_site(site,body,target,1,false);
      }
  }
