bool descendant_or_self(const Document& document, Uuid node,
                        const Uuid& root) {
  while (true) {
    if (node == root) return true;
    const auto parent = document.parent_of(node);
    if (!parent) return false;
    node = *parent;
  }
}

std::vector<const PointSourceIntent*> connect_point_cloud_sources(
    const Document& document, const GenerateModifierIntent& generate) {
  std::vector<const PointSourceIntent*> sources;
  if (generate.kind != GenerateModifierKind::connect_nearest && !is_growth_kind(generate.kind)) return sources;
  if (generate.children.empty()) return sources;
  std::vector<const PointSourceIntent*> available;
  for (const auto& cloud : document.point_clouds()) available.push_back(&cloud);
  for (const auto& generator : document.point_generators()) available.push_back(&generator);
  for (const auto* source : available) {
    const auto& cloud = *source;
    if (!cloud.enabled || !document.effective_visibility(cloud.id)) continue;
    bool contributes = descendant_or_self(document, cloud.id, generate.id) &&
        cloud.id != generate.id;
    // A nested generator owns its own inputs; do not consume its raw clouds twice.
    if (contributes && is_growth_kind(generate.kind)) {
      auto parent = document.parent_of(cloud.id);
      while (parent && *parent != generate.id) {
        if (const auto* nested = document.find_generate_modifier(*parent); nested && nested->enabled) {
          contributes = false; break;
        }
        parent = document.parent_of(*parent);
      }
    }
    if (contributes) sources.push_back(&cloud);
  }
  return sources;
}

geometry::ConnectNearestPointEffect connect_nearest_point_effect(
    const EvalContext& eval, const Document& document, const GenerateModifierIntent& generator,
    AffineTransform generator_inverse,
    std::optional<std::string>& warning, const AppearanceProbeResolver& probe, double time_seconds, const SoundAudioResolver& audio) {
  if (generator.cloner_effectors.empty()) return {};
  return [&eval, &document, &generator, generator_inverse, &warning, probe, time_seconds, audio](
             std::vector<Point>& points) {
    std::vector<AffineTransform> placements(points.size());
    std::vector<std::uint32_t> random_indices(points.size());
    for (std::size_t index = 0; index < points.size(); ++index) {
      placements[index].tx = points[index].x;
      placements[index].ty = points[index].y;
      random_indices[index] = static_cast<std::uint32_t>(index);
    }
    const auto effected = evaluate_generator_effectors(eval,
        document,
        {generator.cloner_effectors, generator.cloner_components,
         generator.cloner_source_seed, {}},
        generator_inverse, placements, random_indices, 1, probe, time_seconds, audio);
    if (effected.warning) {
      warning = *effected.warning;
      if (!effected.complete) return false;
    }
    points.clear();
    points.reserve(effected.occurrences.size());
    for (const auto& occurrence : effected.occurrences)
      points.push_back({occurrence.transform.tx, occurrence.transform.ty});
    return true;
  };
}
