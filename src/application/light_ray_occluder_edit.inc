ActionResult EffectCommands::add_light_ray_occluders(const std::vector<EffectSelection>& effects) {
  return editor_.structural_action("Add Light Rays Occluder",[&] {
    if(effects.empty()) return false;
    auto candidate=editor_.session_.document;std::vector<EffectSelection> visited;std::optional<EffectSelection> selected;
    for(const auto& selection:effects) {
      if(std::ranges::find(visited,selection)!=visited.end()) continue;
      visited.push_back(selection);
      const auto* entries=candidate.effects.effect_entries(selection.definition, selection.effect);if(!entries) return false;
      const auto target=std::ranges::find(*entries,selection.effect,&EffectEntry::id);
      if(target==entries->end() || target->type!=EffectType::light_rays) return false;
      const auto index=std::size_t(target-entries->begin())+1;
      const auto id=candidate.effects.add_effect(selection.definition,EffectType::mask,index);if(id.text().empty()) return false;
      selected=EffectSelection{selection.definition,id};
      EffectProperties p;p.mask=MaskPatch{.operation=MaskOperation::unite,.stage=MaskStage::final_output,.placement=MaskPlacement::occluder,.target=MaskTarget::effect};p.mask_target=selection.effect;
      if(!candidate.effects.set_effect_properties({*selected},p)) return false;
    }
    editor_.session_.document=std::move(candidate);editor_.session_.selected_effect=selected;return true;
  });
}
