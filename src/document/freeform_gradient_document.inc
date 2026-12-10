bool AppearanceFamily::set_freeform_gradient_points(const AppearanceEntrySelection& selection,
    const std::vector<FreeformGradientPoint>& points) {
  const auto fills = locate_fills(doc(), {selection});
  if (fills.size() != 1U || points.size() < 4U || points.size() > 16U) return false;
  auto candidate = fills.front().entry->material;
  candidate.freeform_points = points;
  if (!valid_fill_material(candidate)) return false;
  if (candidate == fills.front().entry->material) return true;
  fills.front().entry->material = std::move(candidate);
  std::vector<Uuid> owners;
  changed_owners(doc(), fills, owners);
  doc().mark_paint_changed(std::move(owners));
  return true;
}

Uuid AppearanceFamily::clone_freeform_gradient_point(const AppearanceEntrySelection& selection, const Uuid& id) {
  const auto fills = locate_fills(doc(), {selection});
  if (fills.size() != 1U) return {};
  auto points = fills.front().entry->material.freeform_points;
  const auto source = std::ranges::find(points, id, &FreeformGradientPoint::id);
  if (source == points.end() || points.size() == 16U) return {};
  auto copy = *source;
  copy.id = make_uuid_v7();
  points.push_back(copy);
  if (!set_freeform_gradient_points(selection, points)) return {};
  doc().clone_appearance_animation(selection.target.id, selection.target.id, {{id.text(), copy.id}});
  return copy.id;
}
