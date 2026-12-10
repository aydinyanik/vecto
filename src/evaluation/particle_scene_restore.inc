  std::optional<Rect> dirty;
  const bool particle_scene = std::ranges::any_of(scene_.items.view(), [](const auto& item) {
    return item.particle_instance;
  }) || std::ranges::any_of(document.generate_modifiers(), [](const auto& system) {
    return system.kind == GenerateModifierKind::particle_system;
  });
  // The display list is shared until the rebuild writes it. Retain the projected
  // complete publication too, so a failed replacement never exposes flat cards.
  const auto previous_particle_scene = particle_scene ? std::optional{scene_} : std::nullopt;
  const auto previous_particle_indices = particle_scene ? std::optional{item_indices_} : std::nullopt;
  const auto previous_particle_artboards = particle_scene ? std::optional{artboard_indices_} : std::nullopt;
  const auto restore_particle_publication = [&] {
    if (!previous_particle_scene) return;
    scene_ = *previous_particle_scene;
    item_indices_ = *previous_particle_indices;
    artboard_indices_ = *previous_particle_artboards;
  };
  std::optional<Rect> particle_damage;
  const auto include_particle_damage = [&](const EvaluatedScene& scene) {
    for (const auto& item : scene.items.view()) if (item.particle_instance && item.paint_visible && !item.visual_bounds.empty())
      particle_damage = particle_damage ? united(*particle_damage,item.visual_bounds) : item.visual_bounds;
  };
  include_particle_damage(scene_);
  restore_spatial_sources(scene_);
