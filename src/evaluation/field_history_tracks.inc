struct FieldHistoryTrack { const AnimationTrack* track; std::optional<std::size_t> layer; };

// Resolve simple source dependencies once. Referenced path geometry can itself
// be procedural, so retain document animation for that dependency closure.
std::vector<FieldHistoryTrack> field_history_tracks(const Document& document,
                                                   const std::vector<FieldAssignment>& layers) {
  std::vector<Uuid> sources, transforms;
  const auto add_source = [&](const Uuid& id) {
    if (std::ranges::find(sources, id) == sources.end()) sources.push_back(id);
    for (auto parent = document.parent_of(id); parent; parent = document.parent_of(*parent))
      if (std::ranges::find(transforms, *parent) == transforms.end()) transforms.push_back(*parent);
  };
  std::vector<std::string> prefixes;
  bool reference_geometry = false;
  for (const auto& layer : layers) {
    prefixes.push_back(field_layer_property(layer.id, ""));
    if (layer.kind != FieldLayerKind::source) continue;
    if (const auto* field = document.find_field(layer.field_id))
      visit_field_sources(document, *field, [&](const auto& source) {
        add_source(source.id);
        if (source.path_reference) { reference_geometry = true; add_source(*source.path_reference); }
        // Object Fields read their objects' poses and branch geometry at each age.
        if (source.kind == FieldKind::object && !source.object_sources.empty()) {
          reference_geometry = true;
          for (const auto& object : source.object_sources) add_source(object);
        }
        if (source.kind == FieldKind::growth) {
          reference_geometry = true;
          for (const auto* list : {&source.growth_sources, &source.growth_seeds, &source.growth_bridges})
            for (const auto& object : *list) add_source(object);
        }
        if (source.kind == FieldKind::curvature) {
          reference_geometry = true;
          for (const auto& object : source.curvature_sources) add_source(object);
          for (const auto& object : source.curvature_occluders) add_source(object);
        }
        const auto add_image = [&](const Uuid& image) {
          add_source(image);
          if (const auto* group = document.find_group(image); group && group->drawing_sheet)
            reference_geometry = true;
        };
        if (source.image_reference) add_image(*source.image_reference);
        if (const auto* track = document.find_composed_read_animation_track(source.id, kFieldImageReference);
            track && track->enabled && track->value_type == AnimationValueType::optional_reference) {
          for (const auto& key : track->keys)
            if (const auto* image = std::get_if<std::string>(&key.value); image && !image->empty())
              add_image(Uuid{*image});
        }
      });
  }
  std::vector<FieldHistoryTrack> result;
  for (const auto& track : document.composed_read_animation_tracks()) {
    if (!track.enabled || track.keys.empty()) continue;
    std::optional<std::size_t> layer;
    for (std::size_t i = 0; i < prefixes.size(); ++i)
      if (track.property.find(prefixes[i]) != std::string::npos) { layer = i; break; }
    const bool source = std::ranges::find(sources, track.owner) != sources.end();
    const bool ancestor = std::ranges::find(transforms, track.owner) != transforms.end();
    if ((layer || source || ancestor || reference_geometry) && animatable_property_type(document, track.owner, track.property) == track.value_type)
      result.push_back({&track, layer});
  }
  return result;
}

std::vector<const FieldIntent*> evolving_history_fields(const Document& document,
                                                       const std::vector<FieldAssignment>& layers) {
  std::vector<const FieldIntent*> result;
  for(const auto& layer:layers) if(layer.kind==FieldLayerKind::source) {
    const auto* field=document.find_field(layer.field_id);
    if (!field) continue;
    visit_field_sources(document, *field, [&](const auto& source) {
    if(source.kind!=FieldKind::noise)return;
    const auto* speed=document.find_raw_only_animation_track(source.id,kScalarNoiseSpeed);
    if((source.noise.speed!=0 || (speed && speed->enabled && !speed->keys.empty())) &&
        std::ranges::find(result,&source)==result.end())result.push_back(&source);
    });
  }
  return result;
}

void sample_history_noise(const Document& document,const std::vector<const FieldIntent*>& fields,
                          double frame,std::vector<AnimationSample>& samples) {
  for(const auto* field:fields) {
    auto noise=field->noise;
    for(const auto& sample:samples) if(sample.owner==field->id)
      apply_noise_animation_value(noise,node_noise_animation_field(sample.property),sample.value);
    const auto* board=document.owning_artboard(field->id);
    const double seconds=frame/(board ? board->timeline.fps:document.timeline().fps);
    const double w=std::clamp(noise.w+(noise.use_w ? noise.speed*seconds:0.),-1e6,1e6);
    samples.push_back({{},field->id,std::string(kScalarNoiseW),w});
  }
}
