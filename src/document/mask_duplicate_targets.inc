if (effect_container(copy.type)) {
  auto& entries = resolve_definition(doc(), target)->effects;
  const auto& originals = resolve_definition(reading, source)->effects;
  std::vector<Uuid> original_ids, clone_ids;
  for (const auto& effect : originals)
    if (effect_descends_from(originals, effect.id, effect_id)) original_ids.push_back(effect.id);
  for (const auto& effect : entries)
    if (effect_descends_from(entries, effect.id, copy.id)) clone_ids.push_back(effect.id);
  if (original_ids.size() == clone_ids.size()) {
    for (std::size_t i = 0; i < original_ids.size(); ++i) copied_ids.emplace(original_ids[i].text(), clone_ids[i]);
    for (auto& effect : entries) if (effect.mask_target &&
        (effect.id == copy.id || std::ranges::find(clone_ids, effect.id) != clone_ids.end()))
      if (const auto copied_target = copied_ids.find(effect.mask_target->text()); copied_target != copied_ids.end()) effect.mask_target = copied_target->second;
  }
}
