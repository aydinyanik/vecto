// Base and future/disabled keyed targets are owned dependencies. Deleting the
// referencing owner (or every user of its Style) releases its edges atomically.
for (const auto& instance : instances_) {
  if (!contains_id(erased, instance.id) && contains_id(erased, instance.source)) return false;
}
for (const auto& track : base_animation_tracks()) {
  bool survives = track.value_type == AnimationValueType::reference &&
      track.property == kInstanceSource && !contains_id(erased, track.owner);
  if (track.value_type == AnimationValueType::optional_reference &&
      (path_blur_reference_target(*this, track.owner, track.property) ||
       effect_source_reference_target(*this, track.owner, track.property))) {
    // A Style track survives with any user; an object graph FX track with its object.
    if (appearance.find_style_definition(track.owner)) {
      const auto users = appearance.style_owners(track.owner);
      survives = std::ranges::any_of(users, [&](const auto& owner) { return !contains_id(erased, owner); });
    } else survives = !contains_id(erased, track.owner);
  }
  if (track.value_type == AnimationValueType::optional_reference &&
      procedural_reference_target(*this, track.owner, track.property))
    survives = !contains_id(erased, track.owner);
  if (track.value_type == AnimationValueType::optional_reference &&
      sdf_reference_target(*this, track.owner, track.property)) {
    if (appearance.find_style_definition(track.owner)) {
      const auto users = appearance.style_owners(track.owner);
      survives = std::ranges::any_of(users, [&](const auto& owner) { return !contains_id(erased, owner); });
    } else survives = !contains_id(erased, track.owner);
  }
  if (!survives) continue;
  for (const auto& key : track.keys) {
    const auto* target = std::get_if<std::string>(&key.value);
    if (target && !target->empty() && contains_id(erased, Uuid{*target})) return false;
  }
}
