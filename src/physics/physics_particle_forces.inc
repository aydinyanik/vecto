  SpatialMatrix particle_force_transform(const PhysicsForce& force,double frame) {
    if(force.motion.empty())return spatial_matrix(force.transform);
    return sample_physics_spatial_transform(force.motion,frame);
  }
  void apply_particle_loads(bool include_impulses) {
    if(particle_systems.empty())return;
    const double dt=1.0/definition.world.tick_rate;
    const Point world_gravity=include_impulses?Point{
        physics_number(definition.gravity_x_track,force_frame,definition.world.gravity_x,100),
        physics_number(definition.gravity_y_track,force_frame,definition.world.gravity_y,100)}:Point{};
    for(auto& system:particle_systems) {
      auto particles=system.runtime.particles();
      const Point gravity=system.input.settings.use_document_gravity?world_gravity:Point{};
      if(system.bodies.empty()) {
        if(!include_impulses)continue;
        particle_parallel(particles.size(),[&](std::size_t begin,std::size_t end) {
          for(auto i=begin;i<end;++i) {
            auto& p=particles[i];const auto& load=system.loads[i];
            p.velocity.x+=dt*gravity.x+(dt*load.force.x+load.impulse.x)/p.mass;
            p.velocity.y+=dt*gravity.y+(dt*load.force.y+load.impulse.y)/p.mass;
            p.velocity.z+=(dt*load.force.z+load.impulse.z)/p.mass;
            if(p.inertia>0)p.angular_velocity+=(dt*load.torque+load.angular_impulse)/p.inertia;
          }
        });
        continue;
      }
      const bool aligned=system.handles.size()==particles.size();
      for(std::size_t i=0;i<particles.size();++i) {
        auto& p=particles[i];const auto& load=system.loads[i];
        b2BodyId body=b2_nullBodyId;
        if(aligned)body=system.handles[i];
        else if(const auto found=system.bodies.find(p.id);found!=system.bodies.end())body=found->second.handle;
        if(B2_IS_NON_NULL(body)) {
          if(load.force.x!=0||load.force.y!=0)b2Body_ApplyForceToCenter(body,{float(load.force.x),float(-load.force.y)},true);
          if(load.torque!=0)b2Body_ApplyTorque(body,float(-load.torque),true);
          if(include_impulses) {
            if(load.impulse.x!=0||load.impulse.y!=0)b2Body_ApplyLinearImpulseToCenter(body,{float(load.impulse.x),float(-load.impulse.y)},true);
            if(load.angular_impulse!=0)b2Body_ApplyAngularImpulse(body,float(-load.angular_impulse),true);
          }
        } else if(include_impulses) {
          p.velocity.x+=dt*gravity.x+(dt*load.force.x+load.impulse.x)/p.mass;
          p.velocity.y+=dt*gravity.y+(dt*load.force.y+load.impulse.y)/p.mass;
          p.velocity.z+=(dt*load.force.z+load.impulse.z)/p.mass;
          if(p.inertia>0)p.angular_velocity+=(dt*load.torque+load.angular_impulse)/p.inertia;
        }
      }
    }
  }
  void apply_particle_forces(std::stop_token stop) {
    particle_force_warning=graph_force_warning;
    for(const auto& system:particle_systems)if(!system.input.diagnostic.empty()) {
      if(!particle_force_warning.empty())particle_force_warning+='\n';
      particle_force_warning+=system.input.diagnostic;
    }
    for(auto& system:particle_systems)std::fill(system.loads.begin(),system.loads.end(),ParticleForceLoad{});
    std::size_t work{};
    const auto add=[](SpatialPoint& a,SpatialPoint b){a.x+=b.x;a.y+=b.y;a.z+=b.z;};
    for(std::size_t index=0;index<force_inputs.size();++index) {
      if(!force_active[index])continue;
      const auto& force=force_inputs[index];
      if(force.particles.empty())continue;
      const PhysicsForceFieldSampler fields{force.fields,force_frame,force.field_history};
      const auto placement=particle_force_transform(force,force_frame);
      for(const auto& target:force.particles) {
        if(target.all_bodies!=force.intent.all_bodies)continue;
        const auto assignment=target.target?force.intent.targets.at(*target.target):ForceTarget{target.owner};
        if(assignment.application!=ForceApplication::center)
          throw std::runtime_error("Particle Force targets support whole-particle center application only");
        for(auto& system:particle_systems)if(system.input.owner==target.owner) {
          if(!system.input.enabled)continue;
          if(force.intent.kind==ForceKind::impulse) {
            if(system.impulse_fired[index])continue;
            system.impulse_fired[index]=true; // a zero Field mask consumes the epoch's event too
          }
          try {
            validate_particle_force(force,placement,system.input.settings.dimension);
            if(!fields)throw std::runtime_error("Particle Force Field program is invalid");
            if(system.input.settings.dimension==ParticleDimension::spatial&&!fields.spatial_warning().empty())
              throw std::runtime_error(std::string(fields.spatial_warning()));
          } catch(const std::runtime_error& error) {
            const auto message=force.intent.name+": "+error.what();
            if(particle_force_warning.find(message)==std::string::npos) {
              if(!particle_force_warning.empty())particle_force_warning+='\n';
              particle_force_warning+=message;
            }
            continue;
          }
          const auto particles=system.runtime.particles();
          std::uint32_t members{1};
          for(const auto& p:particles)members=std::max(members,static_cast<std::uint32_t>(std::min<std::uint64_t>(p.id.ordinal,UINT32_MAX-1)+1));
          const auto cost=force.sample_work*(system.input.settings.dimension==ParticleDimension::spatial?3:1);
          constexpr std::size_t sample_budget=4'000'000'000ULL;
          if(cost>1'000'000||particles.size()>(sample_budget-work)/std::max<std::size_t>(1,cost))
            throw std::runtime_error("Particle Force sample budget exceeded; reduce population or Field complexity");
          work+=cost*particles.size();
          particle_parallel(particles.size(),[&](std::size_t begin,std::size_t end) {
            for(auto i=begin;i<end;++i) {
              if(((i-begin)&63)==0&&stop.stop_requested())return;
              const auto& p=particles[i];
              const ParticleForceQuery query{p.id,p.position,p.velocity,p.rest_position,p.mass,p.inertia,
                  definition.world.units_per_meter,definition.world.origin,system.input.settings.dimension,
                  static_cast<std::uint32_t>(std::min<std::uint64_t>(p.id.ordinal,UINT32_MAX-1)),members};
              const auto value=sample_particle_force(force,placement,fields,query,assignment.multiplier);
              auto& sum=system.loads[i];add(sum.force,value.force);add(sum.impulse,value.impulse);
              sum.torque+=value.torque;sum.angular_impulse+=value.angular_impulse;
            }
          });
          if(stop.stop_requested())return;
        }
      }
    }
    // Native and Box2D loads were computed from the same immutable tick-start
    // snapshots. Applying one impulse cannot change a later drag/wind query.
    if(!stop.stop_requested())apply_particle_loads(true);
  }
