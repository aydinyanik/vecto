  struct SoftArea {
    bool warm_start{};
    double rest{}, current{}, frequency_scale{}, impulse{}, gamma{}, bias{}, inverse_mass{}, limit{}, guard_impulse{}, guard_bias{},spring_mass{},guard_mass{};
    std::array<b2Vec2,3> gradient;
  };
  struct SoftState {
    std::vector<b2BodyId> nodes;
    std::vector<SoftSpring> springs;
    std::vector<SoftArea> areas;
    std::vector<std::size_t> body_indices;
    std::vector<double> inverse_masses;
    std::vector<Point> rigid_velocities;
    std::array<double,3> material{};
    std::size_t island{};
    double mass{},previous_dt{},quiet_time{};
    bool well_conditioned{true},awake{true};
  };
  std::vector<SoftState> soft_states;
  std::vector<std::uint8_t> soft_active_islands;
  void create_soft_bodies() {
    soft_states.clear();soft_velocities.clear();soft_motion.clear();soft_boundaries.clear();soft_boundary_shapes.clear();
    initialize_soft_boundary_contacts();
    for(const auto& source:definition.soft_bodies) {
      const auto& mesh=source.mesh;SoftState state;
      if(mesh.vertices.empty()||mesh.vertices.size()!=source.bodies.size()||mesh.vertices.size()>geometry::kSoftBodyNodeLimit||
          mesh.triangles.size()>geometry::kSoftBodyTriangleLimit||mesh.edges.size()>3*geometry::kSoftBodyNodeLimit)
        throw std::runtime_error("Invalid Soft Body mesh budget");
      for(std::size_t i=0;i<3;++i)if(!std::isfinite(source.material[i])||source.material[i]<kPhysicsNumbers[10+i].minimum||
          source.material[i]>kPhysicsNumbers[10+i].maximum)throw std::runtime_error("Invalid Soft Body material");
      for(const auto& owner:source.bodies) {
        const auto it=std::ranges::find(definition.bodies,owner,[](const auto& b){return b.intent.owner;});
        if(it==definition.bodies.end()||it->soft_body!=source.owner||it->particle_mass<=0)
          throw std::runtime_error("Missing Soft Body particle");
        const auto handle=bodies[std::size_t(it-definition.bodies.begin())];
        state.body_indices.push_back(std::size_t(it-definition.bodies.begin()));
        state.nodes.push_back(handle);state.mass+=b2Body_GetMass(handle);state.inverse_masses.push_back(1./b2Body_GetMass(handle));
      }
      state.rigid_velocities.resize(state.nodes.size());
      std::vector<double> strains(mesh.edges.size(),.25);double rest_area{};
      for(const auto& tri:mesh.triangles) {
        for(auto i:tri)if(i>=state.nodes.size())throw std::runtime_error("Invalid Soft Body triangle");
        const auto a=b2Body_GetPosition(state.nodes[tri[0]]),b=b2Body_GetPosition(state.nodes[tri[1]]),c=b2Body_GetPosition(state.nodes[tri[2]]);
        const double area=.5*((b.x-a.x)*(c.y-a.y)-(b.y-a.y)*(c.x-a.x));
        if(!std::isfinite(area)||area>=-1e-10)throw std::runtime_error("Degenerate Soft Body rest triangle");
        SoftArea constraint;constraint.rest=area;state.areas.push_back(constraint);rest_area-=area;
        const std::array lengths{std::hypot(b.x-a.x,b.y-a.y),std::hypot(c.x-b.x,c.y-b.y),std::hypot(a.x-c.x,a.y-c.y)};
        const double perimeter=lengths[0]+lengths[1]+lengths[2];
        // Retain half of each triangle's rest triangle-inequality margin. These
        // strain limits protect boundary ears within the shared contact
        // solve, while ordinary material strains stay compliant.
        const double strain=.5*(perimeter-2*std::ranges::max(lengths))/perimeter;
        state.areas.back().warm_start=strain>=.05;
        // Near-collapsed cells have too little strain margin for the adaptive
        // path. Keep cold material solves and the full step budget below 1%.
        state.well_conditioned&=strain>=.01;
        for(int k=0;k<3;++k) {
          std::array edge{tri[k],tri[(k+1)%3]};if(edge[0]>edge[1])std::swap(edge[0],edge[1]);
          const auto it=std::ranges::find(mesh.edges,edge);
          if(it==mesh.edges.end())throw std::runtime_error("Missing Soft Body triangle edge");
          auto& limit=strains[std::size_t(it-mesh.edges.begin())];limit=std::min(limit,strain);
        }
      }
      // Calibrate against each triangle's own rest-area mass. Summing its three
      // particle masses counts incident neighbours again and softens thin strips.
      for(auto& constraint:state.areas)constraint.frequency_scale=std::sqrt(rest_area/-constraint.rest);
      for(const auto& edge:mesh.edges) {
        if(edge[0]>=state.nodes.size()||edge[1]>=state.nodes.size()||edge[0]==edge[1])throw std::runtime_error("Invalid Soft Body edge");
        SoftSpring spring;spring.a=edge[0];spring.b=edge[1];
        const auto a=b2Body_GetPosition(state.nodes[edge[0]]),b=b2Body_GetPosition(state.nodes[edge[1]]);
        spring.rest=std::hypot(b.x-a.x,b.y-a.y);
        const double strain=strains[std::size_t(&edge-mesh.edges.data())];
        spring.minimum=spring.rest*(1-strain);spring.maximum=spring.rest*(1+strain);
        // A thin cell has too little strain margin for a compliant contact guard.
        spring.rigid=strain<.05;
        // Rest-area mass calibration keeps material response from depending on proxy disk area.
        spring.frequency_scale=std::sqrt(state.mass/(1/state.inverse_masses[edge[0]]+1/state.inverse_masses[edge[1]]));
        state.springs.push_back(spring);
      }
      create_soft_boundary(source,state.body_indices);
      state.material=source.material;soft_states.push_back(std::move(state));
    }
  }
  void soft_inputs(double frame) {
    for(std::size_t i=0;i<soft_states.size();++i) {
      auto& state=soft_states[i];const auto& source=definition.soft_bodies[i];auto next=source.material;
      for(std::size_t j=0;j<3;++j)next[j]=std::clamp(physics_number(source.tracks[j],frame,next[j],kPhysicsNumbers[10+j].maximum),
          kPhysicsNumbers[10+j].minimum,kPhysicsNumbers[10+j].maximum);
      if(next==state.material)continue;
      state.material=next;state.previous_dt=0;
      for(auto node:state.nodes)b2Body_SetAwake(node,true);
    }
  }
  std::size_t soft_island(std::size_t index) {
    while(soft_velocities[index].island!=index) {
      auto& parent=soft_velocities[index].island;
      parent=soft_velocities[parent].island;index=parent;
    }
    return index;
  }
  void prepare_soft_islands() {
    if(soft_states.size()==1||soft_contacts.empty()) {
      soft_active_islands.assign(soft_states.size(),1);
      for(std::size_t i=0;i<soft_states.size();++i)soft_states[i].island=i;
      for(auto& contact:soft_contacts)contact.island=0;
      return;
    }
    soft_active_islands.assign(soft_velocities.size(),1);
    for(std::size_t i=0;i<soft_velocities.size();++i)soft_velocities[i].island=i;
    for(const auto& state:soft_states)for(auto i:state.body_indices)
      soft_velocities[i].island=state.body_indices.front();
    // Only shared responding velocities couple this material solve. A floor or
    // kinematic obstacle cannot transfer an impulse between separate occurrences;
    // contacts through a movable rigid body must keep those occurrences together.
    for(auto& contact:soft_contacts) {
      auto root=soft_velocities.size();
      for(std::size_t n=0;n<contact.count;++n) {
        const auto index=contact.nodes[n].index;const auto& v=soft_velocities[index];
        if(v.inverse_mass<=0&&v.inverse_inertia<=0)continue;
        const auto other=soft_island(index);
        if(root==soft_velocities.size())root=other;
        else {
          const auto first=std::min(root,other),last=std::max(root,other);
          soft_velocities[last].island=first;root=first;
        }
      }
      contact.island=root;
    }
    for(auto& state:soft_states)state.island=soft_island(state.body_indices.front());
    for(auto& contact:soft_contacts)contact.island=soft_island(contact.island);
  }
  void prepare_soft_awake() {
    std::ranges::fill(soft_active_islands,0);
    for(const auto& state:soft_states)for(auto i:state.body_indices)
      if(soft_velocities[i].awake||soft_velocities[i].wake_contact)soft_active_islands[state.island]=1;
    for(const auto& contact:soft_contacts)for(std::size_t n=0;n<contact.count;++n) {
      const auto& v=soft_velocities[contact.nodes[n].index];
      if(v.awake||v.wake_contact)soft_active_islands[contact.island]=1;
    }
    for(auto& state:soft_states) {
      state.awake=soft_active_islands[state.island]!=0;
      if(state.awake)for(auto i:state.body_indices)soft_velocities[i].wake_contact=true;
    }
    for(auto& contact:soft_contacts)contact.awake=soft_active_islands[contact.island]!=0;
  }
  bool soft_orientation_ready(std::size_t s,double dt) const {
    // The linearized area guard can lose accuracy during a concentrated corner
    // contact. Check the actual next-step triangle, then continue the same
    // coupled velocity solve when it needs more iterations.
    const auto& state=soft_states[s];const auto& mesh=definition.soft_bodies[s].mesh;
    if(!state.awake)return true;
    const auto predicted=[&](std::size_t n) {
      const auto& v=soft_velocities[state.body_indices[n]];
      const auto linear=soft_motion[state.body_indices[n]].linear;
      return Point{v.center.x+dt*linear.x,v.center.y+dt*linear.y};
    };
    for(std::size_t i=0;i<mesh.triangles.size();++i) {
      const auto& tri=mesh.triangles[i];const auto a=predicted(tri[0]),b=predicted(tri[1]),c=predicted(tri[2]);
      const double area=.5*((b.x-a.x)*(c.y-a.y)-(b.y-a.y)*(c.x-a.x));
      if(area>state.areas[i].rest*.25)return false;
    }
    return true;
  }
  bool soft_islands_ready(double dt,bool check_motion,std::size_t iteration) {
    // Early exits also require motion convergence; thin cells retain their
    // eight-sweep cadence. Difficult impacts keep only their own group active.
    std::ranges::fill(soft_active_islands,0);
    for(std::size_t s=0;s<soft_states.size();++s) {
      const auto& state=soft_states[s];bool moving{};
      if(!state.awake)continue;
      if(!state.well_conditioned&&iteration%8!=0)soft_active_islands[state.island]=1;
      if(check_motion)for(std::size_t n=0;n<state.nodes.size();++n) {
        const auto previous=state.rigid_velocities[n];const auto velocity=soft_motion[state.body_indices[n]].linear;
        moving|=std::abs(previous.x-velocity.x)+std::abs(previous.y-velocity.y)>1e-5;
      }
      if(moving||!soft_orientation_ready(s,dt))soft_active_islands[state.island]=1;
    }
    for(const auto& contact:soft_contacts)
      if(!soft_contact_ready(contact))soft_active_islands[contact.island]=1;
    return std::ranges::none_of(soft_active_islands,[](auto active){return active!=0;});
  }
  void stabilize_soft_orientation(double dt) {
    // A contact at an exceptionally thin cusp can exhaust the bounded sweeps.
    // Line-search only the internal deformation velocity before integration.
    // Its rigid component retains the body's linear and angular momentum; this
    // never changes a vertex position or the authored/rest geometry.
    for(std::size_t s=0;s<soft_states.size();++s) {
      if(soft_orientation_ready(s,dt))continue;
      auto& state=soft_states[s];const auto& mesh=definition.soft_bodies[s].mesh;
      Point center{},velocity{};
      for(std::size_t n=0;n<state.nodes.size();++n) {
        const auto& v=soft_velocities[state.body_indices[n]];const double mass=1/state.inverse_masses[n];
        const auto linear=soft_motion[state.body_indices[n]].linear;
        center.x+=mass*v.center.x;center.y+=mass*v.center.y;velocity.x+=mass*linear.x;velocity.y+=mass*linear.y;
      }
      center.x/=state.mass;center.y/=state.mass;velocity.x/=state.mass;velocity.y/=state.mass;
      double momentum{},inertia{};
      for(std::size_t n=0;n<state.nodes.size();++n) {
        const auto& v=soft_velocities[state.body_indices[n]];const double mass=1/state.inverse_masses[n];
        const double x=v.center.x-center.x,y=v.center.y-center.y;
        const auto linear=soft_motion[state.body_indices[n]].linear;
        momentum+=mass*(x*(linear.y-velocity.y)-y*(linear.x-velocity.x));inertia+=mass*(x*x+y*y);
      }
      const double angular=inertia>1e-16?momentum/inertia:0;
      for(std::size_t n=0;n<state.nodes.size();++n) {
        const auto& v=soft_velocities[state.body_indices[n]];
        state.rigid_velocities[n]={velocity.x-angular*(v.center.y-center.y),velocity.y+angular*(v.center.x-center.x)};
      }
      const auto candidate=[&](std::size_t n,double fraction) {
        const auto& v=soft_motion[state.body_indices[n]];const auto r=state.rigid_velocities[n];
        return b2Vec2{float(r.x+fraction*(v.linear.x-r.x)),float(r.y+fraction*(v.linear.y-r.y))};
      };
      const auto valid=[&](double fraction) {
        const auto predicted=[&](std::size_t n) {
          const auto& v=soft_velocities[state.body_indices[n]];const auto next=candidate(n,fraction);
          return Point{v.center.x+dt*next.x,v.center.y+dt*next.y};
        };
        for(std::size_t i=0;i<mesh.triangles.size();++i) {
          const auto& tri=mesh.triangles[i];const auto a=predicted(tri[0]),b=predicted(tri[1]),c=predicted(tri[2]);
          const double area=.5*((b.x-a.x)*(c.y-a.y)-(b.y-a.y)*(c.x-a.x));
          // A compressed cell may lose 1% per step down to the floor. Without the floor,
          // steady pressure shrinks it until float rounding turns it inside out.
          const double current=state.areas[i].current,floor=state.areas[i].rest*.01;
          const double shrunk=std::min(current*.99,std::max(floor,current));
          if(area>std::max(state.areas[i].rest*.25,shrunk))return false;
        }
        return true;
      };
      if(valid(1))continue;
      double low{},high=1;
      for(int i=0;i<24;++i) {const double mid=(low+high)*.5;if(valid(mid))low=mid;else high=mid;}
      for(std::size_t n=0;n<state.nodes.size();++n)soft_motion[state.body_indices[n]].linear=candidate(n,low);
    }
  }
