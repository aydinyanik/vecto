  struct Drive {
    std::size_t definition_index{},a{},b{};
    b2JointId joint;
    b2BodyId body_a,body_b;
    PhysicsMotorState state;
  };
  std::vector<Drive> drives;
  void register_drive(const PhysicsHinge& c,b2JointId joint,b2BodyId a,b2BodyId b) {
    if(c.motor.mode!=MotorMode::off&&c.motor.mode!=MotorMode::speed&&c.motor.mode!=MotorMode::target)
      throw std::runtime_error("Invalid motor mode");
    for(auto p:kMotorProperties) {const auto [low,high]=motor_range(c.settings.kind,p);const auto n=*motor_number(c.motor,p);
      if(!std::isfinite(n)||n<low||n>high)throw std::runtime_error("Invalid motor parameter");}
    if(!supports_motor(c.settings.kind)||c.motor.mode==MotorMode::off)return;
    const auto index=[&](const std::optional<Uuid>& owner) {
      for(std::size_t i=0;i<definition.bodies.size();++i)
        if(owner==definition.bodies[i].intent.owner)return i;
      return definition.bodies.size(); // disposable World sentinel
    };
    drives.push_back({std::size_t(&c-definition.hinges.data()),index(c.a),index(c.b),joint,a,b,{c.id}});
  }
  std::pair<double,double> drive_measurement(const Drive& drive) const {
    const auto& c=definition.hinges[drive.definition_index];
    if(c.settings.kind==ConstraintKind::slider)
      return {b2PrismaticJoint_GetTranslation(drive.joint),b2PrismaticJoint_GetSpeed(drive.joint)};
    const double a=drive.a<angles.size()?angles[drive.a]:0,b=drive.b<angles.size()?angles[drive.b]:0;
    return {-(b-a)*180/pi,-double(b2Body_GetAngularVelocity(drive.body_b)-b2Body_GetAngularVelocity(drive.body_a))*180/pi};
  }
  void motor_inputs(double frame) {
    for(auto& drive:drives) {
      if(!b2Joint_IsValid(drive.joint))continue;
      const auto& c=definition.hinges[drive.definition_index];auto m=c.motor;
      for(std::size_t i=0;i<kMotorProperties.size();++i) {
        const auto [low,high]=motor_range(c.settings.kind,kMotorProperties[i]);
        auto* value=motor_number(m,kMotorProperties[i]);
        *value=std::clamp(physics_number(c.motor_tracks[i],frame,*value,std::max(std::abs(low),high)),low,high);
      }
      const auto [position,velocity]=drive_measurement(drive);
      m.cap*=drive_strengths[drive.definition_index];
      const bool slider=c.settings.kind==ConstraintKind::slider;
      const bool stops=c.limits_enabled&&(slider||c.settings.kind==ConstraintKind::hinge);
      const double low=slider?c.settings.lower_translation:c.lower_angle;
      const double high=slider?c.settings.upper_translation:c.upper_angle;
      if(stops)m.target=std::clamp(m.target,low,high);
      double command=m.mode==MotorMode::speed?m.speed:
          std::clamp((m.gain*(m.target-position)-m.damping*velocity)/
              (1+m.damping+m.gain/definition.world.tick_rate),-m.speed_cap,m.speed_cap);
      if(stops&&((position<=low&&command<0)||(position>=high&&command>0)))command=0;
      const bool enabled=m.cap>0;
      if(enabled&&(command!=drive.state.command||m.cap!=drive.state.cap))b2Joint_WakeBodies(drive.joint);
      drive.state.command=enabled?command:0;drive.state.cap=m.cap;drive.state.enabled=enabled;
      if(slider) {
        b2PrismaticJoint_EnableMotor(drive.joint,enabled);
        b2PrismaticJoint_SetMaxMotorForce(drive.joint,float(m.cap));
        b2PrismaticJoint_SetMotorSpeed(drive.joint,float(command));
      } else if(c.settings.kind==ConstraintKind::suspension) {
        b2WheelJoint_EnableMotor(drive.joint,enabled);
        b2WheelJoint_SetMaxMotorTorque(drive.joint,float(m.cap));
        b2WheelJoint_SetMotorSpeed(drive.joint,float(-command*pi/180));
      } else {
        b2RevoluteJoint_EnableMotor(drive.joint,enabled);
        b2RevoluteJoint_SetMaxMotorTorque(drive.joint,float(m.cap));
        b2RevoluteJoint_SetMotorSpeed(drive.joint,float(-command*pi/180));
      }
    }
  }
  std::vector<PhysicsMotorState> capture_motors() {
    std::vector<PhysicsMotorState> result;result.reserve(drives.size());
    for(auto& drive:drives) {
      if(!b2Joint_IsValid(drive.joint)) {drive.state.enabled=drive.state.saturated=drive.state.stalled=false;
        drive.state.command=drive.state.load=drive.state.cap=0;result.push_back(drive.state);continue;}
      const auto [position,velocity]=drive_measurement(drive);
      auto& s=drive.state;s.position=position;s.velocity=velocity;
      const auto kind=definition.hinges[drive.definition_index].settings.kind;
      s.load=kind==ConstraintKind::slider?b2PrismaticJoint_GetMotorForce(drive.joint):
          kind==ConstraintKind::suspension?-b2WheelJoint_GetMotorTorque(drive.joint):-b2RevoluteJoint_GetMotorTorque(drive.joint);
      s.saturated=s.enabled&&s.cap>0&&std::abs(s.load)>=s.cap*.99;
      const double tolerance=kind==ConstraintKind::slider?.01:1;
      s.stalled=s.saturated&&std::abs(s.command)>tolerance&&std::abs(velocity)<tolerance;
      result.push_back(s);
    }
    return result;
  }
