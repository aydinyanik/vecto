  void create_hinges() {
    if(definition.hinges.size()>2048) throw std::runtime_error("World exceeds 2048 hinges");
    if(definition.hinges.empty()) return;
    auto ground_settings=b2DefaultBodyDef();
    const auto ground=b2CreateBody(id,&ground_settings);
    const double units=definition.world.units_per_meter;
    const auto metric=[&](Point p) {
      if(!std::isfinite(p.x)||!std::isfinite(p.y)||
          std::hypot(p.x-definition.world.origin.x,p.y-definition.world.origin.y)/units>10000)
        throw std::runtime_error("Hinge anchor is outside supported metric extents");
      return b2Vec2{float((p.x-definition.world.origin.x)/units),float(-(p.y-definition.world.origin.y)/units)};
    };
    const auto handle=[&](const std::optional<Uuid>& owner) {
      if(!owner) return ground;
      for(std::size_t i=0;i<definition.bodies.size();++i)
        if(definition.bodies[i].intent.owner==*owner) return bodies[i];
      throw std::runtime_error("Missing hinge body");
    };
    for(const auto& hinge:definition.hinges) {
      if(hinge.settings.kind!=ConstraintKind::hinge) {
        create_guide(hinge,handle(hinge.a),handle(hinge.b),metric(hinge.anchor_a),metric(hinge.anchor_b));
        continue;
      }
      auto joint=b2DefaultRevoluteJointDef();
      joint.bodyIdA=handle(hinge.a);joint.bodyIdB=handle(hinge.b);
      if(B2_ID_EQUALS(joint.bodyIdA,joint.bodyIdB) ||
          (b2Body_GetType(joint.bodyIdA)!=b2_dynamicBody && b2Body_GetType(joint.bodyIdB)!=b2_dynamicBody))
        throw std::runtime_error("Hinge requires distinct bodies and a Dynamic endpoint");
      joint.localAnchorA=b2Body_GetLocalPoint(joint.bodyIdA,metric(hinge.anchor_a));
      joint.localAnchorB=b2Body_GetLocalPoint(joint.bodyIdB,metric(hinge.anchor_b));
      // Initial orientation is folded into each body's affine remainder. Both
      // solver angles start at zero; positive UI B-minus-A rotation is clockwise.
      joint.referenceAngle=0;
      if(!std::isfinite(hinge.bend_stiffness)||hinge.bend_stiffness<0||
          !std::isfinite(hinge.bend_damping)||hinge.bend_damping<0||hinge.bend_damping>2)
        throw std::runtime_error("Invalid Rope bend material");
      if(hinge.bend_stiffness>0) {
        const double ia=b2Body_GetRotationalInertia(joint.bodyIdA),ib=b2Body_GetRotationalInertia(joint.bodyIdB);
        const double inverse_inertia=(ia>0?1/ia:0)+(ib>0?1/ib:0);
        joint.enableSpring=inverse_inertia>0;
        joint.hertz=float(std::sqrt(hinge.bend_stiffness*inverse_inertia)/(2*pi));
        joint.dampingRatio=float(hinge.bend_damping);
      }
      if(!std::isfinite(hinge.lower_angle)||!std::isfinite(hinge.upper_angle)||
          hinge.lower_angle < -178 || hinge.upper_angle > 178 || hinge.lower_angle>hinge.upper_angle)
        throw std::runtime_error("Hinge limits must be ordered within -178 to 178 degrees");
      joint.enableLimit=hinge.limits_enabled;
      joint.lowerAngle=float(-hinge.upper_angle*pi/180);
      joint.upperAngle=float(-hinge.lower_angle*pi/180);
      joint.collideConnected=hinge.collide_connected;
      const auto created=b2CreateRevoluteJoint(id,&joint);
      register_connection(hinge,created,hinge.a?joint.bodyIdA:joint.bodyIdB,metric(hinge.a?hinge.anchor_a:hinge.anchor_b));
      register_drive(hinge,created,joint.bodyIdA,joint.bodyIdB);
      register_rope_material(hinge,created,joint.bodyIdA,joint.bodyIdB);
    }
    rope_material_inputs(definition.world.start_frame);
  }
