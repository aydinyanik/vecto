  // Keep the repeatedly updated solver values compact, separate from preparation
  // data. A complete occurrence's velocities then fit in the inner-loop cache.
  struct SoftMotion { b2Vec2 linear{};double angular{}; };
  struct SoftVelocity {
    b2Vec2 center{},displacement{},gravity_delta{};
    double inverse_mass{},inverse_inertia{};
    std::size_t island{};
    bool awake{},wake_contact{};
  };
  struct SoftContactNode { std::size_t index{};double weight{},normal_arm{},tangent_arm{}; };
  struct SoftContact {
    std::array<std::uint64_t,3> key{};
    std::array<SoftContactNode,4> nodes;
    std::size_t count{},island{};
    bool awake{};
    b2Vec2 normal{},tangent{};
    double normal_mass{},tangent_mass{},bias{},impulse{},tangent_impulse{},friction{},normal_speed{},tangent_speed{};
  };
  struct SoftContactCache {
    std::array<std::uint64_t,3> key{};
    b2Vec2 normal{};
    double normal_impulse{},tangent_impulse{};
  };
  std::vector<SoftVelocity> soft_velocities;
  std::vector<SoftMotion> soft_motion;
  std::vector<SoftContact> soft_contacts;
  std::vector<SoftContactCache> soft_contact_cache;
  double soft_contact_dt{};
  void add_soft_contact_side(SoftContact& contact,b2ShapeId shape,std::size_t body,b2Vec2 point,double sign) {
    const auto add=[&](std::size_t index,double weight) {
      if(std::abs(weight)<1e-8)return;
      const auto& v=soft_velocities[index];const b2Vec2 offset{point.x-v.center.x,point.y-v.center.y};
      auto& node=contact.nodes[contact.count++];node.index=index;node.weight=sign*weight;
      node.normal_arm=node.weight*(offset.x*contact.normal.y-offset.y*contact.normal.x);
      node.tangent_arm=node.weight*(offset.x*contact.tangent.y-offset.y*contact.tangent.x);
      contact.normal_mass+=node.weight*node.weight*v.inverse_mass+node.normal_arm*node.normal_arm*v.inverse_inertia;
      contact.tangent_mass+=node.weight*node.weight*v.inverse_mass+node.tangent_arm*node.tangent_arm*v.inverse_inertia;
    };
    const auto found=soft_boundary_shapes.find(b2StoreShapeId(shape));
    if(found==soft_boundary_shapes.end()){add(body,1);return;}
    const auto& edge=soft_boundaries[found->second];
    const auto a=soft_velocities[edge.a].center,b=soft_velocities[edge.b].center;
    const double dx=b.x-a.x,dy=b.y-a.y,length=dx*dx+dy*dy;
    const double t=length>0?std::clamp(((point.x-a.x)*dx+(point.y-a.y)*dy)/length,0.,1.):0;
    add(edge.a,1-t);add(edge.b,t);
  }
  double soft_contact_rate(const SoftContact& contact,bool tangent) const {
    const auto direction=tangent?contact.tangent:contact.normal;
    double rate=tangent?contact.tangent_speed:contact.normal_speed;
    for(std::size_t i=0;i<contact.count;++i) {
      const auto& node=contact.nodes[i];const auto& v=soft_motion[node.index];
      rate+=node.weight*(v.linear.x*direction.x+v.linear.y*direction.y)+v.angular*(tangent?node.tangent_arm:node.normal_arm);
    }
    return rate;
  }
  void apply_soft_contact(const SoftContact& contact,double impulse,bool tangent) {
    if(impulse==0)return;
    const auto direction=tangent?contact.tangent:contact.normal;
    for(std::size_t i=0;i<contact.count;++i) {
      const auto& node=contact.nodes[i];auto& v=soft_motion[node.index];const auto& mass=soft_velocities[node.index];
      const double scale=impulse*node.weight*mass.inverse_mass;
      v.linear.x+=float(scale*direction.x);v.linear.y+=float(scale*direction.y);
      v.angular+=impulse*(tangent?node.tangent_arm:node.normal_arm)*mass.inverse_inertia;
    }
  }
  void prepare_soft_contacts(double dt) {
    soft_contact_cache.clear();
    for(const auto& c:soft_contacts)if(c.impulse>0)
      soft_contact_cache.push_back({c.key,c.normal,c.impulse,c.tangent_impulse});
    std::ranges::sort(soft_contact_cache,{},&SoftContactCache::key);
    const double warm_scale=soft_contact_dt>0?.85*dt/soft_contact_dt:0;soft_contact_dt=dt;
    // Live Breakable fragments follow the compiled bodies; they are dynamic and rotate.
    const bool initialize=colliders_changed||soft_velocities.size()!=colliders.size();colliders_changed=false;
    soft_velocities.resize(colliders.size());soft_motion.resize(colliders.size());soft_contacts.clear();
    const auto gravity=b2World_GetGravity(id);const bool predict=force_inputs.empty();
    const auto dynamic=[&](std::size_t i){return i>=bodies.size()||definition.bodies[i].intent.mode==RigidBodyMode::dynamic;};
    const auto fixed_rotation=[&](std::size_t i){return i<bodies.size()&&definition.bodies[i].intent.fixed_rotation;};
    for(std::size_t i=0;i<colliders.size();++i) {
      const auto body=colliders[i];auto& v=soft_velocities[i];
      v.awake=b2Body_IsAwake(body);v.wake_contact=false;
      soft_motion[i]={b2Body_GetLinearVelocity(body),fixed_rotation(i)?0:b2Body_GetAngularVelocity(body)};
      // Include the upcoming gravity in friction's target velocity. Gravity is
      // integrated after these impulses; omitting it makes a stationary body
      // creep downhill by gravity * dt every step, however well friction solves.
      const float scale=predict&&dynamic(i)&&b2Body_GetLinearDamping(body)==0?
        float(dt)*b2Body_GetGravityScale(body):0;
      v.gravity_delta={scale*gravity.x,scale*gravity.y};
      const auto center=b2Body_GetWorldCenterOfMass(body);
      v.displacement=initialize?b2Vec2{}:b2Vec2{center.x-v.center.x,center.y-v.center.y};v.center=center;
      if(!initialize)continue;
      v.inverse_mass=0;v.inverse_inertia=0;
      if(!dynamic(i)||!b2Body_IsEnabled(body))continue;
      const double mass=b2Body_GetMass(body),inertia=b2Body_GetRotationalInertia(body);
      if(mass>0)v.inverse_mass=1/mass;
      if(inertia>0&&!fixed_rotation(i))v.inverse_inertia=1/inertia;
    }
    const auto count=soft_boundary_contact_count.load();
    if(count>soft_boundary_contacts.size())throw std::runtime_error("Soft Body contact budget exceeded");
    // Preserve Box2D's serial task/range traversal, rather than callback arrival
    // timing or shape-id order (which would change the material solve itself).
    std::ranges::sort(soft_boundary_contacts.begin(),soft_boundary_contacts.begin()+count,{},&SoftBoundaryContact::order);
    for(std::size_t i=0;i<count;++i) {
      const auto& data=soft_boundary_contacts[i].data;
      const auto* source_a=static_cast<const CollisionBody*>(b2Shape_GetUserData(data.shapeIdA));
      const auto* source_b=static_cast<const CollisionBody*>(b2Shape_GetUserData(data.shapeIdB));
      if(!source_a||!source_b)continue;
      // An artboard wall is an immovable side without a solver node.
      const bool wall_a=walls.owns(source_a),wall_b=walls.owns(source_b);
      // A fragment's shapes carry its source body's data; its solver node is its own body.
      const auto node=[&](b2ShapeId shape,const CollisionBody* source)->std::optional<std::size_t> {
        const auto body=b2Shape_GetBody(shape);
        if(const auto found=fragment_colliders.find(b2StoreBodyId(body));found!=fragment_colliders.end())return found->second;
        const auto address=reinterpret_cast<std::uintptr_t>(source),begin=reinterpret_cast<std::uintptr_t>(definition.bodies.data());
        const auto index=(address-begin)/sizeof(CollisionBody);
        if(address<begin||(address-begin)%sizeof(CollisionBody)||index>=bodies.size()||!B2_ID_EQUALS(bodies[index],body))
          return std::nullopt;
        return index;
      };
      const auto node_a=wall_a?std::optional<std::size_t>{0}:node(data.shapeIdA,source_a);
      const auto node_b=wall_b?std::optional<std::size_t>{0}:node(data.shapeIdB,source_b);
      if(!node_a||!node_b)continue;
      const auto a=*node_a,b=*node_b;
      for(int k=0;k<data.manifold.pointCount;++k) {
        const auto& point=data.manifold.points[k];SoftContact c;c.normal=data.manifold.normal;c.tangent={-c.normal.y,c.normal.x};
        c.key={b2StoreShapeId(data.shapeIdA),b2StoreShapeId(data.shapeIdB),point.id};
        if(!wall_a)add_soft_contact_side(c,data.shapeIdA,a,point.point,-1);
        if(!wall_b)add_soft_contact_side(c,data.shapeIdB,b,point.point,1);
        if(c.normal_mass<=0)continue;
        double separation=point.separation;
        for(std::size_t n=0;n<c.count;++n) {
          const auto& contact_node=c.nodes[n];const auto d=soft_velocities[contact_node.index].displacement;
          separation+=contact_node.weight*(d.x*c.normal.x+d.y*c.normal.y);
        }
        c.bias=(separation>0?separation:.2*separation)/dt;c.bias=std::max(-3.,c.bias);
        const double rate=soft_contact_rate(c,false);
        if(rate<-1&&separation<=0)c.bias=std::min(c.bias,std::max(source_a->intent.restitution,source_b->intent.restitution)*rate);
        c.friction=std::sqrt(source_a->intent.friction*source_b->intent.friction);
        const auto cached=std::ranges::lower_bound(soft_contact_cache,c.key,{},&SoftContactCache::key);
        if(cached!=soft_contact_cache.end()&&cached->key==c.key&&cached->normal.x*c.normal.x+cached->normal.y*c.normal.y>.9) {
          c.impulse=warm_scale*cached->normal_impulse;
          c.tangent_impulse=std::clamp(warm_scale*cached->tangent_impulse,-c.friction*c.impulse,c.friction*c.impulse);
        }
        bool awake{};for(std::size_t n=0;n<c.count;++n)awake|=soft_velocities[c.nodes[n].index].awake;
        if(awake)for(std::size_t n=0;n<c.count;++n)soft_velocities[c.nodes[n].index].wake_contact=true;
        // Gravity prediction and prescribed collider motion are constant during
        // a sweep. Keep only responding nodes in the repeatedly visited list.
        const auto node_count=c.count;c.count=0;
        for(std::size_t n=0;n<node_count;++n) {
          const auto contact_node=c.nodes[n];const auto& prepared=soft_velocities[contact_node.index];
          const auto gravity_delta=prepared.gravity_delta;
          c.tangent_speed+=contact_node.weight*(gravity_delta.x*c.tangent.x+gravity_delta.y*c.tangent.y);
          if(prepared.inverse_mass>0||prepared.inverse_inertia>0)c.nodes[c.count++]=contact_node;
          else {
            const auto& velocity=soft_motion[contact_node.index];
            c.normal_speed+=contact_node.weight*(velocity.linear.x*c.normal.x+velocity.linear.y*c.normal.y)+velocity.angular*contact_node.normal_arm;
            c.tangent_speed+=contact_node.weight*(velocity.linear.x*c.tangent.x+velocity.linear.y*c.tangent.y)+velocity.angular*contact_node.tangent_arm;
          }
        }
        c.normal_mass=1/c.normal_mass;if(c.tangent_mass>0)c.tangent_mass=1/c.tangent_mass;
        soft_contacts.push_back(c);
        if(soft_contacts.size()>16384)throw std::runtime_error("Soft Body contact budget exceeded");
      }
    }
    // Retain resting support and static friction between solver callbacks.
    for(const auto& c:soft_contacts){apply_soft_contact(c,c.impulse,false);apply_soft_contact(c,c.tangent_impulse,true);}
  }
  bool soft_contact_ready(const SoftContact& c) const {
    if(!c.awake)return true;
    if(soft_contact_rate(c,false)+c.bias<-.01)return false;
    if(c.impulse>0&&std::abs(c.tangent_impulse)<c.friction*c.impulse*.99&&std::abs(soft_contact_rate(c,true))>.001)return false;
    return true;
  }
  void solve_soft_contacts() {
    // Feed Box2D's manifolds into the material sweep. Edge reactions are shared
    // by both endpoints, and Coulomb friction uses the same authored materials
    // as the native contact solve rather than hiding sliding with extra damping.
    for(auto& c:soft_contacts) {
      if(!c.awake||!soft_active_islands[c.island])continue;
      const double rate=soft_contact_rate(c,false);
      const double next=std::max(0.,c.impulse-(rate+c.bias)*c.normal_mass),delta=next-c.impulse;c.impulse=next;
      apply_soft_contact(c,delta,false);
      if(c.friction<=0||c.tangent_mass<=0)continue;
      const double limit=c.friction*c.impulse;
      const double friction=std::clamp(c.tangent_impulse-soft_contact_rate(c,true)*c.tangent_mass,-limit,limit);
      apply_soft_contact(c,friction-c.tangent_impulse,true);c.tangent_impulse=friction;
    }
  }
  void apply_soft_impulses() {
    for(std::size_t i=0;i<colliders.size();++i) {
      const auto body=colliders[i];const auto& after=soft_velocities[i];
      const auto& motion=soft_motion[i];
      if(after.inverse_mass<=0||(!after.awake&&!after.wake_contact))continue;
      const auto before=b2Body_GetLinearVelocity(body);
      b2Body_ApplyLinearImpulseToCenter(body,{float((motion.linear.x-before.x)/after.inverse_mass),float((motion.linear.y-before.y)/after.inverse_mass)},after.wake_contact);
      if(after.inverse_inertia>0)b2Body_ApplyAngularImpulse(body,float((motion.angular-b2Body_GetAngularVelocity(body))/after.inverse_inertia),after.wake_contact);
    }
  }
