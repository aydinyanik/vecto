  struct alignas(64) SoftMaterialLane {
    std::atomic<unsigned> completed{};
    std::uint64_t visits{};
    // One cache line per lane; the explicit pad keeps it free of implicit padding.
    std::byte pad[64 - 2 * sizeof(std::uint64_t)]{};
  };
  std::array<SoftMaterialLane,64> soft_material_lanes;
  static void wait_soft_material_phase(const std::atomic<unsigned>& phase,unsigned expected) noexcept {
    // These are short, bounded solver passes on a CPU-bounded resident group.
    // Avoid a kernel wakeup per pass, but yield periodically to other runnable work.
    for(unsigned spin=0;phase.load(std::memory_order_acquire)<expected;++spin)
      if((spin&63)==63)std::this_thread::yield();
  }
  unsigned soft_material_task_count() const {
    if(!scheduler||scheduler->worker_count()<2)return 1;
    std::size_t active{},constraints{};
    for(const auto& state:soft_states)if(soft_active_islands[state.island]) {
      ++active;constraints+=state.springs.size()+state.areas.size();
    }
    // Amortize synchronization across substantial material work, rather than
    // waking every lane for one or two small bodies. Reuse the Box2D pool budget.
    const auto count=std::min<std::size_t>({scheduler->worker_count(),active,constraints/512});
    return unsigned(std::max(std::size_t{1},count));
  }
  std::uint64_t solve_soft_material_range(std::size_t begin,std::size_t end,bool check_motion) {
    std::uint64_t visits{};
    for(std::size_t i=begin;i<end;++i) {
      auto& state=soft_states[i];const auto& mesh=definition.soft_bodies[i].mesh;
      if(!soft_active_islands[state.island])continue;
      if(check_motion)for(std::size_t n=0;n<state.nodes.size();++n) {
        const auto v=soft_motion[state.body_indices[n]].linear;state.rigid_velocities[n]={v.x,v.y};
      }
      // Each occurrence owns distinct particle velocities, springs and areas.
      // Their internal order is identical in the serial and parallel paths.
      solve_soft_springs(i);
      visits+=state.springs.size()+state.areas.size();
      for(std::size_t j=0;j<mesh.triangles.size();++j) {
        const auto& tri=mesh.triangles[j];auto& constraint=state.areas[j];
        std::array<b2Vec2,3> velocity;
        const auto gradient=constraint.gradient;
        for(int k=0;k<3;++k)velocity[k]=soft_motion[state.body_indices[tri[k]]].linear;
        const auto rate=[&] {
          double value{};for(int k=0;k<3;++k)value+=gradient[k].x*velocity[k].x+gradient[k].y*velocity[k].y;
          return value;
        };
        const auto apply=[&](double impulse) {
          for(int k=0;k<3;++k) {
            const double scale=impulse*state.inverse_masses[tri[k]];
            velocity[k].x+=float(scale*gradient[k].x);velocity[k].y+=float(scale*gradient[k].y);
          }
        };
        const double next=std::clamp(constraint.impulse-(rate()+constraint.bias+constraint.gamma*constraint.impulse)*
            constraint.spring_mass,-constraint.limit,constraint.limit);
        const double delta=next-constraint.impulse;constraint.impulse=next;
        apply(delta);
        // Speculative unilateral signed-area limit. Unlike the material spring,
        // this guard has no compliance: compressed cells cannot spend their
        // remaining orientation margin on closing velocity before contact.
        const double guard_rate=rate()+constraint.guard_bias;
        if(constraint.guard_impulse<0||guard_rate>0) {
          const double guard=std::min(0.,constraint.guard_impulse-guard_rate*constraint.guard_mass);
          apply(guard-constraint.guard_impulse);constraint.guard_impulse=guard;
        }
        for(int k=0;k<3;++k)soft_motion[state.body_indices[tri[k]]].linear=velocity[k];
      }
    }
    return visits;
  }
  void solve_soft_materials(double dt,PhysicsFrame& work) {
    unsigned iteration{};bool ready{};
    const auto check_motion=[&] {return iteration<6&&(iteration+1)%2==0;};
    const auto finish_sweep=[&] {
      solve_soft_contacts();
      ready=(check_motion()||(iteration+1)%4==0)&&soft_islands_ready(dt,check_motion(),iteration+1);
      ++iteration;
    };
    const auto count=soft_material_task_count();
    if(count>1) {
      for(unsigned lane=0;lane<count;++lane)soft_material_lanes[lane].completed.store(0,std::memory_order_relaxed);
      std::atomic<unsigned> phase{};
      bool serial_tail{};
      auto task=[&](unsigned lane) noexcept {
        const auto begin=soft_states.size()*lane/count,end=soft_states.size()*(lane+1)/count;
        std::uint64_t visits{};unsigned pass{};
        do {
          visits+=solve_soft_material_range(begin,end,check_motion());
          ++pass;
          if(lane==0) {
            for(unsigned helper=1;helper<count;++helper)
              wait_soft_material_phase(soft_material_lanes[helper].completed,pass);
            // Keep ordered contacts and convergence on the simulation owner,
            // where preparation and native writeback also consume these values.
            ++work.soft_parallel_material_sweeps;
            finish_sweep();serial_tail=soft_material_task_count()<2;
            phase.store(pass,std::memory_order_release);
          } else {
            soft_material_lanes[lane].completed.store(pass,std::memory_order_release);
            wait_soft_material_phase(phase,pass);
          }
        } while(iteration<32&&!ready&&!serial_tail);
        soft_material_lanes[lane].visits=visits;
      };
      // Keep the same tasks resident for the iterative solve, instead of
      // dispatching another batch at every sweep. finish fences all task state.
      scheduler->run_tasks(count,[](unsigned lane,void* context) noexcept {
        (*static_cast<decltype(task)*>(context))(lane);
      },&task);
      for(unsigned lane=0;lane<count;++lane)work.soft_constraint_visits+=soft_material_lanes[lane].visits;
    }
    // Small workloads, threading Off, and a small unconverged tail use exactly
    // the same material/contact sequence without worker synchronization.
    while(iteration<32&&!ready) {
      work.soft_constraint_visits+=solve_soft_material_range(0,soft_states.size(),check_motion());
      finish_sweep();
    }
  }
