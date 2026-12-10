// Coverage filters need their source domain before cropping to the consumer.
core::Rect mask_processing_bounds(const core::DrawItem& item, core::Rect bounds) {
  const auto to_owner = core::inverse(item.world_matrix);
  for (const auto& style : item.style_program) for (const auto& mask : style.effects) {
    if (mask.type != core::EffectType::mask || !mask.enabled || mask.mask.strength <= 0) continue;
    std::vector<core::EvaluatedEffect> children;
    for (const auto& fx : style.effects) {
      bool member = false;
      for (auto parent = fx.group; parent;) {
        if (*parent == mask.effect) { member = true; break; }
        const auto found = std::ranges::find(style.effects, *parent, &core::EvaluatedEffect::effect);
        if (found == style.effects.end()) break;
        parent = found->group;
      }
      if (member) { auto child = fx; if (child.group == mask.effect) child.group.reset(); children.push_back(std::move(child)); }
    }
    if (mask.mask.feather <= 0 && children.empty()) continue;
    auto domain = bounds;
    if (to_owner && mask.mask_scene) for (const auto& source : mask.mask_scene->items)
      domain = core::united(domain, core::transformed_bounds(source.visual_bounds, core::compose(*to_owner, mask.mask_offset)));
    domain = core::effect_stack_visual_bounds(domain, children, {});
    const double pad = 3 * mask.mask.feather;
    domain = {domain.x-pad,domain.y-pad,domain.width+2*pad,domain.height+2*pad};
    bounds = core::united(bounds, domain);
  }
  return bounds;
}
