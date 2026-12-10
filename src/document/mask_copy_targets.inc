// Resolve targets in other copied Styles and owner-local appearance entries
// only after the complete appearance map exists.
if (!link_definitions) {
  for (const auto& [original_id, copied_id] : definitions) {
    const auto* original = source_document.appearance.find_style_definition(Uuid{original_id});
    const auto* copied = appearance.find_style_definition(copied_id);
    if (!original || !copied) continue;
    for (std::size_t i = 0; i < original->entries.size(); ++i)
      component_ids.emplace(original->entries[i].id.text(), copied->entries[i].id);
    for (std::size_t i = 0; i < original->effects.size(); ++i)
      component_ids.emplace(original->effects[i].id.text(), copied->effects[i].id);
  }
  for (const auto& [original_id, copied_id] : definitions) {
    (void)original_id;
    auto* copied = mutable_find<StyleDefinitionIntent>(copied_id);
    if (!copied) continue;
    for (auto& effect : copied->effects) if (effect.mask_target)
      if (const auto found = component_ids.find(effect.mask_target->text()); found != component_ids.end()) effect.mask_target = found->second;
  }
}
