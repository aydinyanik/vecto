namespace {
// Orders one stack's selected effects at the anchor. IDs and animation tracks stay intact.
bool arrange_effects(Document& document, const std::vector<EffectSelection>& selections,
                     const std::optional<Uuid>& anchor, bool after, bool inside) {
    if (selections.empty()) return false;
    const auto definition = selections.front().definition;
    const auto* entries = document.effects.effect_entries(definition);
    if (!entries) return false;
    std::vector<Uuid> ids;
    for (const auto& selection : selections) {
      if (selection.definition != definition ||
          std::ranges::find(*entries, selection.effect, &EffectEntry::id) == entries->end()) return false;
      ids.push_back(selection.effect);
    }
    const auto selected = [&](const Uuid& id) {
      return std::ranges::find(ids, id) != ids.end();
    };
    const auto selected_ancestor = [&](const Uuid& id) {
      return std::ranges::any_of(ids, [&](const auto& ancestor) {
        return effect_descends_from(*entries, id, ancestor);
      });
    };
    std::optional<Uuid> group;
    auto target = entries->end();
    if (anchor) {
      target = std::ranges::find(*entries, *anchor, &EffectEntry::id);
      if (target == entries->end() || selected(target->id) ||
          selected_ancestor(target->id)) return false;
      group = inside && effect_container(target->type) ? std::optional{target->id} : target->group;
    }
    std::vector<EffectEntry> ordered;
    const auto append_scope = [&](auto&& self, std::optional<Uuid> parent) -> void {
      for (const auto& entry : *entries) if (entry.group == parent) {
        ordered.push_back(entry);
        if (effect_container(entry.type)) self(self, entry.id);
      }
    };
    append_scope(append_scope, std::nullopt);
    std::vector<EffectEntry> moved, remaining;
    for (auto entry : ordered) {
      if (selected(entry.id) || selected_ancestor(entry.id)) {
        if (selected(entry.id) && !selected_ancestor(entry.id)) {
          entry.group = group;
        }
        moved.push_back(std::move(entry));
      } else remaining.push_back(std::move(entry));
    }
    auto position = remaining.end();
    if (anchor) {
      position = std::ranges::find(remaining, *anchor, &EffectEntry::id);
      if (position == remaining.end()) return false;
      if (after || inside) {
        const auto id = position->id;
        const bool branch = effect_container(position->type);
        ++position;
        if (branch) while (position != remaining.end() && effect_descends_from(*entries, position->id, id)) ++position;
      }
    }
    remaining.insert(position, moved.begin(), moved.end());
    auto candidate = document;
    for (const auto& entry : moved) {
      const auto old = std::ranges::find(*entries, entry.id, &EffectEntry::id);
      if (old->group != entry.group && !candidate.effects.set_effect_properties(
            {{definition, entry.id}}, {.group = std::optional<std::optional<Uuid>>{std::in_place, entry.group}})) return false;
    }
    for (std::size_t i = 0; i < remaining.size(); ++i) {
      const auto* current = candidate.effects.effect_entries(definition);
      if ((*current)[i].id != remaining[i].id &&
          !candidate.effects.move_effect(definition, remaining[i].id, i)) return false;
    }
    document = std::move(candidate);
    return true;
}

// The definition behind a Style tag, a definition or an owner: an owner's last Style,
// or a new FX-only one. Empty when the target cannot take FX.
Uuid fx_stack_definition(Document& document, const Uuid& target) {
  if (const auto* tag = document.appearance.find_style_tag(target)) return tag->definition;
  if (document.appearance.find_style_definition(target)) return target;
  const auto* appearance = document.appearance.appearance_of(target);
  if (!appearance || appearance->style_tags.empty()) return document.effects.add_fx_style(target);
  const auto* tag = document.appearance.find_style_tag(appearance->style_tags.back());
  return tag ? tag->definition : Uuid{};
}
}  // namespace

// One topology transaction for both FX stack views.
ActionResult EffectCommands::move_effects(const std::vector<EffectSelection>& selections,
                                         const std::optional<Uuid>& anchor,
                                         bool after, bool inside,
                                         const std::optional<Uuid>& target) {
  auto candidate = editor_.session_.document;
  auto placed = selections;
  std::vector<Uuid> origins;
  if (target) {
    const auto destination = fx_stack_definition(candidate, *target);
    if (destination.text().empty()) return failure("This object cannot take FX, or it is locked");
    placed.clear();
    for (const auto& selection : selections) {
      if (selection.definition == destination) placed.push_back(selection);
      else if (std::ranges::find(origins, selection.definition) == origins.end()) origins.push_back(selection.definition);
    }
    for (const auto& origin : origins) {
      std::vector<Uuid> effects;
      for (const auto& selection : selections)
        if (selection.definition == origin) effects.push_back(selection.effect);
      const auto moved = candidate.effects.transfer_effects(origin, effects, destination);
      if (moved.empty()) return failure("These effects cannot move to that FX stack: it, or the stack they are in, is locked or does not accept them");
      for (const auto& effect : moved) placed.push_back({destination, effect});
    }
  }
  if (!arrange_effects(candidate, placed, anchor, after, inside))
    return failure("The FX move is not valid at this position");
  for (const auto& origin : origins) remove_empty_style_tags(candidate, origin);
  if (!candidate.finite())
    return failure(origins.empty()
        ? "This move would create a cyclic FX dependency. Previous Result changes with group order; a branch cannot read a source that now depends on it. The order was not changed."
        : "Another FX reads a branch of these effects, or the move would create a cycle. Nothing was moved; Alt-drag to copy them instead.");
  return editor_.structural_action("Move Effects", [&] {
    editor_.session_.document = std::move(candidate);
    // The inspector follows an effect to its new stack.
    if (const auto selected = editor_.session_.selected_effect)
      editor_.session_.selected_effect = locate_effect(editor_.session_.document, selected->effect);
    return true;
  });
}

ActionResult EffectCommands::copy_effects(const std::vector<EffectSelection>& selections,
                                         const Uuid& target, const std::optional<Uuid>& anchor,
                                         bool after, bool inside) {
  if (selections.empty()) return failure("no effects to copy");
  auto candidate = editor_.session_.document;
  const auto definition = fx_stack_definition(candidate, target);
  if (definition.text().empty()) return failure("target does not accept FX");
  std::vector<EffectSelection> copies;
  for (const auto& selection : selections) {
    const auto* source = candidate.effects.effect_entries(selection.definition, selection.effect);
    if (!source) return failure("copied effect is missing");
    // Group and mask children travel with a selected ancestor.
    if (std::ranges::any_of(selections, [&](const auto& other) {
          return other.definition == selection.definition &&
                 effect_descends_from(*source, selection.effect, other.effect);
        })) continue;
    const auto copy = candidate.effects.copy_effect(selection.definition, selection.effect, definition);
    if (copy.text().empty()) return failure("effect copy was rejected");
    copies.push_back({definition, copy});
  }
  if (!arrange_effects(candidate, copies, anchor, after, inside))
    return failure("choose a position in the target FX stack");
  if (!candidate.finite())
    return failure("copy would create a reference cycle or an invalid FX stack");
  const auto result = editor_.structural_action(copies.size() == 1 ? "Copy Effect" : "Copy Effects", [&] {
    editor_.session_.document = std::move(candidate);
    return true;
  });
  if (result.ok) editor_.session_.selected_effect = copies.back();
  return result;
}
