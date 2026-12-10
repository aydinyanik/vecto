  if(editor_.physics.physics_mesh_visible())for(const auto& mesh:editor_.frame.physics_meshes())
    for(const auto& edge:mesh.edges)overlay.collision_shapes.push_back({mesh.vertices[edge[0]],mesh.vertices[edge[1]]});
  if (show_collision_shapes_ && !editor_.frame.physics_pending()) {
    for (const auto& definition : editor_.frame.physics_definitions()) {
      for (const auto& body : definition.bodies) {
        if(body.soft_body)continue;
        const auto& scene = editor_.frame.scene();
        const auto proxy = std::ranges::find(scene.manipulation_proxies, body.intent.owner,
                                             &core::ManipulationProxy::owner);
        std::optional<core::AffineTransform> physical;
        if(body.cloner||body.rope)physical=editor_.frame.physics_clone_pose(body.intent.owner);
        if(!physical&&proxy!=scene.manipulation_proxies.end())physical=proxy->world_matrix;
        if(!physical)continue;
        auto remainder = body.initial; remainder.tx = remainder.ty = 0;
        const auto remainder_inverse = core::inverse(remainder);
        if (!remainder_inverse) continue;
        auto outlines = body.pieces;
        if(body.capsule) {
          const auto a=(*body.capsule)[0],b=(*body.capsule)[1];const double axis=std::atan2(b.y-a.y,b.x-a.x);
          std::vector<core::Point> capsule;
          for(int end=0;end<2;++end)for(int j=0;j<=16;++j) {const auto p=end?a:b;const double angle=axis-std::numbers::pi*.5+end*std::numbers::pi+j*std::numbers::pi/16;
            capsule.push_back({p.x+body.radius*std::cos(angle),p.y+body.radius*std::sin(angle)});}
          outlines.push_back(std::move(capsule));
        } else if (body.radius > 0) {
          std::vector<core::Point> circle;
          for (std::size_t i = 0; i < 64; ++i) {
            const double angle = 2 * std::numbers::pi * double(i) / 64;
            circle.push_back({body.radius * std::cos(angle), body.radius * std::sin(angle)});
          }
          outlines.push_back(std::move(circle));
        } else if (outlines.empty()) outlines.emplace_back(body.corners.begin(), body.corners.end());
        for (auto& outline : outlines) {
          for (auto& point : outline) point = core::transform_point(*physical,
              core::transform_point(*remainder_inverse, point));
          overlay.collision_shapes.push_back(std::move(outline));
        }
      }
    }
  }

  for(const auto& [id,hinge]:hinge_overlays()) { (void)id;overlay.hinges.push_back(hinge); }
  const auto& force_document=editor_.session.displayed_document();
  for(const auto& id:editor_.session.selection().ordered)if(const auto* f=force_document.physics.find_physics_force(id)) {
    const auto matrix=force_document.world_matrix(id);if(!matrix)continue;
    const auto origin=core::transform_point(*matrix,{});
    if(f->kind==core::ForceKind::attractor||f->kind==core::ForceKind::vortex) {
      const auto* board=force_document.owning_artboard(id);if(!board)continue;
      const auto* world=force_document.physics.physics_world(board->id);
      const double units=world?world->units_per_meter:core::PhysicsWorldIntent{}.units_per_meter;
      const auto board_matrix=core::affine_from(board->transform);const auto inv=core::inverse(board_matrix);if(!inv)continue;
      const auto center=core::transform_point(*inv,origin);
      for(const auto radius:{f->core_radius,f->range}) {
        std::vector<core::Point> ring;
        for(int i=0;i<=64;++i) {
          const double angle=i*6.283185307179586/64;
          ring.push_back(core::transform_point(board_matrix,{center.x+std::cos(angle)*radius*units,
            center.y+std::sin(angle)*radius*units}));
        }
        overlay.collision_shapes.push_back(std::move(ring));
      }
      const double radial=f->kind==core::ForceKind::attractor?f->magnitude:f->radial_acceleration;
      const double spin=f->kind==core::ForceKind::vortex?f->magnitude:0;
      const double strength=std::hypot(radial,spin);if(strength==0)continue;
      const double radius=f->range*units*.5,length=std::min(48.0,radius*.5);
      for(const core::Point unit:std::array{core::Point{1,0},core::Point{0,1},core::Point{-1,0},core::Point{0,-1}}) {
        const core::Point start{center.x+unit.x*radius,center.y+unit.y*radius};
        const core::Point direction{(-unit.x*radial-unit.y*spin)/strength,(-unit.y*radial+unit.x*spin)/strength};
        const core::Point tip{start.x+direction.x*length,start.y+direction.y*length};
        std::array<core::Point,4> arrow{start,tip,core::Point{tip.x-direction.x*length*.3-direction.y*length*.2,
          tip.y-direction.y*length*.3+direction.x*length*.2},core::Point{tip.x-direction.x*length*.3+direction.y*length*.2,
          tip.y-direction.y*length*.3-direction.x*length*.2}};
        for(auto& p:arrow)p=core::transform_point(board_matrix,p);
        overlay.force_arrows.push_back(arrow);
      }
      continue;
    }
    auto direction=f->kind==core::ForceKind::wind?f->velocity:f->direction;
    if(f->local_direction)direction={matrix->a*direction.x+matrix->c*direction.y,matrix->b*direction.x+matrix->d*direction.y};
    const double length=std::hypot(direction.x,direction.y);if(length<1e-12)continue;
    const double sign=f->magnitude<0?-1:1;direction.x*=sign/length;direction.y*=sign/length;
    const core::Point tip{origin.x+direction.x*64,origin.y+direction.y*64};
    overlay.collision_shapes.push_back({origin,tip,{tip.x-direction.x*12-direction.y*7,tip.y-direction.y*12+direction.x*7},tip,
      {tip.x-direction.x*12+direction.y*7,tip.y-direction.y*12-direction.x*7},tip,origin});
  }
