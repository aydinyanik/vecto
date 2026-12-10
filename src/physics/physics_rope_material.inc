  struct RopeMaterialConstraint {
    b2JointId joint;
    std::size_t material{};
    double frequency_per_speed{},hertz{-1};
  };
  std::vector<RopeMaterialConstraint> rope_materials;
  std::vector<double> rope_wave_speeds;
  std::uint32_t rope_substeps{};
  static double rope_wave_speed(double stretchiness) {
    if(!std::isfinite(stretchiness)||stretchiness<0||stretchiness>100)
      throw std::runtime_error("Invalid Rope stretchiness");
    return 100*std::pow(.01,stretchiness/100);
  }
  void register_rope_material(const PhysicsHinge& hinge,b2JointId joint,b2BodyId a,b2BodyId b) {
    if(!hinge.rope_material)return;
    if(*hinge.rope_material>=definition.ropes.size()||!std::isfinite(hinge.rope_axial_coefficient)||hinge.rope_axial_coefficient<=0)
      throw std::runtime_error("Invalid Rope axial material");
    const auto inverse_mass=[](b2BodyId body) {
      return b2Body_GetType(body)==b2_dynamicBody?1./b2Body_GetMass(body):0.;
    };
    // k = EA / dual length; EA = mass_per_length * wave_speed².
    // Convert the physical stiffness to this joint's actual reduced-mass Hertz.
    const double scale=std::sqrt(hinge.rope_axial_coefficient*(inverse_mass(a)+inverse_mass(b)))/(2*pi);
    const auto& material=definition.ropes[*hinge.rope_material];
    const double maximum_speed=material.stretchiness_track?rope_wave_speed(0):rope_wave_speed(material.stretchiness);
    const double required=std::ceil(4*scale*maximum_speed/definition.world.tick_rate);
    if(!std::isfinite(required)||required>256)
      throw std::runtime_error("Rope material exceeds the 256-substep budget; increase Max segment length or Stretchiness");
    rope_substeps=std::max(rope_substeps,std::uint32_t(std::max(1.,required)));
    rope_materials.push_back({joint,*hinge.rope_material,scale});
  }
  void rope_material_inputs(double frame) {
    rope_wave_speeds.resize(definition.ropes.size());
    for(std::size_t i=0;i<definition.ropes.size();++i) {
      const auto& material=definition.ropes[i];double value=material.stretchiness;
      if(material.stretchiness_track)if(const auto sampled=sample_track(*material.stretchiness_track,frame))
        value=std::clamp(std::get<double>(*sampled),0.,100.);
      rope_wave_speeds[i]=rope_wave_speed(value);
    }
    for(auto& material:rope_materials) {
      const double hertz=material.frequency_per_speed*rope_wave_speeds[material.material];
      if(hertz==material.hertz||!b2Joint_IsValid(material.joint))continue;
      b2Joint_SetConstraintTuning(material.joint,float(hertz),2);
      b2Body_SetAwake(b2Joint_GetBodyA(material.joint),true);
      b2Body_SetAwake(b2Joint_GetBodyB(material.joint),true);
      material.hertz=hertz;
    }
  }
