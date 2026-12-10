bool stage_transform_prefix_edit(Document& candidate, const SessionCommands& session, const Uuid& owner,
    const PropertyEdit& edit, bool auto_key, std::vector<NodeNoiseEdit>& pending) {
  auto* t = candidate.mutable_transform(owner);
  auto* p = t ? transform_prefix_target(*t, edit.id) : nullptr;
  const auto* value = std::get_if<double>(&edit.value);
  if (!p || !value || !animation_component_editable(candidate, {owner, edit.id})) return false;
  const auto channel = std::string_view(edit.id).substr(kTransformPrefix.size() + 37);
  // Only relative edits map the displayed value; reading it waits for a busy evaluation.
  const auto* shown = edit.mode == PropertyEditMode::absolute ? nullptr
      : session.evaluated_document().transform_of(owner);
  const auto* sampled = shown ? transform_prefix_target(*shown, edit.id) : nullptr;
  double current = *transform_prefix_channel(sampled ? *sampled : *p, channel);
  for (const auto& prior : pending)
    if (prior.sample.owner == owner && prior.sample.property == edit.id) current = std::get<double>(prior.sample.value);
  const double next = edited_number(current, *value, edit.mode);
  if (!is_finite(next)) return false;
  const auto* track = candidate.find_container_animation_track(owner, edit.id);
  const bool keyed = track ? track->enabled : auto_key;
  if (!keyed) {
    if (!retain_transform_prefix_affine(*p)) return false;
    *transform_prefix_channel(*p, channel) = next;
  }
  pending.push_back({{{}, owner, edit.id, next}, keyed});
  return true;
}
