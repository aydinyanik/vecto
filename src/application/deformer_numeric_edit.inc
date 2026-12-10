// Reuse the atomic numeric/key publication path, preserving sampled companions.
template<class Intent, class Visitor>
bool visit_deformer_numeric_parameter(Intent& intent, std::string_view property, Visitor&& visit) {
  if (property == kCurlAmount)
    return intent.kind == DeformerKind::curl && visit(intent.curl_amount, -1.0, 1.0);
  if (property == kStrokeWidthScale)
    return intent.kind == DeformerKind::stroke_width && visit(intent.stroke_width_scale, 0.0, 1000.0);
  if (property.starts_with(kJuliaPrefix)) return visit_julia_parameter(intent, property, visit);
  if (property.starts_with(kGridSnapPrefix)) return visit_grid_snap_parameter(intent, property, visit);
  if (property.starts_with(kInflatePrefix)) return visit_inflate_parameter(intent, property, visit);
  if (property.starts_with(kAngleSnapPrefix)) return visit_angle_snap_parameter(intent, property, visit);
  if (property.starts_with(kSpirographPrefix)) return visit_spirograph_parameter(intent, property, visit);
  if (property.starts_with(kWavePrefix)) return visit_wave_parameter(intent, property, visit);
  return property.starts_with(kMobiusPrefix)
      ? visit_mobius_parameter(intent, property, visit)
      : visit_radial_parameter(intent, property, visit);
}

bool stage_deformer_numeric_edit(Document& candidate, const SessionCommands& session, const Uuid& owner,
    const PropertyEdit& edit, bool auto_key, std::vector<NodeNoiseEdit>& pending) {
  const auto* base = candidate.find_bend(owner);
  // Only relative edits map the displayed value. Reading it waits for a busy evaluation, which
  // would stall streamed input; an absolute value validates the same against the authored kind.
  const auto* shown = edit.mode == PropertyEditMode::absolute ? base : session.evaluated_document().find_bend(owner);
  const auto* number = std::get_if<double>(&edit.value);
  if (!base || !shown || !number || !animation_component_editable(candidate, {owner, edit.id})) return false;
  double next{};
  if (!visit_deformer_numeric_parameter(*shown, edit.id, [&](const double& value, double low, double high) {
    double current = value;
    for (const auto& prior : pending)
      if (prior.sample.owner == owner && prior.sample.property == edit.id)
        current = std::get<double>(prior.sample.value);
    next = edited_number(current, *number, edit.mode);
    return is_finite(next) && next >= low && next <= high;
  })) return false;
  const auto* track = candidate.find_container_animation_track(owner, edit.id);
  const bool keyed = track ? track->enabled : auto_key;
  if (!keyed) {
    auto replacement = *base;
    visit_deformer_numeric_parameter(replacement, edit.id, [&](double& value, double, double) { value = next; return true; });
    if (replacement != *base && !candidate.replace_bend(owner, std::move(replacement))) return false;
  }
  pending.push_back({{{}, owner, edit.id, next}, keyed});
  return true;
}
