  void create_guide(const PhysicsHinge& c,b2BodyId a,b2BodyId b,b2Vec2 pa,b2Vec2 pb) {
    const auto& s=c.settings;
    if(!valid_constraint_settings(s)||B2_ID_EQUALS(a,b)||
        (b2Body_GetType(a)!=b2_dynamicBody&&b2Body_GetType(b)!=b2_dynamicBody))
      throw std::runtime_error("Constraint requires valid settings, distinct bodies and a Dynamic endpoint");
    const auto local_a=b2Body_GetLocalPoint(a,pa),local_b=b2Body_GetLocalPoint(b,pb);
    b2JointId created{b2_nullJointId};
    if(s.kind==ConstraintKind::target_spring) {
      if(!c.a||c.b||b2Body_GetType(a)!=b2_dynamicBody)throw std::runtime_error("Target Spring requires Dynamic A and World B");
      auto joint=b2DefaultMouseJointDef();joint.bodyIdA=b;joint.bodyIdB=a;
      joint.target=pa;joint.maxForce=float(c.target.cap);joint.hertz=float(c.target.frequency);
      joint.dampingRatio=float(c.target.damping);created=b2CreateMouseJoint(id,&joint);
    } else if(s.kind==ConstraintKind::distance||s.kind==ConstraintKind::spring||s.kind==ConstraintKind::tether) {
      auto joint=b2DefaultDistanceJointDef();joint.bodyIdA=a;joint.bodyIdB=b;
      joint.localAnchorA=local_a;joint.localAnchorB=local_b;
      joint.length=float(s.rest_length);joint.collideConnected=c.collide_connected;
      joint.enableSpring=s.kind!=ConstraintKind::distance;
      joint.hertz=s.kind==ConstraintKind::tether?0:float(s.frequency);
      joint.dampingRatio=float(s.damping);
      // Pinned Box2D 3.1.1: false enableSpring overrides limits with a rigid rod.
      // Zero Hz with enableSpring true skips elasticity but retains unilateral limits.
      joint.enableLimit=s.kind==ConstraintKind::tether;
      joint.minLength=.005f;joint.maxLength=float(s.maximum_length);
      created=b2CreateDistanceJoint(id,&joint);
    } else if(s.kind==ConstraintKind::slider) {
      auto joint=b2DefaultPrismaticJointDef();joint.bodyIdA=a;joint.bodyIdB=b;
      // Preserve the authored relative placement, with zero travel at initialization.
      joint.localAnchorA=b2Body_GetLocalPoint(a,pb);joint.localAnchorB=local_b;
      joint.localAxisA=b2Body_GetLocalVector(a,{float(s.axis.x),float(-s.axis.y)});
      joint.referenceAngle=0;joint.enableLimit=c.limits_enabled;
      joint.lowerTranslation=float(s.lower_translation);joint.upperTranslation=float(s.upper_translation);
      joint.collideConnected=c.collide_connected;created=b2CreatePrismaticJoint(id,&joint);register_drive(c,created,a,b);
    } else if(s.kind==ConstraintKind::suspension) {
      auto joint=b2DefaultWheelJointDef();joint.bodyIdA=a;joint.bodyIdB=b;
      joint.localAnchorA=b2Body_GetLocalPoint(a,pb);joint.localAnchorB=local_b;
      joint.localAxisA=b2Body_GetLocalVector(a,{float(s.axis.x),float(-s.axis.y)});
      joint.enableSpring=true;joint.hertz=float(s.frequency);joint.dampingRatio=float(s.damping);
      joint.enableLimit=c.limits_enabled;joint.lowerTranslation=float(s.lower_translation);joint.upperTranslation=float(s.upper_translation);
      joint.collideConnected=c.collide_connected;created=b2CreateWheelJoint(id,&joint);register_drive(c,created,a,b);
    } else if(s.kind==ConstraintKind::weld) {
      auto joint=b2DefaultWeldJointDef();joint.bodyIdA=a;joint.bodyIdB=b;
      joint.localAnchorA=b2Body_GetLocalPoint(a,pb);joint.localAnchorB=local_b;
      joint.referenceAngle=0;joint.linearHertz=s.compliant?float(s.frequency):0;
      joint.angularHertz=s.compliant?float(s.angular_frequency):0;
      joint.linearDampingRatio=float(s.damping);joint.angularDampingRatio=float(s.angular_damping);
      joint.collideConnected=c.collide_connected;created=b2CreateWeldJoint(id,&joint);
    } else throw std::runtime_error("Unknown constraint kind");
    register_connection(c,created,c.a?a:b,c.a?pa:pb);
  }
