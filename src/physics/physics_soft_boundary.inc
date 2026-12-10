  struct SoftBoundary {
    b2ShapeId shape;
    std::size_t a{},b{};
    b2Vec2 end{};
    float radius{};
  };
  std::vector<SoftBoundary> soft_boundaries;
  std::unordered_map<std::uint64_t,std::size_t> soft_boundary_shapes;
  struct SoftBoundaryContact {
    b2ContactData data;
    Box2dTaskScheduler::CallbackOrder order;
  };
  std::vector<SoftBoundaryContact> soft_boundary_contacts;
  std::atomic<std::size_t> soft_boundary_contact_count{};
  void initialize_soft_boundary_contacts() {
    soft_contacts.clear();soft_contact_cache.clear();soft_contact_dt=0;
    soft_boundary_contacts.resize(definition.soft_bodies.empty()?0:16384);soft_boundary_contact_count.store(0);
    if(soft_boundary_contacts.empty())return;
    b2World_SetPreSolveCallback(id,[](b2ShapeId a,b2ShapeId b,b2Manifold* manifold,void* context) {
      auto& world=*static_cast<World*>(context);
      const auto index=world.soft_boundary_contact_count.fetch_add(1,std::memory_order_relaxed);
      if(index<world.soft_boundary_contacts.size())world.soft_boundary_contacts[index]=
          {{a,b,*manifold},Box2dTaskScheduler::callback_order(index)};
      // A deforming edge belongs to two particles. Its reactions are solved in
      // that material space, not a second time against its fixture's first node.
      return false;
    },this);
  }
  void create_soft_boundary(const PhysicsDefinition::SoftBody& source,const std::vector<std::size_t>& indices) {
    const auto& mesh=source.mesh;std::size_t begin{};
    for(const auto end:mesh.boundary_ends) {
      if(end>mesh.boundary.size()||end<begin+3)throw std::runtime_error("Invalid Soft Body boundary");
      for(auto n=begin;n<end;++n) {
        const auto i=mesh.boundary[n],j=mesh.boundary[n+1==end?begin:n+1];
        if(i>=indices.size()||j>=indices.size())throw std::runtime_error("Invalid Soft Body boundary node");
        SoftBoundary edge;edge.a=indices[i];edge.b=indices[j];
        const auto a=b2Body_GetPosition(bodies[edge.a]),b=b2Body_GetPosition(bodies[edge.b]);
        edge.end={b.x-a.x,b.y-a.y};
        edge.radius=float(std::min(mesh.collision_radii[i],mesh.collision_radii[j])/definition.world.units_per_meter);
        const auto& body=definition.bodies[edge.a];auto shape=b2DefaultShapeDef();
        shape.density=0;shape.updateBodyMass=false;shape.enablePreSolveEvents=true;shape.userData=const_cast<CollisionBody*>(&body);
        shape.material.friction=float(body.intent.friction);shape.material.restitution=float(body.intent.restitution);
        shape.filter.categoryBits = std::uint64_t(body.intent.collision_category);
        shape.filter.maskBits = std::uint64_t(body.intent.collision_mask);
        const b2Capsule capsule{{},edge.end,edge.radius};
        edge.shape=b2CreateCapsuleShape(bodies[edge.a],&shape,&capsule);
        soft_boundary_shapes.emplace(b2StoreShapeId(edge.shape),soft_boundaries.size());soft_boundaries.push_back(edge);
      }
      begin=end;
    }
  }
  void update_soft_boundaries(bool current_positions=false) {
    // Thin, continuous edges follow both material endpoints. Particle mass stays
    // at the authored mesh nodes; changing this disposable fixture never changes it.
    for(auto& edge:soft_boundaries) {
      const auto a=current_positions?b2Body_GetPosition(bodies[edge.a]):soft_velocities[edge.a].center;
      const auto b=current_positions?b2Body_GetPosition(bodies[edge.b]):soft_velocities[edge.b].center;
      const b2Vec2 end{b.x-a.x,b.y-a.y};
      const float dx=end.x-edge.end.x,dy=end.y-edge.end.y,tolerance=edge.radius*.05f;
      if(dx*dx+dy*dy<=tolerance*tolerance)continue;
      const b2Capsule capsule{{},end,edge.radius};b2Shape_SetCapsule(edge.shape,&capsule);edge.end=end;
    }
  }
