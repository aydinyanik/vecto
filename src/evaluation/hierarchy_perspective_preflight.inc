  std::unordered_set<Uuid> invalid_perspective_grids;
  std::unordered_set<Uuid> hidden_perspective_planes;
  std::vector<PerspectivePlaneMapping> perspective_planes;
  if (document_reset) perspective_face_cache_.clear();
  std::erase_if(perspective_face_cache_, [&](const auto& pair) { return !document.find_group(Uuid{pair.first}); });
  for (const auto& group : document.groups()) {
    if (!group.perspective || group.perspective->role != PerspectiveRole::plane ||
        !group.enabled || !document.effective_visibility(group.id)) continue;
    const auto grid = perspective_ancestor(document, group.id, PerspectiveRole::grid);
    if (grid && document.enabled_of(*grid).value_or(false)) {
      PerspectivePlaneStatus status;
      if (const auto mapping = perspective_plane_mapping(document, group.id, &status))
        perspective_planes.push_back(*mapping);
      else if (status == PerspectivePlaneStatus::hidden) hidden_perspective_planes.insert(group.id);
      else invalid_perspective_grids.insert(*grid);
    }
  }
  std::erase_if(perspective_last_valid_, [&](const auto& pair) {
    return !document.find_group(Uuid{pair.first});
  });
