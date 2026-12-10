// A generator's output mask applies once to its combined generated artwork.
// Its ordinary per-occurrence FX and component masks retain their existing stage.
const auto* combined_blend = document.find_blend(group.id);
if (!group_intent && !(combined_blend && combined_blend->combine_effects)) for (auto& style : program.style_program) {
  const auto original = style.effects;
  const auto is_output_mask = [&](const EvaluatedEffect& effect) {
    return effect.type == EffectType::mask && mask_targets(effect.mask.target, MaskTarget::object);
  };
  const auto retained = [&](const EvaluatedEffect& effect, bool exclusive = false) {
    const auto matches = [&](const EvaluatedEffect& mask) {
      return is_output_mask(mask) && (!exclusive || mask.mask.target == MaskTarget::object);
    };
    if (matches(effect)) return true;
    for (auto parent = effect.group; parent;) {
      const auto found = std::ranges::find(original, *parent, &EvaluatedEffect::effect);
      if (found == original.end()) break;
      if (matches(*found)) return true;
      parent = found->group;
    }
    return false;
  };
  std::erase_if(style.effects, [&](const auto& effect) { return !retained(effect); });
  for (auto& effect : style.effects) if (is_output_mask(effect)) {
    effect.mask.target = MaskTarget::object;
    for (auto parent = effect.group; parent;) {
      const auto ancestor = std::ranges::find(original, *parent, &EvaluatedEffect::effect);
      if (ancestor == original.end()) break;
      effect.enabled &= ancestor->enabled && has_effect_opacity(*ancestor);
      parent = ancestor->group;
    }
    effect.group.reset();
  }
  for (auto& item : scene.items) if (descendant(item.owner, group.id) || descendant(item.source, group.id))
    for (auto& occurrence : item.style_program) if (occurrence.definition == style.definition) {
      std::erase_if(occurrence.effects, [&](const auto& effect) { return retained(effect, true); });
      for (auto& effect : occurrence.effects) if (is_output_mask(effect))
        effect.mask.target = with_mask_target(effect.mask.target, MaskTarget::object, false);
    }
}
