  std::string physics_warning;
#ifdef VECTO_HAS_PHYSICS
  std::vector<PhysicsPose> physics_poses;
  std::vector<PhysicsFracture> physics_fractures;
  physics_pending_ = false;
  const auto scoped_body = [&](const auto& value) { return frame_owner_in_scope(document, value.owner); };
  if (std::ranges::any_of(document.physics.rigid_bodies(), scoped_body) || std::ranges::any_of(document.physics.ropes(), scoped_body) ||
      std::ranges::any_of(document.physics.fluids(),scoped_body) || has_particle_systems) {
    if (!physics_simulation_) physics_simulation_ = std::make_shared<PhysicsWorker>();
    if (!physics_proxy_cache_) physics_proxy_cache_ = std::make_shared<CollisionProxyCache>();
    if (!physics_particle_cache_) physics_particle_cache_ = std::make_shared<ParticleDefinitionCache>();
    const bool camera_edit_candidate = source_changed && physics_definitions_ && document_id_ == document.id().text() &&
        structural_revision_ == document.structural_revision() && document.mutation_revision() == animation_source_revision_ + 1 &&
        !document.last_changed_nodes().empty() && std::ranges::all_of(document.last_changed_nodes(), [&](const auto& id) {
          const auto* children = document.children_of(id);
          return camera_of(document,id) && (!children || children->empty());
        });
    bool camera_only_edit = false;
    const bool definitions_stale = !physics_definitions_ ||
        physics_definitions_document_ != document.id().text() ||
        physics_definitions_revision_ != document.mutation_revision();
    if (definitions_stale) {
      physics_definitions_document_ = document.id().text();
      physics_definitions_revision_ = document.mutation_revision();
      auto definitions = std::make_shared<std::vector<PhysicsDefinition>>();
      physics_definition_warning_.clear();
      prepare_clone_rest(document);
      for (const auto& world : document.physics.physics_worlds()) {
        if (frame_scope_root_ && !frame_scope_boards_.contains(world.artboard)) continue;
        auto definition = physics_definition(document, world, physics_definition_warning_, physics_proxy_cache_.get(), {},
            physics_particle_cache_.get());
        if (!definition.bodies.empty()||definition.has_fluid_domain()||!definition.particles.empty()) definitions->push_back(std::move(definition));
      }
      const bool missing_particles = std::ranges::any_of(document.generate_modifiers(), [&](const auto& system) {
        return system.kind == GenerateModifierKind::particle_system && frame_owner_in_scope(document,system.id) &&
            std::ranges::none_of(*definitions,[&](const auto& definition) {
              return std::ranges::any_of(definition.particles,[&](const auto& particle) { return particle.owner == system.id; });
            });
      });
      if (missing_particles) return {&scene_,std::nullopt,EvaluationWarning{std::nullopt,
          physics_definition_warning_.empty() ? "Particle System requires a valid artboard simulation clock" : physics_definition_warning_,true},{}};
      // An otherwise empty camera can still feed an emitter through a graph
      // property read. Only reuse presentation after dependency keys agree.
      camera_only_edit = camera_edit_candidate && *physics_definitions_ == *definitions;
      if (camera_only_edit) for (std::size_t world = 0; world < definitions->size(); ++world) {
        const auto& previous = (*physics_definitions_)[world].particles;
        const auto& next = (*definitions)[world].particles;
        for (std::size_t particle = 0; particle < next.size(); ++particle) {
          const auto& before = previous[particle].birth_appearance_key;
          const auto& after = next[particle].birth_appearance_key;
          if (before != after && (!before || !after || *before != *after)) camera_only_edit = false;
        }
      }
      if (!camera_only_edit) {
        physics_definitions_ = std::move(definitions);
        fluid_surfaces_.clear(); fluid_surface_bytes_ = 0; fluid_data_grids_.clear(); fluid_data_bytes_ = 0;
      }
    }
    physics_warning = physics_definition_warning_;
    std::string error;
    auto result = physics_simulation_->request(physics_definitions_, frame, error);
    if (!result) {
      // A cached frame needs no live solve. The last live scene is an older
      // simulation state, which would flash between cached playback frames.
      if (restore_playback(document)) {
        trim_frame_ = previous_trim_frame;
        const auto cached = std::static_pointer_cast<const PlaybackScene>(playback_hit_->payload);
        return {&cached->scene, std::nullopt, cached->warning, {}};
      }
      physics_pending_ = true;
      return {&scene_, std::nullopt,
          EvaluationWarning{std::nullopt, "Simulation catching up; showing the last complete frame", true}, {}};
    }
    if (!error.empty()) return {&scene_, std::nullopt,
        EvaluationWarning{std::nullopt, error + "; showing the last complete frame", true}, {}};
    if(!result->warning.empty()) {
      if(!physics_warning.empty())physics_warning+='\n';
      physics_warning+=result->warning;
    }
    // A completed immutable snapshot is the only particle authority visible to
    // hierarchy evaluation. Camera-only edits keep the same output/template cache.
    if (!camera_only_edit || !physics_particles_ || physics_particle_frame_ != result->frame) {
      if (physics_particles_) for (const auto& particles : *physics_particles_) changed.push_back(particles.owner);
      // Alias the worker's immutable publication instead of copying its populations.
      physics_particles_ = std::shared_ptr<const std::vector<ParticleFrame>>(result, &result->particles);
      physics_particle_frame_ = result->frame;
      for (const auto& particles : *physics_particles_) changed.push_back(particles.owner);
    }
    physics_poses = result->poses;
    physics_fractures = result->fractures;
    physics_motors_=result->motors;
    physics_constraints_=result->constraints;
    for(const auto& fluid:physics_fluids_)changed.push_back(fluid.owner);
    physics_fluids_=result->fluids;
    for(const auto& fluid:physics_fluids_)changed.push_back(fluid.owner);
  } else {
    if (physics_particles_) for (const auto& particles : *physics_particles_) changed.push_back(particles.owner);
    physics_particles_.reset();
    physics_particle_frame_.reset();
    for(const auto& fluid:physics_fluids_)changed.push_back(fluid.owner);
    physics_fluids_.clear();
    physics_motors_.clear();
    physics_constraints_.clear();
    physics_simulation_.reset();
    physics_definitions_.reset(); physics_definition_warning_.clear();
  }
  physics_masses_.clear();
  physics_meshes_.clear();
  for (const auto& pose : physics_poses) physics_masses_[pose.owner] = pose.mass;
  apply_physics_poses(*animation_document_, document, physics_poses, changed);
  physics_clone_poses_.clear();
  physics_clone_fractures_.clear();
  for(const auto& [id,path]:physics_deformed_paths_)if(document.contains_node(Uuid{id}))changed.push_back(Uuid{id});
  physics_deformed_paths_.clear();
  PhysicsPoseLookup poses;poses.reserve(physics_poses.size());
  for(const auto& pose:physics_poses)poses.emplace(pose.owner.text(),&pose);
  if(physics_definitions_)for(const auto& definition:*physics_definitions_) {
    const auto* board=document.find_artboard(definition.world.artboard);if(!board)continue;
    const auto boardMatrix=affine_from(board->transform);const auto invBoard=inverse(boardMatrix);if(!invBoard)continue;
    for(const auto& r:definition.ropes) {
      const auto matrix=document.world_matrix(r.owner);if(!matrix||!inverse(*matrix))continue;
      auto path=reconstruct_rope(r,physics_poses,compose(*inverse(*matrix),boardMatrix));
      if(!path.elements.empty())physics_deformed_paths_[r.geometry_key()]=std::make_shared<const CanonicalPath>(std::move(path));
      if(std::ranges::find(changed,r.owner)==changed.end())changed.push_back(r.owner);
    }
    for(const auto& soft:definition.soft_bodies) {
      double mass{};bool complete=true;
      for(const auto& node:soft.bodies) {
        const auto found=poses.find(node.text());if(found==poses.end()){complete=false;break;}mass+=found->second->mass;
      }
      if(complete)physics_masses_[soft.cloner?*soft.cloner:soft.owner]+=mass;
      if(complete) {
        PhysicsMeshPreview preview;preview.owner=soft.cloner.value_or(soft.owner);
        preview.edges=soft.mesh.edges;preview.triangles=soft.mesh.triangles.size();preview.vertices.reserve(soft.bodies.size());
        for(const auto& node:soft.bodies) {
          const auto& matrix=poses.at(node.text())->artboard_matrix;
          preview.vertices.push_back(transform_point(boardMatrix,{matrix.tx,matrix.ty}));
        }
        physics_meshes_.push_back(std::move(preview));
      }
      if(soft.cloner) {
        // Clearing a generated deformation at the start frame also changes
        // geometry; invalidate its real owner before skipping pose application.
        if(std::ranges::find(changed,*soft.cloner)==changed.end())changed.push_back(*soft.cloner);
        if(!complete||frame<=definition.world.start_frame)continue;
        physics_clone_poses_[soft.owner.text()]=compose(boardMatrix,soft.initial);
        for(std::size_t i=0;i<soft.parts.size();++i)if(const auto to_local=inverse(soft.parts[i].local_to_artboard)) {
          auto path=reconstruct_soft_body(soft,poses,*to_local,i);
          if(!path.elements.empty())physics_deformed_paths_[soft.owner.text()+"/part/"+std::to_string(i)]=
              std::make_shared<const CanonicalPath>(std::move(path));
        }
        continue;
      }
      const auto matrix=document.world_matrix(soft.owner);if(!matrix||!inverse(*matrix)||frame<=definition.world.start_frame)continue;
      auto path=reconstruct_soft_body(soft,poses,compose(*inverse(*matrix),boardMatrix));
      if(!path.elements.empty())physics_deformed_paths_[soft.owner.text()]=std::make_shared<const CanonicalPath>(std::move(path));
      if(std::ranges::find(changed,soft.owner)==changed.end())changed.push_back(soft.owner);
    }
    for(const auto& body:definition.bodies)if((body.cloner||body.rope)&&!body.soft_body) {
      const auto pose=poses.find(body.intent.owner.text());
      if(pose==poses.end())continue;
      physics_clone_poses_[body.intent.owner.text()]=compose(boardMatrix,pose->second->artboard_matrix);
      if(body.cloner&&std::ranges::find(changed,*body.cloner)==changed.end())changed.push_back(*body.cloner);
    }
  }
  apply_physics_fractures(document,physics_fractures,changed);
#else
  if (!document.physics.rigid_bodies().empty() || !document.physics.ropes().empty() || !document.physics.fluids().empty() || has_particle_systems) physics_warning = "This build has physics disabled";
#endif
