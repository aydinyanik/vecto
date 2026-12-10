  void fluid_material_rows(physics::flip::Boundaries& out,double dt) const {
    using namespace physics::flip;
    const auto material=[&](BoundaryRow row,double error,double frequency,double damping,bool rigid=false) {
      double inverse{};for(const auto& term:row.terms)inverse+=dot(term.jacobian.linear,term.jacobian.linear)*out.bodies[term.body].inverse_mass;
      if(inverse<=1e-20)return;
      const double omega=2*pi*frequency;
      row.compliance=rigid?0:inverse/(dt*(2*damping*omega+dt*omega*omega));
      row.target=rigid?-.2*error/dt:-error*dt*omega*omega*row.compliance/inverse;
      out.rows.push_back(std::move(row));
    };
    for(std::size_t n=0;n<soft_states.size();++n) {
      const auto& state=soft_states[n];const auto& mesh=definition.soft_bodies[n].mesh;
      for(const auto& spring:state.springs) {
        const auto a=state.body_indices[spring.a],b=state.body_indices[spring.b];
        const auto delta=sub(out.bodies[b].center,out.bodies[a].center);const double size=length(delta);
        if(size<=1e-12)continue;
        const auto direction=mul(delta,1/size);
        material({{{a,{mul(direction,-1),0}},{b,{direction,0}}}},size-spring.rest,
                 state.material[0]*spring.frequency_scale,state.material[2],spring.rigid);
      }
      for(std::size_t i=0;i<mesh.triangles.size();++i) {
        const auto& tri=mesh.triangles[i];std::array<Point,3> p;
        for(int k=0;k<3;++k)p[k]=out.bodies[state.body_indices[tri[k]]].center;
        const double area=.5*cross(sub(p[1],p[0]),sub(p[2],p[0])),rest=state.areas[i].rest,ratio=area/rest;
        const double error=rest*(ratio<.25?-3+16*(ratio-.25):ratio<1?1-1/ratio:ratio-1);
        BoundaryRow row;
        for(int k=0;k<3;++k)row.terms.push_back({state.body_indices[tri[k]],{{.5*(p[(k+1)%3].y-p[(k+2)%3].y),.5*(p[(k+2)%3].x-p[(k+1)%3].x)},0}});
        material(std::move(row),error,state.material[1]*state.areas[i].frequency_scale,state.material[2]);
      }
    }
    for(const auto& contact:soft_contacts)if(contact.impulse>0) {
      BoundaryRow row;row.target=-contact.bias;row.unilateral=true;
      for(std::size_t i=0;i<contact.count;++i) {
        const auto& node=contact.nodes[i];
        row.terms.push_back({node.index,{{contact.normal.x*node.weight,contact.normal.y*node.weight},node.normal_arm}});
      }
      const auto normal_index=out.rows.size();out.rows.push_back(std::move(row));
      if(contact.friction>0) {
        BoundaryRow tangent;tangent.friction_normal=normal_index;tangent.friction=contact.friction;
        for(std::size_t i=0;i<contact.count;++i) {
          const auto& node=contact.nodes[i];
          tangent.terms.push_back({node.index,{{contact.tangent.x*node.weight,contact.tangent.y*node.weight},node.tangent_arm}});
        }
        out.rows.push_back(std::move(tangent));
      }
    }
  }
