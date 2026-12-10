  struct SoftSpring {
    std::size_t a{},b{};
    double rest{},minimum{},maximum{},frequency_scale{},inverse_mass{},spring_mass{},limit_mass{};
    double impulse{},gamma{},bias{},lower_impulse{},upper_impulse{},lower_bias{},upper_bias{};
    b2Vec2 direction{};
    bool rigid{};
  };
  void prepare_soft_springs(double dt) {
    for(auto& state:soft_states) {
      if(!state.awake)continue;
      // Damped reuse avoids sustaining high-frequency contact chatter at rest.
      const double warm=state.well_conditioned&&state.previous_dt>0?.5*dt/state.previous_dt:0;
      for(auto& s:state.springs) {
        const auto a=soft_velocities[state.body_indices[s.a]].center,b=soft_velocities[state.body_indices[s.b]].center;
        const double dx=b.x-a.x,dy=b.y-a.y,length=std::hypot(dx,dy);
        if(length<=1e-12)throw std::runtime_error("Soft Body edge became singular");
        const auto previous=s.direction;s.direction={float(dx/length),float(dy/length)};
        s.inverse_mass=state.inverse_masses[s.a]+state.inverse_masses[s.b];
        const double omega=2*pi*state.material[0]*s.frequency_scale;
        s.gamma=s.rigid?0:s.inverse_mass/(dt*(2*state.material[2]*omega+dt*omega*omega));
        s.bias=s.rigid?.2*(length-s.rest)/dt:(length-s.rest)*dt*omega*omega*s.gamma/s.inverse_mass;
        const double scale=warm*std::max(0.,double(previous.x*s.direction.x+previous.y*s.direction.y));
        s.impulse*=s.rigid?0:scale;s.lower_impulse=s.upper_impulse=0;
        s.lower_bias=(length-s.minimum)/dt;s.upper_bias=(length-s.maximum)/dt;
        if(s.rigid)s.bias=std::clamp(s.bias,s.upper_bias,s.lower_bias);
        s.spring_mass=1/(s.inverse_mass+s.gamma);s.limit_mass=1/s.inverse_mass;
        const double impulse=s.impulse+s.lower_impulse+s.upper_impulse;
        auto& va=soft_motion[state.body_indices[s.a]].linear;auto& vb=soft_motion[state.body_indices[s.b]].linear;
        va.x-=float(impulse*s.direction.x*state.inverse_masses[s.a]);va.y-=float(impulse*s.direction.y*state.inverse_masses[s.a]);
        vb.x+=float(impulse*s.direction.x*state.inverse_masses[s.b]);vb.y+=float(impulse*s.direction.y*state.inverse_masses[s.b]);
      }
    }
  }
  void solve_soft_springs(std::size_t index) {
    auto& state=soft_states[index];
    for(auto& s:state.springs) {
      auto& a=soft_motion[state.body_indices[s.a]].linear;auto& b=soft_motion[state.body_indices[s.b]].linear;
      const auto rate=[&]{return double((b.x-a.x)*s.direction.x+(b.y-a.y)*s.direction.y);};
      const auto apply=[&](double impulse) {
        if(impulse==0)return;
        const double x=impulse*s.direction.x,y=impulse*s.direction.y;
        a.x-=float(x*state.inverse_masses[s.a]);a.y-=float(y*state.inverse_masses[s.a]);
        b.x+=float(x*state.inverse_masses[s.b]);b.y+=float(y*state.inverse_masses[s.b]);
      };
      const double delta=-(rate()+s.bias+s.gamma*s.impulse)*s.spring_mass;
      s.impulse+=delta;apply(delta);
      if(s.rigid)continue;
      const double lower_rate=rate()+s.lower_bias;
      if(s.lower_impulse>0||lower_rate<0) {
        const double lower=std::max(0.,s.lower_impulse-lower_rate*s.limit_mass);
        apply(lower-s.lower_impulse);s.lower_impulse=lower;
      }
      const double upper_rate=rate()+s.upper_bias;
      if(s.upper_impulse<0||upper_rate>0) {
        const double upper=std::min(0.,s.upper_impulse-upper_rate*s.limit_mass);
        apply(upper-s.upper_impulse);s.upper_impulse=upper;
      }
    }
  }