#include "physics_soft_material.inc"
  void soft_area_impulses(double dt,PhysicsFrame& work) {
    auto start=std::chrono::steady_clock::now();
    prepare_soft_contacts(dt);
    prepare_soft_islands();
    prepare_soft_awake();
    prepare_soft_springs(dt);
    for(std::size_t i=0;i<soft_states.size();++i) {
      auto& state=soft_states[i];const auto& mesh=definition.soft_bodies[i].mesh;
      if(!state.awake)continue;
      const double warm=state.well_conditioned&&state.previous_dt>0?.5*dt/state.previous_dt:0;
      for(std::size_t j=0;j<mesh.triangles.size();++j) {
        const auto& tri=mesh.triangles[j];auto& constraint=state.areas[j];
        std::array<b2Vec2,3> p;std::array<double,3> mass;
        for(int k=0;k<3;++k) {p[k]=soft_velocities[state.body_indices[tri[k]]].center;mass[k]=1/state.inverse_masses[tri[k]];}
        const double area=.5*((p[1].x-p[0].x)*(p[2].y-p[0].y)-(p[1].y-p[0].y)*(p[2].x-p[0].x));
        constraint.current=area;const double rest=constraint.rest;
        if(!std::isfinite(area))throw std::runtime_error("Nonfinite Soft Body state");
        double inverse_mass{},max_acceleration{};
        for(int k=0;k<3;++k) {
          auto& g=constraint.gradient[k];
          g={.5f*(p[(k+1)%3].y-p[(k+2)%3].y),.5f*(p[(k+2)%3].x-p[(k+1)%3].x)};
          inverse_mass+=(g.x*g.x+g.y*g.y)/mass[k];
          max_acceleration=std::max(max_acceleration,std::hypot(g.x,g.y)/mass[k]);
        }
        if(inverse_mass<=1e-12)throw std::runtime_error("Soft Body area constraint became singular");
        const double omega=2*pi*state.material[1]*constraint.frequency_scale;
        // Solve the coupled velocity constraints, rather than summing independent
        // stiff forces at shared vertices. Compliance is the implicit spring/damper
        // discretization; each triangle retains equal-and-opposite area impulses.
        // Continue the compression barrier with its tangent below 1/4 rest area.
        // Contact can momentarily fold a cell between solves: a finite restoring
        // constraint must recover its orientation instead of aborting the world or
        // reversing the force at the old reciprocal barrier's singularity.
        const double ratio=area/rest;
        const double error=rest*(ratio<.25 ? -3+16*(ratio-.25) : ratio<1 ? 1-1/ratio : ratio-1);
        constraint.gamma=inverse_mass/(dt*(2*state.material[2]*omega+dt*omega*omega));
        constraint.bias=error*dt*omega*omega*constraint.gamma/inverse_mass;
        constraint.inverse_mass=inverse_mass;
        constraint.limit=10000*dt/std::max(max_acceleration,1e-12);
        constraint.impulse=std::clamp(constraint.impulse*(constraint.warm_start?warm:0),-constraint.limit,constraint.limit);
        constraint.guard_impulse=0;constraint.guard_bias=(area-.75*rest)/dt;
        constraint.spring_mass=1/(inverse_mass+constraint.gamma);constraint.guard_mass=1/inverse_mass;
        for(int k=0;k<3;++k) {
          auto& velocity=soft_motion[state.body_indices[tri[k]]].linear;
          const double scale=(constraint.impulse+constraint.guard_impulse)*state.inverse_masses[tri[k]];
          velocity.x+=float(scale*constraint.gradient[k].x);velocity.y+=float(scale*constraint.gradient[k].y);
        }
      }
      state.previous_dt=dt;
    }
    work.soft_prepare_ms+=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();
    start=std::chrono::steady_clock::now();
    solve_soft_materials(dt,work);
    stabilize_soft_orientation(dt);
    apply_soft_impulses();
    work.soft_solve_ms+=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();
  }
  std::uint32_t soft_step_count(PhysicsFrame& work) const {
    const auto maximum=std::max(32u,definition.world.substeps);
    // Animated material changes and externally driven bodies retain the fully
    // qualified step budget. Low-speed, gravity-only motion can use larger steps.
    if(!definition.forces.empty()||graph_force_sampler||colliders.size()>bodies.size())return maximum;
    for(const auto& state:soft_states)if(state.previous_dt==0||!state.well_conditioned)return maximum;
    double distance=std::numeric_limits<double>::max();
    for(const auto& edge:soft_boundaries)distance=std::min(distance,4.*edge.radius);
    // In pinned Box2D 3.1.1, manifolds include 2 cm of speculative separation.
    // Half that envelope bounds each side's travel, including two approaching
    // soft edges. Tiny rendering-tolerance padding is not the detection range.
    distance=std::max(distance,.01*double(b2GetLengthUnitsPerMeter()));
    const auto gravity=b2World_GetGravity(id);const double acceleration=std::hypot(gravity.x,gravity.y);
    double speed{};
    for(std::size_t i=0;i<bodies.size();++i) {
      const auto& source=definition.bodies[i];
      if(!source.soft_body) {
        if(source.intent.mode!=RigidBodyMode::static_body)return maximum;
        continue;
      }
      if(b2Body_GetLinearDamping(bodies[i])>0||b2Body_GetAngularDamping(bodies[i])>0)return maximum;
      const auto velocity=b2Body_GetLinearVelocity(bodies[i]);
      speed=std::max(speed,std::hypot(velocity.x,velocity.y)+acceleration*std::abs(b2Body_GetGravityScale(bodies[i]))/definition.world.tick_rate);
    }
    const double required=std::ceil(speed/(definition.world.tick_rate*std::max(distance,1e-6)));
    const auto motion_steps=std::max(definition.world.substeps,std::uint32_t(std::clamp(required,4.,32.)));
    work.soft_motion_substeps+=motion_steps;
    const auto contacts=std::min(soft_boundary_contact_count.load(),soft_boundary_contacts.size());
    for(std::size_t c=0;c<contacts;++c)for(int p=0;p<soft_boundary_contacts[c].data.manifold.pointCount;++p)
      if(soft_boundary_contacts[c].data.manifold.points[p].separation<-.0025f) {
        ++work.soft_contact_refinement_ticks;return maximum;
      }
    return motion_steps;
  }
  void sleep_soft_islands(PhysicsFrame& work) {
    // Box2D sees separate particles; sleep an entire contacting soft group only
    // after every particle meets its native sleep threshold for half a second.
    if(!definition.forces.empty()||!definition.hinges.empty())return;
    for(const auto& body:definition.bodies)
      if(!body.soft_body&&body.intent.mode!=RigidBodyMode::static_body)return;
    for(auto& state:soft_states) {
      bool quiet=true;
      for(const auto node:state.nodes) {
        const auto velocity=b2Body_GetLinearVelocity(node);const auto threshold=b2Body_GetSleepThreshold(node);
        if(!b2Body_IsSleepEnabled(node)||velocity.x*velocity.x+velocity.y*velocity.y>threshold*threshold) {quiet=false;break;}
      }
      state.quiet_time=quiet?state.quiet_time+1./definition.world.tick_rate:0;
    }
    bool refreshed{};
    for(const auto& state:soft_states) {
      if(state.quiet_time<.5)continue;
      if(std::ranges::any_of(soft_states,[&](const auto& other){return other.island==state.island&&other.quiet_time<.5;}))continue;
      if(!refreshed) {
        // Publish the last integration's edge positions before pausing a group.
        const auto start=std::chrono::steady_clock::now();update_soft_boundaries(true);
        work.soft_boundary_ms+=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();refreshed=true;
      }
      for(auto& other:soft_states)if(other.island==state.island) {
        for(const auto node:other.nodes)b2Body_SetAwake(node,false);
        other.quiet_time=0;
      }
    }
  }
