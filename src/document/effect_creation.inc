namespace {
// The index just below an effect's branch: its descendants and the masks bound to them.
// A bound mask is a sibling of its stage and may sit between the stage and its children.
std::size_t index_below_effect_branch(const std::vector<EffectEntry>& entries, std::size_t root) {
  std::unordered_set<std::string> branch{entries[root].id.text()};
  std::size_t last = root;
  for (std::size_t i = root + 1; i < entries.size(); ++i) {
    const auto& entry = entries[i];
    const bool child = entry.group && branch.contains(entry.group->text());
    const bool bound_mask = entry.type == EffectType::mask && entry.mask_target &&
        branch.contains(entry.mask_target->text());
    if (!child && !bound_mask) continue;
    branch.insert(entry.id.text());
    last = i;
  }
  return last + 1;
}
}  // namespace

Uuid EffectFamily::add_effect(const Uuid& target, EffectType type, std::size_t index) {
  return add_effect(target, type, index, {}, false);
}

Uuid EffectFamily::add_effect(const Uuid& target, EffectType type, std::size_t index,
                              const std::vector<EffectSelection>& selection, bool append_to_group) {
  if (type == EffectType::group && !selection.empty()) {
    auto candidate = doc();
    const auto* definition = resolve_definition(candidate, target);
    if (!definition) return add_effect_entry(target, type, index, append_to_group);
    const auto definition_id = definition->id;
    const auto& entries = definition->effects;
    std::vector<EffectSelection> roots;
    for (const auto& entry : entries) {
      if (std::ranges::find(selection, EffectSelection{definition_id, entry.id}) == selection.end()) continue;
      auto parent = entry.group;
      bool nested = false;
      for (std::size_t depth = 0; parent && depth < entries.size(); ++depth) {
        if (std::ranges::find(selection, EffectSelection{definition_id, *parent}) != selection.end()) {
          nested = true; break;
        }
        const auto ancestor = std::ranges::find(entries, *parent, &EffectEntry::id);
        parent = ancestor == entries.end() ? std::nullopt : ancestor->group;
      }
      if (!nested) roots.push_back({definition_id, entry.id});
    }
    if (roots.empty()) return add_effect_entry(target, type, index, append_to_group);
    const auto first = std::ranges::find(entries, roots.front().effect, &EffectEntry::id);
    const auto parent = first->group;
    // One selected FX Group gets a sibling below its branch; anything else is wrapped.
    const bool sibling = roots.size() == 1 && first->type == EffectType::group;
    const auto first_index = static_cast<std::size_t>(first - entries.begin());
    const auto position = sibling ? index_below_effect_branch(entries, first_index) : first_index;
    const bool already_placed = position == entries.size();
    const auto id = candidate.effects.add_effect_entry(target, type, append_index);
    if (id.empty() || (!already_placed && !candidate.effects.move_effect(target, id, position)) ||
        (parent && !candidate.effects.set_effect_properties({{definition_id, id}},
        {.group = std::optional<std::optional<Uuid>>{std::in_place, parent}})) ||
        (!sibling && !candidate.effects.set_effect_properties(roots, {.group = std::optional{id}})) ||
        !candidate.finite()) return {};
    doc() = std::move(candidate);
    return id;
  }
  if (type != EffectType::lens_blur) return add_effect_entry(target, type, index, append_to_group);
  auto candidate = doc();
  const auto id = candidate.effects.add_effect_entry(target, type, index, append_to_group);
  if (id.text().empty()) return {};
  Uuid definition;
  for (const auto& style : candidate.appearance.style_definitions())
    if (std::ranges::find(style.effects, id, &EffectEntry::id) != style.effects.end()) { definition = style.id; break; }
  const auto owners = candidate.appearance.style_owners(definition);
  const auto* board = owners.empty() ? &candidate.artboard() : candidate.owning_artboard(owners.front());
  if (!board) return {};
  const auto source = create_lens_blur_preset(candidate, board->id, 0);
  EffectProperties properties; properties.lens_source = source;
  if (source.text().empty() || !candidate.effects.set_effect_properties({{definition, id}}, properties)) return {};
  doc() = std::move(candidate);
  return id;
}

