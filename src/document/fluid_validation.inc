  for(const auto& fluid:fluids_) {
    const auto* board=owning_artboard(fluid.owner);
    if(!valid_fluid_intent(fluid)||!is_uuid_v7(fluid.id.text())||
        !identities.insert(fluid.id).second||!board||!physics.physics_world(board->id)||
        !physics.fluid_owner_kind(fluid.owner)||
        !physics_owners.insert(fluid.owner).second)return false;
    if(fluid.source&&(!point_source(*fluid.source)||*fluid.source==fluid.owner||
        owning_artboard(*fluid.source)!=board))return false;
  }
