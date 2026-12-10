  struct Connection {
    std::size_t definition_index{};
    b2JointId joint;
    b2BodyId sample_body;
    b2Vec2 sample_local;
    std::vector<PhysicsForceField> drive_fields,break_fields;
    ConstraintBreakSettings breakage;
    PhysicsConstraintState state;
    std::uint32_t key{};
    std::uint64_t overload_ticks{};
  };
  std::vector<Connection> connections;
  std::vector<std::size_t> pending_breaks;
  std::vector<double> drive_strengths;
  void register_connection(const PhysicsHinge& c,b2JointId joint,b2BodyId sample_body,b2Vec2 point) {
    for(auto p:kConstraintNumbers)if(const auto* n=constraint_number(c,p)) {
      const auto [lo,hi]=constraint_range(p);if(!std::isfinite(*n)||*n<lo||*n>hi)throw std::runtime_error("Invalid target or break parameter");
    }
    if(c.drive_fields.size()>256||c.break_fields.size()>256)throw std::runtime_error("Constraint exceeds 256 Field layers per channel");
    std::uint32_t key=2166136261u;for(unsigned char ch:c.id.text())key=(key^ch)*16777619u;
    connections.push_back({std::size_t(&c-definition.hinges.data()),joint,sample_body,
      b2Body_GetLocalPoint(sample_body,point),c.drive_fields,c.break_fields,c.breakage,{c.id},key});
  }
  void sample_connection_fields(std::vector<PhysicsForceField>& fields,double frame) {
    for(auto& f:fields) {
      sample_physics_field_layer(f,frame);
      if(!f.motion.empty())f.transform=force_transform(f.motion,frame);
      sample_physics_field_noise(f,frame);
      if(f.strength_track)if(const auto v=sample_track(*f.strength_track,frame))if(const auto* n=std::get_if<double>(&*v))f.assignment.strength=std::clamp(*n,0.,1.);
      if(f.blend_track)if(const auto v=sample_track(*f.blend_track,frame))if(const auto* n=std::get_if<std::int64_t>(&*v))f.assignment.blend_mode=FieldBlendMode(std::clamp(*n,std::int64_t{0},std::int64_t(FieldBlendMode::power)));
    }
  }
  void connection_inputs(double frame) {
    const double units=definition.world.units_per_meter;
    for(auto& runtime:connections) {
      if(runtime.state.break_tick>=0)continue;
      const auto& c=definition.hinges[runtime.definition_index];
      // Only sampled scalar intent is copied per tick; Field/track storage is reused.
      struct Sample {ConstraintSettings settings;TargetSpringSettings target;ConstraintBreakSettings breakage;};
      Sample s{c.settings,c.target,c.breakage};
      for(std::size_t i=0;i<kConstraintNumbers.size();++i)if(auto* n=constraint_number(s,kConstraintNumbers[i])) {
        const auto [lo,hi]=constraint_range(kConstraintNumbers[i]);
        *n=std::clamp(physics_number(c.number_tracks[i],frame,*n,std::max(std::abs(lo),hi)),lo,hi);
      }
      for(std::size_t i=0;i<kConstraintFlags.size();++i)if(c.flag_tracks[i])
        if(const auto v=sample_track(*c.flag_tracks[i],frame))if(const auto* b=std::get_if<bool>(&*v))*constraint_flag(s,kConstraintFlags[i])=*b;
      sample_connection_fields(runtime.drive_fields,frame);sample_connection_fields(runtime.break_fields,frame);
      const auto p=b2Body_GetWorldPoint(runtime.sample_body,runtime.sample_local);
      const Point point{definition.world.origin.x+p.x*units,definition.world.origin.y-p.y*units};
      const double drive=c.fields_valid?PhysicsForceFieldSampler(runtime.drive_fields, frame)(point,runtime.key):0;
      const double strength=c.fields_valid?PhysicsForceFieldSampler(runtime.break_fields, frame)(point,runtime.key):1;
      drive_strengths[runtime.definition_index]=drive;runtime.state.drive_strength=drive;
      runtime.breakage=s.breakage;
      if(!c.fields_valid)runtime.breakage.force_enabled=runtime.breakage.torque_enabled=false;
      runtime.state.force_threshold=std::max(1e-6,s.breakage.force*strength);
      runtime.state.torque_threshold=std::max(1e-6,s.breakage.torque*strength);
      if(c.settings.kind==ConstraintKind::target_spring) {
        const b2Vec2 target{float((s.target.position.x-definition.world.origin.x)/units),
          float(-(s.target.position.y-definition.world.origin.y)/units)};
        if(std::hypot(target.x,target.y)>10000)throw std::runtime_error("Target is outside supported metric extents");
        const float cap=float(s.target.cap*drive),frequency=float(std::min(s.target.frequency,definition.world.tick_rate/4.0)),damping=float(s.target.damping);
        const auto previous=b2MouseJoint_GetTarget(runtime.joint);
        if(cap>0&&(target.x!=previous.x||target.y!=previous.y||cap!=b2MouseJoint_GetMaxForce(runtime.joint)||
            frequency!=b2MouseJoint_GetSpringHertz(runtime.joint)||damping!=b2MouseJoint_GetSpringDampingRatio(runtime.joint)))
          b2Joint_WakeBodies(runtime.joint);
        b2MouseJoint_SetTarget(runtime.joint,target);
        b2MouseJoint_SetMaxForce(runtime.joint,cap);
        b2MouseJoint_SetSpringHertz(runtime.joint,frequency);
        b2MouseJoint_SetSpringDampingRatio(runtime.joint,damping);
      }
    }
  }
  void finish_connections() {
    pending_breaks.clear();
    for(std::size_t i=0;i<connections.size();++i) {
      auto& c=connections[i];if(c.state.break_tick>=0)continue;
      const auto force=b2Joint_GetConstraintForce(c.joint);
      c.state.force=std::hypot(force.x,force.y);c.state.torque=std::abs(b2Joint_GetConstraintTorque(c.joint));
      const bool overload=(c.breakage.force_enabled&&c.state.force>c.state.force_threshold)||
        (c.breakage.torque_enabled&&c.state.torque>c.state.torque_threshold);
      c.overload_ticks=overload?c.overload_ticks+1:0;
      c.state.overload_seconds=double(c.overload_ticks)/definition.world.tick_rate;
      if(overload&&c.state.overload_seconds+1e-12>=c.breakage.hold)pending_breaks.push_back(i);
    }
    std::ranges::sort(pending_breaks,[&](auto a,auto b){return connections[a].state.id.text()<connections[b].state.id.text();});
    // Box2D has completed the fixed step. Read all reactions before removing any
    // joint; authored nodes and history never participate in this boundary.
    for(const auto i:pending_breaks) {
      auto& c=connections[i];b2DestroyJoint(c.joint);c.state.break_tick=tick+1;
      drive_strengths[c.definition_index]=0;
    }
  }
  std::vector<PhysicsConstraintState> capture_connections() const {
    std::vector<PhysicsConstraintState> result;result.reserve(connections.size());
    for(const auto& c:connections)result.push_back(c.state);
    std::ranges::sort(result,{},[](const auto& c){return c.id.text();});return result;
  }