Uuid EffectFamily::add_effect_entry(const Uuid& target, EffectType type, std::size_t index, bool append_to_group) {
  // Merge, Repeat End, Switch and Combine Channels exist only as FX Graph nodes
  // (add_fx_graph_node); Rasterize, Object Image and Rasterize Attribute only as nodes of an
  // object's own graph (add_graph_fx_node). Document::finite rejects them in a stack.
  if (type == EffectType::unknown || fx_graph_only_effect(type) || object_graph_only_effect(type)) return {};
  if (auto* definition = resolve_definition(doc(), target)) {
    if (!owners_editable(doc(), definition->id) || std::ranges::any_of(doc().appearance.style_owners(definition->id),
        [&](const Uuid& owner) { return !object_capabilities(doc(), owner).image_effects; })) return {};
    auto* effects = &definition->effects;
    auto effect = default_effect(type);
    if (index != append_index && index > 0 && index <= effects->size()) {
      const auto& previous = (*effects)[index - 1];
      effect.group = effect_container(previous.type) ? std::optional{previous.id} : previous.group;
      if (type == EffectType::step && previous.type == EffectType::step) effect.group = previous.group;
      if (type == EffectType::mask) {
        effect.group = previous.group;
        if (previous.type == EffectType::mask) {
          effect.mask.target = previous.mask.target; effect.mask.placement = previous.mask.placement;
          effect.mask_target = previous.mask_target;
        } else {
          effect.mask.target = previous.type == EffectType::group || previous.type == EffectType::fx_graph
              ? MaskTarget::group : MaskTarget::effect;
          effect.mask_target = previous.id;
        }
      }
    }
    // Next to an FX Graph member: below the graph's branch, which only members (and the
    // Masks bound to them) belong to.
    if (effect.group) {
      const auto parent = std::ranges::find(*effects, *effect.group, &EffectEntry::id);
      if (parent != effects->end() && parent->type == EffectType::fx_graph && type != EffectType::mask) {
        effect.group = parent->group;
        while (index < effects->size() && (*effects)[index].group == parent->id) ++index;
      }
    }
    // An FX Baker stays at the root: below the selected entry's root-level item and its subtree.
    if (type == EffectType::fx_baker && effect.group) {
      auto root = effect.group;
      for (std::size_t depth = 0; depth < effects->size(); ++depth) {
        const auto parent = std::ranges::find(*effects, *root, &EffectEntry::id);
        if (parent == effects->end() || !parent->group) break;
        root = parent->group;
      }
      effect.group.reset();
      while (index < effects->size() && effect_descends_from(*effects, (*effects)[index].id, *root)) ++index;
    }
    // Preserve the chosen parent while appending after its complete subtree.
    if (append_to_group && type != EffectType::mask && effect.group && index > 0 && index <= effects->size()) {
      for (std::size_t i = index; i < effects->size(); ++i) {
        auto parent = (*effects)[i].group;
        for (std::size_t depth = 0; parent && depth < effects->size(); ++depth) {
          if (parent == effect.group) { index = i + 1; break; }
          const auto ancestor = std::ranges::find(*effects, *parent, &EffectEntry::id);
          parent = ancestor == effects->end() ? std::nullopt : ancestor->group;
        }
      }
    }
    if (!mask_processing_effect(type) && effect_inside_mask(*effects, effect.group)) return {};
    // A Mask object's FX process its coverage.
    if (!mask_processing_effect(type) && std::ranges::any_of(doc().appearance.style_owners(definition->id),
        [&](const Uuid& owner) { return doc().masks.find(owner) != nullptr; })) return {};
    const auto id = effect.id;
    effects->insert(effects->begin() + static_cast<std::ptrdiff_t>(insertion_index(index, effects->size())), std::move(effect));
    doc().mark_changed(doc().appearance.style_owners(definition->id), false);
    return id;
  }
  // Renderable owners and compositing containers can acquire an FX-only appearance lazily.
  const auto* appearance = doc().appearance.appearance_of(target);
  if (!object_capabilities(doc(), target).image_effects || (doc().masks.find(target) && !mask_processing_effect(type)) ||
      doc().effective_lock(target, LockScope::hierarchy)) return {};
  Document candidate = doc();
  if (!appearance) candidate.append(candidate.appearances_, {target, {}, {}});
  auto* candidate_appearance = candidate.appearance.mutable_appearance_of(target);
  if (!candidate_appearance) return {};
  StyleDefinitionIntent definition; definition.id = make_uuid_v7();
  EffectEntry effect = default_effect(type); const Uuid effect_id = effect.id;
  definition.effects.push_back(std::move(effect));
  StyleTagIntent tag{make_uuid_v7(), target, definition.id, true};
  candidate.style_definitions_.push_back(std::move(definition)); candidate.style_tags_.push_back(tag);
  candidate_appearance->style_tags.push_back(tag.id);
  if (!candidate.finite()) return {};
  doc() = std::move(candidate); doc().mark_changed({target}, false); return effect_id;
}