#include "physics_fluid_material.inc"
  bool step(std::stop_token stop,PhysicsFrame& work) {
    const double frame=definition.world.start_frame+double(tick)*definition.fps/definition.world.tick_rate;
    for(auto& fluid:fluids){fluid->inputs(frame);absorb_fluid_particles(*fluid);}
    if(soft_states.empty()&&fluids.empty()) {
      b2World_Step(id,1.f/float(definition.world.tick_rate),int(rope_substeps));fracture.collect();return true;
    }
    if(fluids.empty()&&std::ranges::none_of(colliders,[](const auto body){return b2Body_IsAwake(body);})) {
      if(stop.stop_requested())return false;
      b2World_Step(id,1.f/float(definition.world.tick_rate),int(rope_substeps));fracture.collect();return true;
    }
    // Bound travel by collision thickness, not tiny internal triangle altitudes.
    // Actual compressed contacts can still double this bounded step budget.
    auto count=std::max(soft_states.empty()?definition.world.substeps:soft_step_count(work),rope_substeps);
    for(const auto& fluid:fluids)count=fluid->substeps(count);
    // Progress is counted in eighths of a substep. Compressed soft contacts
    // take half steps; a liquid step that cannot be solved (CFL overrun or an
    // unsettled contact set) halves its step down to an eighth.
    constexpr std::uint32_t parts=8;
    for(std::uint32_t i=0;i<parts*count;) {
      if(stop.stop_requested())return false;
      bool compressed=false;
      const auto contacts=std::min(soft_boundary_contact_count.load(),soft_boundary_contacts.size());
      for(std::size_t c=0;c<contacts&&!compressed;++c)for(int p=0;p<soft_boundary_contacts[c].data.manifold.pointCount;++p)
        if(soft_boundary_contacts[c].data.manifold.points[p].separation<-.0025f){compressed=true;break;}
      auto interval=std::min(compressed?parts/2:parts,parts*count-i);
      // After a subdivided liquid step, grow back through aligned power-of-two steps.
      if(i%(parts/2))interval=std::min(interval,i&(~i+1));
      double dt=interval/(double(parts)*definition.world.tick_rate*count);
      if(i) {
        for(const auto& force:force_inputs)if(force.intent.kind!=ForceKind::impulse)apply_force_sites(force);
        apply_particle_loads(false);
      }
      // Domains solve in order, each seeing the solids after earlier domains'
      // impulses. A domain that needs a shorter step reverts the whole pass.
      for(std::size_t d=0;d<fluids.size();) {
        const auto solved=fluids[d]->solve(stop,work,double(float(dt)),[&](auto& input,double step){fluid_material_rows(input,step);},interval==1);
        if(solved==Box2dFluid::Solve::cancelled)return false;
        if(solved==Box2dFluid::Solve::solved){++d;continue;}
        while(d>0)fluids[--d]->revert();
        interval/=2;dt=interval/(double(parts)*definition.world.tick_rate*count);
      }
      if(!soft_states.empty())soft_area_impulses(dt,work);
      auto start=std::chrono::steady_clock::now();update_soft_boundaries();
      work.soft_boundary_ms+=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();
      soft_boundary_contact_count.store(0);start=std::chrono::steady_clock::now();b2World_Step(id,float(dt),1);fracture.collect();
      work.soft_integration_ms+=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();
      for(auto& fluid:fluids)fluid->finish(work,double(float(dt)));
      if(!soft_states.empty())++work.soft_substeps;
      i+=interval;
    }
    for(auto& fluid:fluids)fluid->inputs(frame+definition.fps/definition.world.tick_rate);
    if(fluids.empty())sleep_soft_islands(work);
    return true;
  }
