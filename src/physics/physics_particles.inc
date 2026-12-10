  struct ParticleBody final {
    b2BodyId handle{b2_nullBodyId};
    CollisionBody filter; // stable address while Box2D retains fixture userData
    std::shared_ptr<const ParticlePrototype> prototype;
    double scale{},birth_time{};
  };
  struct ParticleOrder final {
    bool operator()(const ParticleIdentity& a,const ParticleIdentity& b) const { return a<b; }
  };
  struct ParticleSystemState final {
    Uuid owner;
    ParticleRuntime runtime;
    ParticleTickSampler sampler;
    ParticleTickInput input;
    std::map<ParticleIdentity,ParticleBody,ParticleOrder> bodies;
    // Solver body per runtime particle (null when native), rebuilt by
    // prepare_particles so per-tick passes need no identity lookup.
    std::vector<b2BodyId> handles;
    std::vector<ParticleForceLoad> loads;
    std::vector<bool> impulse_fired;
    std::size_t retired_snapshot_bytes{}; // previous tick input survives a sampler refresh
    std::size_t refreshed_sampler_bytes{}; // birth-paint queries cached before the next complete tick
  };
  std::vector<ParticleSystemState> particle_systems;
  // Box2D's parallel solver scales to large particle populations; authored
  // objects keep their own per-world limit.
  static constexpr int kMaximumParticleWorldBodies=100000;

  // Data-parallel particle passes share the world scheduler when the world allows
  // multithreading. Ranges are disjoint, so results are identical to serial order.
  void particle_parallel(std::size_t count,const std::function<void(std::size_t,std::size_t)>& body) const {
    constexpr std::size_t grain=2048;
    if(count>=2*grain&&!scheduler&&acquire_scheduler)scheduler=acquire_scheduler();
    const auto lanes=scheduler?static_cast<unsigned>(std::min<std::size_t>(scheduler->worker_count(),count/grain)):1u;
    if(lanes<=1){if(count)body(0,count);return;}
    struct Group{const std::function<void(std::size_t,std::size_t)>* body;std::size_t count;unsigned lanes;
                 std::vector<std::exception_ptr> errors;} group{&body,count,lanes,std::vector<std::exception_ptr>(lanes)};
    scheduler->run_tasks(lanes,[](unsigned lane,void* context) noexcept {
      auto& g=*static_cast<Group*>(context);
      try{(*g.body)(g.count*lane/g.lanes,g.count*(lane+1)/g.lanes);}
      catch(...){g.errors[lane]=std::current_exception();}
    },&group);
    for(const auto& error:group.errors)if(error)std::rethrow_exception(error); // lowest range first
  }
  // Evicted history populations become the next capture's storage, so steady
  // playback neither reconstructs nor frees full populations every tick.
  mutable std::vector<std::vector<Particle>> particle_buffers;
  template<class History> void recycle_particle_frames(History& tick) {
    for(auto* frames:{&tick.particles,&tick.particle_ends})
      for(auto& frame:*frames)
        if(particle_buffers.size()<4&&!frame.particles.empty()&&!frame.particles.shared())
          particle_buffers.push_back(std::move(frame.particles.edit()));
  }
  ParticleParallel particle_parallel_pass() const {
    return [this](std::size_t count,const std::function<void(std::size_t,std::size_t)>& body){particle_parallel(count,body);};
  }

  static bool particle_material_equal(const RigidBodyIntent& a,const RigidBodyIntent& b) {
    return a.density==b.density&&a.friction==b.friction&&a.restitution==b.restitution&&
        a.fixed_rotation==b.fixed_rotation&&a.allow_sleep==b.allow_sleep&&a.bullet==b.bullet&&
        a.collision_category==b.collision_category&&a.collision_mask==b.collision_mask;
  }

  std::size_t particle_bytes() const {
    std::size_t bytes=particle_systems.capacity()*sizeof(ParticleSystemState)+particle_force_warning.capacity();
    for(const auto& buffer:particle_buffers)bytes+=buffer.capacity()*sizeof(Particle);
    bytes+=2*definition.force_graph_input.retained_bytes+graph_force_bytes+graph_force_warning.capacity();
    for(const auto& source:definition.particles) {
      bytes+=2*(sizeof(source)+source.retained_bytes+source.owner.text().capacity());
      if(source.birth_appearance_key)bytes+=sizeof(std::string)+source.birth_appearance_key->capacity();
    }
    for(const auto& system:particle_systems) {
      bytes+=system.runtime.retained_bytes(particle_parallel_pass())+system.input.retained_bytes+system.loads.capacity()*sizeof(ParticleForceLoad);
      bytes+=system.retired_snapshot_bytes+system.refreshed_sampler_bytes;
      bytes+=system.bodies.size()*(sizeof(ParticleIdentity)+sizeof(ParticleBody)+4*sizeof(void*)+256);
    }
    return bytes;
  }
  void check_particle_budget(std::size_t transient_bytes=0) {
    std::size_t bytes=particle_bytes()+transient_bytes;
    if(b2World_IsValid(id))bytes+=b2World_GetCounters(id).byteCount;
    bytes+=tick_storage;
    retained_memory=std::max(retained_memory,bytes); // includes worlds kept after a coalesced seek
    if(bytes>session_budget)
      throw std::runtime_error("Particle simulation exceeds the shared 2 GiB session budget");
  }
  b2BodyId make_particle_body(Particle& p,ParticleBody& entry,const RigidBodyIntent& intent) {
    if(!p.prototype||!std::isfinite(p.scale)||p.scale<=0)
      throw std::runtime_error("Particle collider requires a finite positive size and a birth prototype");
    if(std::abs(p.position.z)>1e-9||std::abs(p.velocity.z)>1e-9)
      throw std::runtime_error("Box2D cannot simulate out-of-plane particle position or velocity");
    const double units=definition.world.units_per_meter;
    auto body=b2DefaultBodyDef();body.type=b2_dynamicBody;
    body.position={float(p.position.x),float(-p.position.y)};
    // A size edit can recreate this body every tick. b2MakeRot's approximate
    // trigonometry changes the transferred angle and accumulates artificial spin.
    // Match exact_angle on readback so rebuilding preserves the solved/native pose.
    body.rotation={float(std::cos(p.rotation)),float(-std::sin(p.rotation))};
    body.linearVelocity={float(p.velocity.x),float(-p.velocity.y)};
    body.angularVelocity=float(-p.angular_velocity);
    body.gravityScale=0;body.linearDamping=0;body.angularDamping=0;
    body.fixedRotation=intent.fixed_rotation;body.enableSleep=intent.allow_sleep;body.isBullet=intent.bullet;
    const auto handle=b2CreateBody(id,&body);
    auto shape=b2DefaultShapeDef();shape.density=float(intent.density);
    shape.material.friction=float(intent.friction);shape.material.restitution=float(intent.restitution);
    shape.filter.categoryBits=std::uint64_t(intent.collision_category);shape.filter.maskBits=std::uint64_t(intent.collision_mask);
    shape.userData=&entry.filter;
    if(p.prototype->circle_radius>0) {
      const double radius=p.prototype->circle_radius*p.scale/units;
      if(!std::isfinite(radius)||radius<.005||radius>1000)
        throw std::runtime_error("Particle circle is outside supported metric collision extents");
      const b2Circle circle{{0,0},float(radius)};b2CreateCircleShape(handle,&shape,&circle);
    } else {
      if(p.prototype->collision_pieces.empty()||p.prototype->collision_pieces.size()>256)
        throw std::runtime_error("Particle prototype has no valid bounded collision proxy");
      for(const auto& source:p.prototype->collision_pieces) {
        auto piece=source;for(auto& point:piece){point.x*=p.scale;point.y*=p.scale;}
        const auto polygon=polygon_shape(piece,units);b2CreatePolygonShape(handle,&shape,&polygon);
      }
    }
    p.mass=b2Body_GetMass(handle);p.inertia=b2Body_GetRotationalInertia(handle);
    if(!std::isfinite(p.mass)||p.mass<=0)throw std::runtime_error("Particle collider has no finite positive mass");
    // Fixture mass updates can shift an off-center compound's COM and adjust its
    // linear velocity. Restore the transferred state after the final mass update.
    b2Body_SetLinearVelocity(handle,{float(p.velocity.x),float(-p.velocity.y)});
    b2Body_SetAngularVelocity(handle,float(-p.angular_velocity));
    return handle;
  }
  void prepare_particles(std::stop_token stop) {
    const double frame=definition.world.start_frame+double(tick)*definition.fps/definition.world.tick_rate;
    for(std::size_t s=0;s<particle_systems.size();++s) {
      if(stop.stop_requested())return;
      auto& system=particle_systems[s];auto input=system.sampler(frame,stop);
      if(stop.stop_requested())return;
      if(!valid_particle_intent(input.settings))throw std::runtime_error("Invalid sampled Particle System settings");
      if((!system.input.enabled&&input.enabled)||system.input.settings.dimension!=input.settings.dimension)
        std::fill(system.impulse_fired.begin(),system.impulse_fired.end(),false);
      system.input=std::move(input);
      if(system.input.owner!=system.owner)throw std::runtime_error("Particle sampler changed its owner identity");
      system.runtime.begin_tick(system.input,tick,definition.world.tick_rate,definition.fps,definition.world.start_frame,stop,
          particle_parallel_pass(),true);
      if(stop.stop_requested())return;
    }
    // Freeze every referenced population after births, before any system maps
    // size/color. Cross-emitter Point Fields cannot depend on iteration order.
    std::map<std::string,std::vector<Particle>,std::less<>> populations;
    std::size_t snapshot_bytes{};
    for(const auto& receiver:particle_systems)for(const auto& source:receiver.input.field_particle_sources) {
      if(source==receiver.owner||populations.contains(source.text()))continue;
      const auto system=std::ranges::find(particle_systems,source,&ParticleSystemState::owner);
      if(system==particle_systems.end())throw std::runtime_error("Point Field particle source is not in this simulation world");
      const auto particles=system->runtime.particles();snapshot_bytes+=particles.size()*sizeof(Particle);
      check_particle_budget(snapshot_bytes);
      populations.emplace(source.text(),std::vector<Particle>(particles.begin(),particles.end()));
    }
    const ParticlePopulationResolver resolve=[&](const Uuid& source)->std::optional<ParticlePopulationView> {
      const auto found=populations.find(source.text());
      if(found==populations.end())return std::nullopt;
      return ParticlePopulationView{found->second,definition.world.origin,definition.world.units_per_meter};
    };
    for(auto& system:particle_systems) {
      if(stop.stop_requested())return;
      if(system.input.apply_fields)system.input.apply_fields(system.runtime.particles(),double(tick)/definition.world.tick_rate,resolve);
      system.retired_snapshot_bytes=0;
      system.refreshed_sampler_bytes=0;
      const auto* physics=system.input.physics&&system.input.physics->enabled?&*system.input.physics:nullptr;
      if(physics&&system.input.enabled) {
        if(system.input.settings.dimension!=ParticleDimension::planar)
          throw std::runtime_error("3D Particle System is incompatible with an enabled Box2D Physics tag");
        if(!valid_physics(*physics)||physics->mode!=RigidBodyMode::dynamic||physics->collision_shape==CollisionShapeMode::soft_body)
          throw std::runtime_error("Particle Physics requires valid Dynamic Filled Region or Convex Hull settings");
      }
      if(!physics&&system.bodies.empty()) {
        // Native populations need no identity-ordered solver reconciliation.
        const auto particles=system.runtime.particles();
        particle_parallel(particles.size(),[&](std::size_t begin,std::size_t end) {
          for(auto& p:particles.subspan(begin,end-begin)) {
            p.mass=1;p.inertia=std::max(1e-12,p.prototype->unit_inertia*p.scale*p.scale);
          }
        });
        system.loads.assign(particles.size(),{});
        system.handles.clear();
        check_particle_budget();
        continue;
      }
      std::vector<Particle*> ordered;
      for(auto& p:system.runtime.particles())ordered.push_back(&p);
      // Chronological single-stream storage is already in identity order.
      const auto identity_order=[](const auto* a,const auto* b){return ParticleOrder{}(a->id,b->id);};
      if(!std::ranges::is_sorted(ordered,identity_order))std::ranges::sort(ordered,identity_order);
      const auto* base=system.runtime.particles().data();
      system.handles.assign(ordered.size(),b2_nullBodyId);
      auto live=ordered.begin();
      for(auto body=system.bodies.begin();body!=system.bodies.end();) {
        while(live!=ordered.end()&&ParticleOrder{}((*live)->id,body->first))++live;
        if(!physics||live==ordered.end()||(*live)->id!=body->first||(*live)->scale==0) {
          b2DestroyBody(body->second.handle);body=system.bodies.erase(body);
        } else ++body;
      }
      if(physics&&std::ranges::any_of(ordered,[](const auto* p){return p->scale>0;}))ensure_solver();
      std::size_t count{};
      auto cursor=system.bodies.begin(); // both sequences ascend: merge with an insertion hint
      for(auto* p:ordered) {
        if((++count&63)==0&&stop.stop_requested())return;
        if(!physics||p->scale==0) {
          p->mass=1;
          p->inertia=std::max(1e-12,p->prototype->unit_inertia*p->scale*p->scale);
          continue;
        }
        while(cursor!=system.bodies.end()&&ParticleOrder{}(cursor->first,p->id))++cursor;
        const bool inserted=cursor==system.bodies.end()||cursor->first!=p->id;
        const auto found=inserted?system.bodies.emplace_hint(cursor,p->id,ParticleBody{}):cursor;
        cursor=std::next(found);
        auto& body=found->second;
        const auto slot=static_cast<std::size_t>(p-base);
        const bool rebuild=inserted||body.birth_time!=p->birth_time||body.prototype!=p->prototype||body.scale!=p->scale||!particle_material_equal(body.filter.intent,*physics)||
            body.filter.particle_collisions!=system.input.settings.particle_collisions;
        if(!rebuild) {
          p->mass=b2Body_GetMass(body.handle);p->inertia=b2Body_GetRotationalInertia(body.handle);
          system.handles[slot]=body.handle;continue;
        }
        if(inserted&&b2World_GetCounters(id).bodyCount-walls.count()>=kMaximumParticleWorldBodies)
          throw std::runtime_error("Shared artboard world exceeds 100000 physical bodies");
        body.filter.intent=*physics;body.filter.particle_system=system.input.owner;
        body.filter.particle_collisions=system.input.settings.particle_collisions;
        // Construct fully before removing the old collider. No step/publication can
        // observe half a size edit; a construction failure discards the entire world.
        const auto replacement=make_particle_body(*p,body,*physics);
        if(!inserted)b2DestroyBody(body.handle);
        body.handle=replacement;body.prototype=p->prototype;body.scale=p->scale;body.birth_time=p->birth_time;
        system.handles[slot]=replacement;
      }
      system.loads.assign(system.runtime.particles().size(),{});
      check_particle_budget();
    }
    if(b2World_IsValid(id)&&definition.bodies.empty()&&definition.hinges.empty()&&!definition.has_fluid_domain()&&
        std::ranges::all_of(particle_systems,[](const auto& system){return system.bodies.empty();})) {
      b2DestroyWorld(id);id=b2_nullWorldId;walls={};
    }
  }
  // Native particle systems that a FLIP domain moves (Granular or Fluid sources).
  [[nodiscard]] bool fluid_coupled(const Box2dFluid& fluid,const ParticleSystemState& system) const {
    return system.bodies.empty()&&std::ranges::find(fluid.domain().particle_systems,system.owner)!=fluid.domain().particle_systems.end();
  }
  std::vector<Box2dFluid::Population> fluid_populations(const Box2dFluid& fluid) {
    std::vector<Box2dFluid::Population> populations;
    for(auto& system:particle_systems)if(fluid_coupled(fluid,system))
      populations.push_back({system.runtime.particles(),system.input.settings.use_document_gravity});
    return populations;
  }
  void absorb_fluid_particles(Box2dFluid& fluid) { fluid.absorb(fluid_populations(fluid),1.0/definition.world.tick_rate); }
  void advance_particles(double seconds,std::stop_token stop) {
    for(auto& system:particle_systems) {
      if(system.bodies.empty()) {
        system.runtime.integrate_native(seconds,particle_parallel_pass());
        for(auto& fluid:fluids)if(fluid_coupled(*fluid,system)) {
          const Box2dFluid::Population population{system.runtime.particles(),system.input.settings.use_document_gravity};
          fluid->release({&population,1},seconds);
        }
      }
      else {
        std::size_t count{};
        const auto particles=system.runtime.particles();
        const bool aligned=system.handles.size()==particles.size();
        for(std::size_t index=0;index<particles.size();++index) {
          auto& p=particles[index];
          if((++count&63)==0&&stop.stop_requested())return;
          b2BodyId handle=b2_nullBodyId;
          if(aligned)handle=system.handles[index];
          else if(const auto found=system.bodies.find(p.id);found!=system.bodies.end())handle=found->second.handle;
          if(B2_IS_NULL(handle)) {
            // Invisible zero-scale particles keep their identity and move once
            // per outer step, even when positive-scale peers use solver substeps.
            p.position.x+=p.velocity.x*seconds;p.position.y+=p.velocity.y*seconds;p.position.z+=p.velocity.z*seconds;
            p.rotation+=p.angular_velocity*seconds;
            continue;
          }
          const auto body=handle;
          const auto position=b2Body_GetPosition(body),velocity=b2Body_GetLinearVelocity(body);
          const double angle=-exact_angle(b2Body_GetRotation(body));
          p.position={position.x,-position.y,0};p.velocity={velocity.x,-velocity.y,0};
          p.rotation+=std::remainder(angle-p.rotation,2*pi);p.angular_velocity=-b2Body_GetAngularVelocity(body);
          p.mass=b2Body_GetMass(body);p.inertia=b2Body_GetRotationalInertia(body);
        }
      }
      system.runtime.finish_tick(seconds,particle_parallel_pass());
      const auto particles=system.runtime.particles();
      particle_parallel(particles.size(),[&](std::size_t begin,std::size_t end) {
        for(const auto& p:particles.subspan(begin,end-begin))
          if(!std::isfinite(p.position.x)||!std::isfinite(p.position.y)||!std::isfinite(p.position.z)||
              !std::isfinite(p.velocity.x)||!std::isfinite(p.velocity.y)||!std::isfinite(p.velocity.z)||!std::isfinite(p.rotation)||
              std::hypot(p.position.x,p.position.y,p.position.z)>10000)
            throw std::runtime_error("Particle simulation exceeded finite metric world extents");
      });
    }
  }
  std::vector<ParticleFrame> capture_particles() const {
    std::vector<ParticleFrame> result;
    for(const auto& system:particle_systems) {
      ParticleFrame frame;frame.owner=system.input.owner;frame.artboard=definition.world.artboard;
      frame.origin=definition.world.origin;frame.units_per_meter=definition.world.units_per_meter;
      frame.time=double(tick)/definition.world.tick_rate;frame.dimension=system.input.settings.dimension;
      const auto particles=system.runtime.particles();
      if(!particle_buffers.empty()){frame.particles=std::move(particle_buffers.back());particle_buffers.pop_back();}
      auto& copy=frame.particles.edit();copy.resize(particles.size());
      particle_parallel(particles.size(),[&](std::size_t begin,std::size_t end) {
        std::copy(particles.begin()+begin,particles.begin()+end,copy.begin()+begin);
      });
      const auto order=[](const auto& a,const auto& b){return ParticleOrder{}(a.id,b.id);};
      // Chronological single-emitter births already have canonical identities;
      // expiry preserves their order. Mixed emitters still use the same full sort.
      if(!std::ranges::is_sorted(frame.particles,order))std::ranges::sort(frame.particles,order);
      frame.retained_bytes=particle_snapshot_bytes(frame,particle_parallel_pass());result.push_back(std::move(frame));
    }
    return result;
  }
