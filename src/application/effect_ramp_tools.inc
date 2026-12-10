// Whole-ramp tools share the component edit path below. Only sampling topology
// and its retained raw input are structural; retained colors/offsets remain keyed.
bool prepare_effect_ramp_tools(const EffectEntry& base, const std::vector<GradientStop>& source,
    EffectProperties& edit, std::vector<GradientStop>& requested,
    std::vector<std::pair<Uuid, Uuid>>& doubled) {
  if (edit.ramp_arrangement) {
    std::ranges::sort(requested, [](const auto& a, const auto& b) {
      return a.offset == b.offset ? a.id.text() < b.id.text() : a.offset < b.offset;
    });
    switch (*edit.ramp_arrangement) {
      case GradientStopArrangement::even:
        for (std::size_t i = 0; i < requested.size(); ++i)
          requested[i].offset = double(i) / double(requested.size() - 1);
        break;
      case GradientStopArrangement::reverse:
        reverse_gradient_stops(requested);
        break;
      case GradientStopArrangement::double_cycle: {
        if (requested.size() > 128) return false;
        const auto cycle = requested;
        for (auto& stop : requested) stop.offset *= .5;
        for (auto stop : cycle) {
          const auto id = make_uuid_v7(); doubled.emplace_back(stop.id, id);
          stop.id = id; stop.offset = .5 + .5 * stop.offset; requested.push_back(stop);
        }
        break;
      }
      default: return false;
    }
    edit.ramp_arrangement.reset();
  }
  if (edit.ramp_sample_count) {
    if (!base.ramp_sampling || edit.ramp_sampling) return false;
    edit.ramp_sampling = base.ramp_sampling;
    edit.ramp_sampling->color_count = *edit.ramp_sample_count;
    edit.ramp_sample_count.reset();
  }
  if (edit.ramp_sampling) {
    if (!valid_effect_ramp_sampling(*edit.ramp_sampling)) return false;
    const auto reduced = reduce_gradient_samples(edit.ramp_sampling->raw_stops, edit.ramp_sampling->color_count);
    requested.clear();
    std::vector<bool> used(source.size());
    // Preserve matching samples first, then reuse the remaining identities.
    for (const auto& sample : reduced) {
      auto match = source.size();
      for (std::size_t i = 0; i < source.size(); ++i)
        if (!used[i] && source[i].offset == sample.offset && source[i].color == sample.color) { match = i; break; }
      requested.push_back({match == source.size() ? Uuid{} : source[match].id, sample.offset, sample.color});
      if (match != source.size()) used[match] = true;
    }
    for (auto& stop : requested) if (stop.id.empty()) {
      const auto unused = std::ranges::find(used, false);
      if (unused == used.end()) stop.id = make_uuid_v7();
      else { stop.id = source[std::size_t(unused - used.begin())].id; *unused = true; }
    }
  }
  return true;
}

bool copy_doubled_effect_tracks(Document& candidate, const Document& base, const EffectSelection& selection,
    const std::vector<std::pair<Uuid, Uuid>>& doubled) {
  for (const auto& [source, target] : doubled) for (const auto& track : base.base_animation_tracks()) {
    const auto prefix = effect_animation_property(selection.effect, noise_texture_stop_field(source, {}));
    if (track.owner != selection.definition || !track.property.starts_with(prefix)) continue;
    const auto field = track.property.substr(prefix.size());
    auto copy = track;
    if (field == "offset") for (auto& key : copy.keys) {
      key.value = .5 + .5 * std::get<double>(key.value);
      key.tangents.incoming *= .5; key.tangents.outgoing *= .5;
      if (key.tangents.incoming_control) key.tangents.incoming_control->y *= .5;
      if (key.tangents.outgoing_control) key.tangents.outgoing_control->y *= .5;
    }
    if (!candidate.paste_animation_track(copy, {selection.definition,
        effect_animation_property(selection.effect, noise_texture_stop_field(target, field))})) return false;
  }
  return true;
}
