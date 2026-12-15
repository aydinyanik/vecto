  const auto erase_field_sources = [&](auto& layers) {
    std::erase_if(layers, [&](const auto& layer) {
      return layer.kind == FieldLayerKind::source && contains_id(erased, layer.field_id);
    });
  };
  for (auto& generate : generate_modifiers_) {
    std::erase_if(generate.cloner_effectors,
        [&](const auto& assignment) { return contains_id(erased, assignment.effector_id); });
    erase_field_sources(generate.field_assignments);
  }
  for(auto& tag:surface_materials_->tags)erase_field_sources(tag.fields);
  for (auto& bend : bends_) erase_field_sources(bend.field_assignments);
  for (auto& primitive : primitives_) erase_field_sources(primitive.field_assignments);
  for (auto& text : texts_) erase_field_sources(text.field_assignments);
  for (auto& image : images_) erase_field_sources(image.field_assignments);
  for (auto& group : groups_) erase_field_sources(group.layout_fields);
  for (auto& effector : effectors_) erase_field_sources(effector.fields);
  for (auto& field : fields_) {
    erase_field_sources(field.fields);
    if (field.point_reference && contains_id(erased, *field.point_reference)) field.point_reference.reset();
  }
  for (auto& force : physics_forces_) erase_field_sources(force.fields);
  for (auto& constraint : physics_constraints_) erase_field_sources(constraint.fields);
  // Gaussian Splat Field targets (gaussian-splats.md 8).
  for (auto& image : images_) if (image.splat) erase_field_sources(image.splat->fields);
  // Style FX and audio effects; graph lists name graph nodes, which graph sync cleans up.
  for (auto& definition : style_definitions_) {
    for (auto& effect : definition.effects) erase_field_sources(effect.fields);
    if (definition.audio_fx)
      for (auto& effect : definition.audio_fx->effects) erase_field_sources(effect.fields);
  }
  std::erase_if(mutable_animation_tracks(), [&](const auto& track) {
    return (track.property.starts_with("effector.assignment.") || track.property.starts_with("field.layer.") ||
        ((track.property.starts_with("effect.") || track.property.starts_with("surface_material_tag.") ||
          track.property.starts_with(kGraphNodeFieldPrefix)) && track.property.find(".field.layer.") != std::string::npos)) &&
        !animation_base_value(*this, track.owner, track.property);
  });
