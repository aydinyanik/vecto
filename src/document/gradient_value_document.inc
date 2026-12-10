// A normal whole-value gradient edit (also used by control default submission).
// No reset-specific command or serialized reset state.
bool AppearanceFamily::set_gradient_value(const std::vector<AppearanceEntrySelection>& selections,
                                         const std::vector<GradientStop>& value, bool path) {
  if (selections.empty() || value.size() < 2 || value.size() > 256) return false;
  struct Change { AppearanceEntry* target; AppearanceEntry value; };
  std::vector<Change> changes;
  std::vector<Uuid> owners;
  std::unordered_set<AppearanceEntry*> seen;
  for (const auto& selection : selections) {
    auto* entries = mutable_appearance_entries(selection.target);
    if (!entries) return false;
    const auto found = std::ranges::find(*entries, selection.entry, &AppearanceEntry::id);
    if (found == entries->end()) return false;
    auto* target = &*found;
    if (!seen.insert(target).second) continue;
    const auto affected = selection.target.kind != AppearanceOwnerKind::style_definition
        ? std::vector<Uuid>{selection.target.id} : style_owners(selection.target.id);
    for (const auto& owner : affected) {
      if (doc().effective_lock(owner, LockScope::full_branch)) return false;
      append_unique(owners, owner);
    }
    if (path ? (!target->path_length_material ||
                target->path_length_material->kind == PathLengthMaterialKind::unknown)
             : (target->kind != AppearanceEntryKind::fill ||
                target->material.type == FillMaterialType::solid ||
                target->material.type == FillMaterialType::unknown)) return false;
    auto next = *target;
    auto& stops = path ? next.path_length_material->stops : next.material.stops;
    const auto old = stops;
    stops = value;
    for (std::size_t i = 0; i < stops.size(); ++i) {
      if (i == 0 && !old.empty()) stops[i].id = old.front().id;
      else if (i + 1 == stops.size() && old.size() > 1) stops[i].id = old.back().id;
      else if (i + 1 < old.size()) stops[i].id = old[i].id;
      else stops[i].id = make_uuid_v7();
    }
    // Do not silently discard animation when a smaller value removes stops.
    for (const auto& stop : old) {
      if (std::ranges::find(stops, stop.id, &GradientStop::id) != stops.end()) continue;
      for (const auto field : {"color", "offset", "interpolation", "midpoint"})
        if (doc().find_base_animation_track(selection.target.id,
              gradient_stop_animation_property(selection.entry, stop.id, field, path))) return false;
    }
    if (path) next.path_length_material->sampling.reset();
    else next.material.sampling.reset();
    if (next != *target) changes.push_back({target, std::move(next)});
  }
  if (changes.empty()) return true;
  for (auto& change : changes) std::swap(*change.target, change.value);
  if (!doc().finite()) {
    for (auto& change : changes) std::swap(*change.target, change.value);
    return false;
  }
  doc().mark_paint_changed(std::move(owners));
  return true;
}

bool AppearanceFamily::set_gradient_sample_cleanup(
    const AppearanceEntrySelection& selection, std::size_t color_count, bool path) {
  auto* entries = mutable_appearance_entries(selection.target);
  if (!entries) return false;
  const auto found = std::ranges::find(*entries, selection.entry, &AppearanceEntry::id);
  if (found == entries->end()) return false;
  auto& entry = *found;
  const auto owners = selection.target.kind != AppearanceOwnerKind::style_definition
      ? std::vector<Uuid>{selection.target.id} : style_owners(selection.target.id);
  for (const auto& owner : owners)
    if (doc().effective_lock(owner, LockScope::full_branch)) return false;
  if (path ? (entry.kind != AppearanceEntryKind::stroke || !entry.path_length_material ||
              entry.path_length_material->kind == PathLengthMaterialKind::unknown)
           : (entry.kind != AppearanceEntryKind::fill ||
              entry.material.type == FillMaterialType::solid ||
              entry.material.type == FillMaterialType::unknown)) return false;
  auto& sampling = path ? entry.path_length_material->sampling : entry.material.sampling;
  auto& stops = path ? entry.path_length_material->stops : entry.material.stops;
  if (!sampling || color_count < 2U ||
      color_count > std::min<std::size_t>(256U, sampling->raw_stops.size())) return false;
  if (sampling->color_count == color_count) return true;
  const auto reduced = reduce_gradient_samples(sampling->raw_stops, color_count);
  std::vector<GradientStop> next;
  std::vector<bool> reused(stops.size());
  for (const auto& sample : reduced) {
    Uuid id;
    for (std::size_t index = 0; index < stops.size(); ++index) {
      if (!reused[index] && stops[index].offset == sample.offset &&
          stops[index].color == sample.color) {
        id = stops[index].id; reused[index] = true; break;
      }
    }
    if (id.text().empty()) id = make_uuid_v7();
    next.push_back({std::move(id), sample.offset, sample.color});
  }
  for (std::size_t index = 0; index < stops.size(); ++index) {
    if (reused[index]) continue;
    const auto prefix = gradient_stop_animation_property(selection.entry, stops[index].id, "", path);
    if (std::ranges::any_of(doc().base_animation_tracks(), [&](const auto& track) {
          return track.owner == selection.target.id && track.property.starts_with(prefix);
        })) return false;
  }
  stops = std::move(next);
  sampling->color_count = static_cast<std::uint16_t>(color_count);
  doc().mark_paint_changed(owners);
  return true;
}
