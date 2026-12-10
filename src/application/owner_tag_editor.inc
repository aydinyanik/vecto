// Included inside vecto::core by physics_editor.cpp.
ActionResult PhysicsCommands::delete_owner_tags(const Uuid& owner, bool physics) {
  if (editor_.session_.document.effective_lock(owner, LockScope::full_branch) ||
      editor_.session_.document.effective_lock(owner, LockScope::hierarchy) ||
      editor_.session_.document.effective_lock(owner, LockScope::transform))
    return {false, "Tag owner is locked"};
  auto candidate = editor_.session_.document;
  bool changed{};
  if (physics) {
    changed = candidate.physics.fluid(owner) ? candidate.physics.remove_fluid(owner) : candidate.physics.rope(owner) ? candidate.physics.remove_rope(owner)
                                     : candidate.physics.remove_rigid_body(owner);
  } else if (const auto* appearance = editor_.session_.document.appearance.appearance_of(owner)) {
    for (const auto& id : appearance->style_tags) {
      if (!candidate.appearance.delete_style_tag(id)) return {false, "Cannot remove Style tag"};
      changed = true;
    }
  }
  if (!changed) return {false, "No tag to delete"};
  return editor_.structural_action("Delete Tag", [&] {
    editor_.session_.document = std::move(candidate); editor_.session_.selected_effect.reset(); return true;
  });
}

ActionResult PhysicsCommands::transfer_owner_tags(const Uuid& source, const Uuid& target,
                                                 bool physics, bool copy, bool linked) {
  if (source == target) return {false, "Choose another tag owner"};
  const auto locked = [&](const Uuid& id) {
    return editor_.session_.document.effective_lock(id, LockScope::full_branch) ||
        editor_.session_.document.effective_lock(id, LockScope::hierarchy) ||
        editor_.session_.document.effective_lock(id, LockScope::transform);
  };
  if (locked(target) || ((!copy || linked) && locked(source)))
    return {false, "Tag owner is locked"};
  auto candidate = editor_.session_.document;
  if (!physics) {
    const auto* appearance = editor_.session_.document.appearance.appearance_of(source);
    if (!appearance || appearance->style_tags.empty() || !editor_.session_.document.appearance.appearance_of(target))
      return {false, "Style tags require a drawable target"};
    for (const auto& id : appearance->style_tags) {
      const auto index = candidate.appearance.appearance_of(target)->style_tags.size();
      const bool ok = linked ? !candidate.appearance.link_style_tag(id, target, index).text().empty()
          : copy ? !candidate.appearance.copy_style_tag(id, target, index).text().empty()
                 : candidate.appearance.move_style_tag(id, target, index);
      if (!ok) return {false, "Style transfer rejected; nothing changed"};
    }
  } else {
    if (candidate.physics.rigid_body(target) || candidate.physics.rope(target) || candidate.physics.fluid(target))
      return {false, "Target already has a Physics tag"};
    if (const auto* original = editor_.session_.document.physics.rigid_body(source)) {
      const auto reason = original->collision_shape==CollisionShapeMode::soft_body?
          soft_body_eligibility(candidate,target):physics_eligibility(candidate, target);
      if (!reason.empty()) return {false, reason};
      auto value = *original;
      if (linked) {
        value.settings_link = value.settings_link.value_or(make_uuid_v7());
        if (!candidate.physics.set_rigid_body(value)) return {false, "Cannot link source settings"};
      } else if (copy) value.settings_link.reset();
      value.owner = target;
      if (!candidate.physics.set_rigid_body(value)) return {false, "Cannot transfer body settings"};
      if (!copy && !linked && !candidate.physics.remove_rigid_body(source))
        return {false, "Cannot move source tag"};
    } else if (const auto* rope = editor_.session_.document.physics.rope(source)) {
      // Stable Curve anchor IDs cannot be silently rebound to unrelated geometry.
      if (!rope->pin_tags.empty() || !rope->pin_outputs.empty() || !rope->attachments.empty())
        return {false, "Rope has owner-local pins or attachments; remove assignments before transfer"};
      auto value = *rope; value.owner = target;
      const auto reason = rope_eligibility(candidate, value);
      if (!reason.empty()) return {false, reason};
      if (linked) {
        value.settings_link = value.settings_link.value_or(make_uuid_v7());
        auto from = *rope; from.settings_link = value.settings_link;
        if (!candidate.physics.set_rope(from)) return {false, "Cannot link source rope settings"};
      } else if (copy) value.settings_link.reset();
      if (!candidate.physics.set_rope(value)) return {false, "Cannot transfer rope settings"};
      if (!copy && !linked && !candidate.physics.remove_rope(source)) return {false, "Cannot move Rope"};
    } else if(const auto* fluid=editor_.session_.document.physics.fluid(source)) {
      if(linked)return {false,"Linked FLIP Fluid settings are not supported"};
      auto value=*fluid;value.owner=target;
      if(!copy&&!candidate.physics.remove_fluid(source))return {false,"Cannot move FLIP Fluid"};
      if(!candidate.physics.set_fluid(value))return {false,std::string(fluid_material_label(value.material))+
          " requires a point source, shape, particle system or Group in the source artboard"};
      for(const auto& track:editor_.session_.document.base_animation_tracks())if(track.owner==source&&track.property.starts_with("fluid."))
        if(!candidate.paste_animation_track(track,{target,track.property}))return {false,"Cannot transfer fluid animation"};
    } else return {false, "Source Physics tag disappeared"};
  }
  return editor_.structural_action(linked ? "Instance Tag" : copy ? "Copy Tag" : "Move Tag", [&] {
    editor_.session_.document = std::move(candidate); return true;
  });
}
