  PhysicsLoomPinSampler loom_pin_sampler;
  std::vector<Point> loom_pin_positions;
  std::vector<bool> loom_pin_jumps;
  std::size_t loom_pin_geometry_bytes{};

  std::vector<Point> sample_loom_pins(double frame,std::stop_token stop) {
    if(stop.stop_requested())return {};
    if(!loom_pin_sampler)loom_pin_sampler=definition.loom_pin_input.make_sampler();
    auto sampled=loom_pin_sampler(frame,definition.bodies,stop);
    if(stop.stop_requested())return {};
    if(sampled.positions.size()!=definition.bodies.size())throw std::runtime_error("Incomplete animated Loom pin sample");
    loom_pin_geometry_bytes=sampled.retained_geometry_bytes;
    if(loom_pin_geometry_bytes>kPhysicsDefinitionBudgetBytes-definition.loom_pin_input.retained_bytes)
      throw std::runtime_error("Animated Loom pin geometry exceeds the physics snapshot budget");
    return std::move(sampled.positions);
  }

  bool loom_pin_inputs(double first,double last,std::stop_token stop) {
    if(!definition.loom_pin_input.make_sampler)return true;
    loom_pin_jumps.assign(definition.bodies.size(),false);
    const auto& steps=definition.loom_pin_input.step_frames;
    auto begin=std::upper_bound(steps.begin(),steps.end(),first),end=std::upper_bound(begin,steps.end(),last);
    if(end-begin>16)throw std::runtime_error("Animated Loom pins exceed 16 Step boundaries in one physics tick");
    // A Step in an unrelated property must not turn a smoothly moving pin into
    // a teleport. Compare actual geometry on the two sides of each boundary.
    for(auto it=begin;it!=end;++it) {
      const auto before=sample_loom_pins(std::nextafter(*it,-std::numeric_limits<double>::infinity()),stop);
      if(stop.stop_requested())return false;
      const auto after=sample_loom_pins(*it,stop);
      if(stop.stop_requested())return false;
      for(std::size_t i=0;i<after.size();++i)
        if(std::hypot(after[i].x-before[i].x,after[i].y-before[i].y)>1e-6)loom_pin_jumps[i]=true;
    }
    loom_pin_positions=sample_loom_pins(last,stop);
    return !stop.stop_requested();
  }
