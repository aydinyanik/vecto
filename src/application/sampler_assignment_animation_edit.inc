bool stage_sampler_assignment_animation(Document& candidate, const Document& source,
    const Document& displayed, const Uuid& owner, bool auto_key, std::int32_t frame,
    AnimationInterpolation interpolation) {
  auto* values = mutable_sampler_assignments(candidate, owner);
  if (!values) return false;
  for (const auto& track : source.container_animation_tracks())
    if (track.owner == owner && track.property.starts_with("effector.assignment.") &&
        !sampler_strength_assignment(candidate, owner, track.property)) return false;
  for (auto& assignment : *values) {
    const auto property = sampler_strength_property(assignment.effector_id);
    const auto* base = sampler_strength_assignment(source, owner, property);
    const auto* shown = sampler_strength_assignment(displayed, owner, property);
    if (!base || !shown) continue;
    auto& strength = assignment.strength;
    const double requested = strength;
    if (requested == shown->strength) { strength = base->strength; continue; }
    if (!animation_component_editable(candidate, {owner, property})) return false;
    const auto* track = candidate.find_container_animation_track(owner, property);
    if (track ? track->enabled : auto_key) {
      strength = base->strength;
      if (!candidate.upsert_animation_key(owner, property, frame, requested, interpolation)) return false;
    }
  }
  return candidate.finite();
}
