// Include disabled bindings/tracks: re-enabling or changing time cannot create
// a cycle. Pre-FX self reads are safe only while every retained stage is pre-FX.
// The FX lists the node draws: its Styles' and its own graphs' FX nodes (whose tracks it
// owns, graph_effects.hpp).
struct DependencyEffects final { Uuid id; const std::vector<EffectEntry>& effects; };
std::vector<DependencyEffects> dependency_effects;
if (const auto* appearance = this->appearance.appearance_of(node)) for (const auto& tag_id : appearance->style_tags) {
  const auto* tag = this->appearance.find_style_tag(tag_id);
  if (const auto* style = tag ? this->appearance.find_style_definition(tag->definition) : nullptr)
    dependency_effects.push_back({style->id, style->effects});
}
if (const auto* graphs_owner = object_of(node))
  for (const auto& graph : graphs_owner->node_graphs)
    if (!graph_effects(graph).empty()) dependency_effects.push_back({node, *graph.effects});
for (const auto& listed : dependency_effects) {
  const auto* style = &listed;
  for (const auto& mask : style->effects) {
    // Object Image (object graph node): its own object is never a dependency (Original is
    // read before the graph; Rendered of its own object is refused when editing).
    if (mask.type == EffectType::object_image) {
      if (mask.object_image_source && *mask.object_image_source != node &&
          !self(self, *mask.object_image_source, visiting, done)) return false;
      if (const auto* track = find_composed_read_animation_track(style->id, effect_animation_property(mask.id, "object_image.source")))
        for (const auto& key : track->keys)
          if (const auto* id = std::get_if<std::string>(&key.value); id && !id->empty() && *id != node.text() &&
              !self(self, Uuid{*id}, visiting, done)) return false;
    }
    if (mask.type == EffectType::transition) {
      if (mask.transition_luma_source && !self(self,*mask.transition_luma_source,visiting,done)) return false;
      if (const auto* track=find_base_animation_track(style->id,effect_animation_property(mask.id,"transition.luma_source")))
        for (const auto& key:track->keys)
          if (const auto* id=std::get_if<std::string>(&key.value);id && !id->empty() && !self(self,Uuid{*id},visiting,done)) return false;
    }
    if (mask.type==EffectType::delta_keyer) {
      for (const auto& id:{mask.keyer_clean_plate,mask.keyer_solid_source,mask.keyer_garbage_source})
        if (id && !self(self,*id,visiting,done)) return false;
      for (const auto field:{"delta_keyer.clean_plate","delta_keyer.solid_source","delta_keyer.garbage_source"})
        if (const auto* track=find_base_animation_track(style->id,effect_animation_property(mask.id,field)))
          for (const auto& key:track->keys)
            if (const auto* id=std::get_if<std::string>(&key.value);id && !id->empty() &&
                !self(self,Uuid{*id},visiting,done)) return false;
    }
    if (mask.type == EffectType::fx_reference) {
      if (mask.fx_reference_source && !self(self,*mask.fx_reference_source,visiting,done)) return false;
      if (const auto* track=find_base_animation_track(style->id,effect_animation_property(mask.id,"fx_reference.source")))
        for (const auto& key:track->keys)
          if (const auto* id=std::get_if<std::string>(&key.value); id && !id->empty() && !self(self,Uuid{*id},visiting,done)) return false;
    }
    if (mask.type == EffectType::focus_blur) {
      if (mask.focus_blur_source && !self(self,*mask.focus_blur_source,visiting,done)) return false;
      if (const auto* track=find_base_animation_track(style->id,effect_animation_property(mask.id,"focus_blur.depth_source")))
        for (const auto& key:track->keys)
          if (const auto* id=std::get_if<std::string>(&key.value); id && !id->empty() && !self(self,Uuid{*id},visiting,done)) return false;
      if (mask.lens_source && !self(self,*mask.lens_source,visiting,done)) return false;
      if (const auto* track=find_base_animation_track(style->id,effect_animation_property(mask.id,"focus_blur.aperture_source")))
        for (const auto& key:track->keys)
          if (const auto* id=std::get_if<std::string>(&key.value); id && !id->empty() && !self(self,Uuid{*id},visiting,done)) return false;
    }
    if (uses_texture_source(mask.type)) {
      if (mask.texture_source && !self(self, *mask.texture_source, visiting, done)) return false;
      const auto property = effect_animation_property(mask.id, texture_source_property(mask.type));
      if (const auto* track = find_composed_read_animation_track(style->id, property)) {
        for (const auto& key : track->keys) {
          if (const auto* id = std::get_if<std::string>(&key.value);
              id && !id->empty() && !self(self, Uuid{*id}, visiting, done)) return false;
        }
      }
    }
    if (mask.type == EffectType::st_map) {
      if (mask.st_map_source && !self(self,*mask.st_map_source,visiting,done)) return false;
      if (const auto* track=find_base_animation_track(style->id,effect_animation_property(mask.id,"st_map.source_object")))
        for (const auto& key:track->keys)
          if (const auto* id=std::get_if<std::string>(&key.value); id && !id->empty() && !self(self,Uuid{*id},visiting,done)) return false;
    }
    if (mask.type == EffectType::surface_map) {
      for (const auto& id : {mask.surface_source,mask.surface_reflection_source})
        if (id && !self(self,*id,visiting,done)) return false;
      for (const auto field : {"surface_map.source_object","surface_map.reflection_object"})
        if (const auto* track=find_base_animation_track(style->id,effect_animation_property(mask.id,field)))
          for (const auto& key : track->keys)
            if (const auto* id=std::get_if<std::string>(&key.value);id && !id->empty() &&
                !self(self,Uuid{*id},visiting,done)) return false;
    }
    if (mask.type == EffectType::light_wrap || mask.type == EffectType::tone) {
      const auto& source = mask.type == EffectType::tone ? mask.tone_matte_source : mask.light_wrap_source;
      if (source && !self(self,*source,visiting,done)) return false;
      if (const auto* track=find_base_animation_track(style->id,effect_animation_property(mask.id,
          mask.type == EffectType::tone ? "tone.matte_source" : "light_wrap.source_object")))
        for (const auto& key : track->keys)
          if (const auto* id=std::get_if<std::string>(&key.value);id && !id->empty() &&
              !self(self,Uuid{*id},visiting,done)) return false;
    }
    if (mask.type == EffectType::lens_flare) {
      if (mask.lens_flare_dirt_image && !self(self,*mask.lens_flare_dirt_image,visiting,done)) return false;
      if (const auto* track=find_base_animation_track(style->id,effect_animation_property(mask.id,"lens_flare.dirt_image")))
        for (const auto& key : track->keys)
          if (const auto* id=std::get_if<std::string>(&key.value);id && !id->empty() &&
              !self(self,Uuid{*id},visiting,done)) return false;
    }
    if (mask.type == EffectType::refine_matte)
      for (const auto& [source, field] : {std::pair{mask.refine_matte_keep, kRefineMatteKeepSource},
               std::pair{mask.refine_matte_remove, kRefineMatteRemoveSource}}) {
        if (source && !self(self,*source,visiting,done)) return false;
        if (const auto* track=find_base_animation_track(style->id,effect_animation_property(mask.id,field)))
          for (const auto& key : track->keys)
            if (const auto* id=std::get_if<std::string>(&key.value);id && !id->empty() &&
                !self(self,Uuid{*id},visiting,done)) return false;
      }
    // Lens Blur's aperture source.
    if (mask.type == EffectType::lens_blur) {
      if (mask.lens_source && !self(self, *mask.lens_source, visiting, done)) return false;
      if (const auto* track = find_base_animation_track(style->id, effect_animation_property(mask.id, "lens.source")))
        for (const auto& key : track->keys)
          if (const auto* value = std::get_if<std::string>(&key.value); value && !value->empty() &&
              !self(self, Uuid{*value}, visiting, done)) return false;
    }
    if (mask.type != EffectType::mask) continue;
    bool final = mask.mask.stage == MaskStage::final_output;
    if (const auto* track = find_base_animation_track(style->id, effect_animation_property(mask.id, "mask.stage")))
      for (const auto& key : track->keys)
        if (const auto* value = std::get_if<std::string>(&key.value); value && *value == "final_output") final = true;
    const auto follow = [&](const Uuid& source) {
      return (source == node && !final) || self(self, source, visiting, done);
    };
    if (mask.mask_source && !follow(*mask.mask_source)) return false;
    if (const auto* track = find_base_animation_track(style->id, effect_animation_property(mask.id, "mask.source")))
      for (const auto& key : track->keys)
        if (const auto* value = std::get_if<std::string>(&key.value); value && !value->empty() && !follow(Uuid{*value})) return false;
  }
}
// A Mask object reads its (linked) source for its parent. The parent may be the
// source only while every retained stage is Pre-FX, which omits that parent's Masks.
if (const auto* mask_object = masks.find(node)) {
  const auto& shared = mask_settings_owner(*this, *mask_object);
  bool final = shared.mask.stage == MaskStage::final_output;
  if (const auto* track = find_base_animation_track(shared.id, kMaskObjectStage))
    for (const auto& key : track->keys)
      if (const auto* value = std::get_if<std::string>(&key.value); value && *value == "final_output") final = true;
  const auto follow = [&](const Uuid& source) {
    return (mask_object->parent == std::optional{source} && !final) || self(self, source, visiting, done);
  };
  if (shared.source && !follow(*shared.source)) return false;
  if (const auto* track = find_base_animation_track(shared.id, kMaskObjectSource))
    for (const auto& key : track->keys)
      if (const auto* value = std::get_if<std::string>(&key.value); value && !value->empty() && !follow(Uuid{*value})) return false;
}
