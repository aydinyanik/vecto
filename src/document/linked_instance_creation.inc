std::vector<Uuid> HierarchyFamily::create_linked_instances(
    const std::vector<Uuid>& ids, const HierarchyTarget& target,
    std::string* error) {
  if (error) error->clear();
  const auto roots = doc().hierarchy_roots(ids);
  const auto* target_board = doc().find_artboard(target.artboard);
  if (roots.empty() || !target_board || !doc().mutable_children(target) ||
      target.index > doc().mutable_children(target)->size()) return {};
  if (target_board->locks.contains(LockScope::hierarchy) ||
      (target.parent && doc().effective_lock(*target.parent, LockScope::hierarchy, true))) return {};
  AffineTransform parent_world = affine_from(target_board->transform);
  if (target.parent) {
    const auto value = doc().world_matrix(*target.parent);
    if (!value || doc().find_instance(*target.parent)) return {};
    parent_world = *value;
  }
  const auto parent_inverse = inverse(parent_world);
  if (!parent_inverse) return {};
  Document candidate = doc();
  std::vector<Uuid> created;
  for (std::size_t index = 0; index < roots.size(); ++index) {
    const auto world = doc().world_matrix(roots[index]);
    const auto* source_transform = doc().transform_of(roots[index]);
    const auto local = world && source_transform
        ? decompose(compose(*parent_inverse, *world), source_transform->origin) : std::nullopt;
    if (!local) return {};
    InstanceIntent instance;
    instance.id = make_uuid_v7(); instance.source = roots[index]; instance.transform = *local;
    instance.name = std::string(doc().name_of(roots[index])) + " Instance";
    candidate.append(candidate.instances_, instance);
    if (!candidate.attach(instance.id,
            {target.artboard, target.parent, target.index + index})) return {};
    created.push_back(instance.id);
  }
  if (!candidate.finite()) return {};
  doc() = std::move(candidate);
  doc().mark_changed(created, true);
  return created;
}
