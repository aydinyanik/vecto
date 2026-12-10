ActionResult PhysicsCommands::prepare_physics_constraint(ConstraintKind constraint, CreationMode mode,
                                                        PhysicsConstraintIntent& hinge_intent) const {
    const auto failure = [](std::string message) -> ActionResult { return {false, std::move(message)}; };
    if (!editor_.session_.document_open) return failure("cannot create in a closed document");
    if (editor_.session_.transaction) return failure("cannot create while an edit transaction is active");
    if (constraint_name(constraint).empty()) return failure("Unknown constraint kind");
    hinge_intent = {};
    hinge_intent.settings.kind=constraint;
    hinge_intent.name=std::string(constraint_name(constraint));
    hinge_intent.version=4;
    const auto* cloner=editor_.session_.selection.ordered.size()==1?editor_.session_.document.find_generate_modifier(editor_.session_.selection.ordered.front()):nullptr;
    if(cloner&&cloner->kind==GenerateModifierKind::cloner) {
      if(editor_.session_.document.effective_lock(cloner->id,LockScope::hierarchy))return failure("Cloner is locked");
      const auto error=physics_eligibility(editor_.session_.document,cloner->id);if(!error.empty())return failure(error);
      if(const auto* body=editor_.session_.document.physics.rigid_body(cloner->id);body&&(!body->enabled||body->mode!=RigidBodyMode::dynamic))
        return failure("Clone connections require live Dynamic bodies");
      for(const auto& rule:editor_.session_.document.physics.physics_constraints())if(rule.cloner==cloner->id)
        return failure("This Cloner already has a connection rule; select that constraint to edit it");
      hinge_intent.cloner=cloner->id;hinge_intent.name="Clone "+hinge_intent.name;
      if(constraint==ConstraintKind::suspension)hinge_intent.settings.axis={0,1};
    } else {
    if(constraint==ConstraintKind::target_spring&&editor_.session_.selection.ordered.size()!=1)return failure("Select one Dynamic body for a Target Spring");
    if(constraint==ConstraintKind::suspension)hinge_intent.settings.axis={0,1};
    if(editor_.session_.selection.ordered.empty() || editor_.session_.selection.ordered.size()>2)
      return failure("Select one rigid body for World, or exactly two bodies in endpoint order");
    if(editor_.session_.selection.ordered.size()==2&&(mode==CreationMode::child||mode==CreationMode::sibling))
      return failure("A body pair creates one constraint: use normal or parent creation; child/sibling creation requires one body");
    const auto* board=editor_.session_.document.owning_artboard(editor_.session_.selection.ordered.front());
    for(const auto& id:editor_.session_.selection.ordered) {
      const auto* body=editor_.session_.document.physics.rigid_body(id);const auto* other=editor_.session_.document.owning_artboard(id);
      if(!board || !other || board->id!=other->id || !body || !body->enabled ||
          editor_.session_.document.effective_lock(id,LockScope::hierarchy) || !physics_eligibility(editor_.session_.document,id).empty())
        return failure("Constraints require unlocked live rigid bodies in one artboard");
    }
    hinge_intent.a.owner=editor_.session_.selection.ordered[0];
    if(editor_.session_.selection.ordered.size()==2) hinge_intent.b.owner=editor_.session_.selection.ordered[1];
    if(editor_.point_tags.selected_point_selection_tag() && editor_.point_tags.selected_point_selection_tag()->owner==hinge_intent.a.owner)
      hinge_intent.a.tag=editor_.point_tags.selected_point_selection_tag()->tag;
    const auto* world=editor_.session_.document.physics.physics_world(board->id);
    const auto source=sampled_document_at_frame(editor_.session_.document,world?world->start_frame:0,0,{});
    std::string reason;
    const auto pivot=resolve_attachment(source,board->id,hinge_intent.a,reason);
    if(!pivot)return failure(reason);
    if(constraint==ConstraintKind::target_spring)hinge_intent.target.position=*pivot;
    if(!hinge_intent.b.owner) hinge_intent.b.offset=*pivot;
    if(constraint==ConstraintKind::spring||constraint==ConstraintKind::distance||constraint==ConstraintKind::tether) {
      const double units=world?world->units_per_meter:100;
      if(!hinge_intent.b.owner)hinge_intent.b.offset.y-=units;
      const auto other=resolve_attachment(source,board->id,hinge_intent.b,reason);
      if(!other)return failure(reason);
      const double length=std::hypot(other->x-pivot->x,other->y-pivot->y)/units;
      if(length<.01||length>1000)return failure("Distance endpoints must be separated by 0.01 to 1000 m");
      hinge_intent.settings.rest_length=length;hinge_intent.settings.maximum_length=length;
    }
    const auto* a=editor_.session_.document.physics.rigid_body(*hinge_intent.a.owner);
    const auto* b=hinge_intent.b.owner?editor_.session_.document.physics.rigid_body(*hinge_intent.b.owner):nullptr;
    if(a->mode!=RigidBodyMode::dynamic && (!b || b->mode!=RigidBodyMode::dynamic))
      return failure("A constraint requires at least one Dynamic body");
    for(const auto& c:editor_.session_.document.physics.physics_constraints()) if(c.enabled &&
        ((c.a.owner==hinge_intent.a.owner&&c.b.owner==hinge_intent.b.owner)||
         (c.b.owner==hinge_intent.a.owner&&c.a.owner==hinge_intent.b.owner)))
      return failure("These endpoints already have a constraint; edit the existing constraint");
    }
    return {true, {}};
}
