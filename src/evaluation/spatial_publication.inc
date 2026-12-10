  if (const auto warning = project_spatial_scene(document, scene_)) {
    if (previous_particle_scene) {
      restore_particle_publication();
      return {&scene_, std::nullopt, EvaluationWarning{std::nullopt,*warning,true},update};
    }
    nonfatal_warning = EvaluationWarning{std::nullopt, *warning, false};
  }
  if (previous_particle_scene && particle_scene_retained_bytes(scene_) > kParticleRenderBudget) {
    restore_particle_publication();
    return {&scene_, std::nullopt, EvaluationWarning{std::nullopt,
        "Particle populations exceeded the aggregate 1 GiB render-instance budget; showing the last complete frame",true},update};
  }
  include_particle_damage(scene_);
  if (particle_damage) dirty = dirty ? united(*dirty,*particle_damage) : particle_damage;
  scene_.paint_identity = std::make_shared<const std::uint8_t>(0);
