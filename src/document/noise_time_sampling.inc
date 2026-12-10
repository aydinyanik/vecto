// Evaluation-only values. The editor samples authored/keyed offsets instead, so
// scrubbing time never bakes procedural motion into a property edit.
// The noise fields a track can drive on a signal's clock: "speed", "w" and "use_w".
// Samples of any other property never reach a noise signal.
// Timeline grid simulations (Reaction Diffusion, Lenia) also grow on this clock: their
// Speed, Evolution and Mode.
bool noise_clock_property(std::string_view property) noexcept {
  return property.ends_with("speed") || property.ends_with("w") ||
      property.ends_with("reaction_diffusion.evolution") || property.ends_with("reaction_diffusion.mode") ||
      property.ends_with("lenia.evolution") || property.ends_with("lenia.mode");
}

void sample_noise_time(const Document& document,double frame,std::vector<AnimationSample>& samples,
    std::vector<AnimationSample>* offsets,const std::function<bool(const Uuid&)>& include_owner) {
  // Only clock samples are looked up by key; the others would cost a key string each.
  std::unordered_map<std::string,std::size_t> sampled;
  std::unordered_set<Uuid> sampled_owners;
  for(std::size_t i=0;i<samples.size();++i) {
    if(noise_clock_property(samples[i].property))
      sampled.emplace(samples[i].owner.text()+':'+samples[i].property,i);
    sampled_owners.insert(samples[i].owner);
  }
  // Unsampled owners with stationary noise add nothing; skip them before any
  // per-signal key strings are built (large imported documents have thousands).
  const auto stationary=[](const ScalarNoiseSettings& noise) {
    return noise.speed==0;
  };
  // Covers every mapping for_each_brush_mapping() visits, without its prefix strings.
  // Entries in a row that share one brush are tested once.
  const BrushBehavior* tested_brush=nullptr;
  bool tested_brush_still=false;
  const auto stationary_brush=[&](const BrushBehavior& behavior) {
    if(&behavior==tested_brush)return tested_brush_still;
    const auto still=[&](const BrushMapping& mapping) {
      return stationary(mapping.noise) && stationary(mapping.variation_noise);
    };
    const auto still_layer=[&](const auto& layer) {
      return still(layer.strength.mapping) && still(layer.scale.mapping) && still(layer.rotation.mapping);
    };
    tested_brush=&behavior;
    tested_brush_still=std::ranges::all_of(behavior.mappings,still) &&
        std::ranges::all_of(behavior.textures,still_layer) &&
        still_layer(behavior.dual_texture);
    return tested_brush_still;
  };
  auto evolve_signal=[&](const Uuid& owner,const std::string& prefix,const ScalarNoiseSettings& base) {
    if (include_owner && !include_owner(owner)) return;
    const auto key=owner.text()+':'+prefix;
    const auto speed=sampled.find(key+"speed");
    if(base.speed==0 && speed==sampled.end())return;
    auto noise=base;
    for(const auto field:{"use_w","w","speed"})
      if(const auto at=sampled.find(key+field);at!=sampled.end())
        apply_noise_animation_value(noise,field,samples[at->second].value);
    const auto* board=document.owning_artboard(owner);
    const double seconds=frame/(board ? board->timeline.fps:document.timeline().fps);
    if(offsets)offsets->push_back({{},owner,prefix+"w",noise.w});
    const double w=noise.use_w ? std::clamp(noise.w+noise.speed*seconds,-1000000.,1000000.):noise.w;
    if(const auto at=sampled.find(key+"w");at!=sampled.end())samples[at->second].value=w;
    else {
      // Stable cache identity only; this is never a persisted document/track ID.
      // A descriptor-bound W (scalar_noise.w) binds here too, so its owner normalizes.
      samples.push_back({Uuid{"noise-time:"+key},owner,prefix+"w",w,bind_authored_property(prefix+"w")});
    }
  };
  // Timeline grid simulations: the steps reached are Evolution plus Speed integrated since
  // the playback-range start, so a keyed Speed never makes the pattern jump.
  struct GridClock final {
    std::string_view family;
    ReactionDiffusionMode mode;
    double speed, evolution;
    double speed_minimum, speed_maximum, evolution_minimum, evolution_maximum;
  };
  auto grid_clock=[](const EffectEntry& effect) -> GridClock {
    if (effect.type==EffectType::lenia) {
      const auto& speed=*std::ranges::find(kLeniaParameters,std::string_view{"lenia.speed"},&LeniaParameter::property);
      const auto& range=*std::ranges::find(kLeniaParameters,std::string_view{"lenia.evolution"},&LeniaParameter::property);
      return {"lenia.",effect.lenia.mode,effect.lenia.speed,effect.lenia.evolution,
          speed.minimum,speed.maximum,range.minimum,range.maximum};
    }
    const auto& speed=*std::ranges::find(kReactionDiffusionParameters,std::string_view{"reaction_diffusion.speed"},
        &ReactionDiffusionParameter::property);
    const auto& range=*std::ranges::find(kReactionDiffusionParameters,std::string_view{"reaction_diffusion.evolution"},
        &ReactionDiffusionParameter::property);
    return {"reaction_diffusion.",effect.reaction_diffusion.mode,effect.reaction_diffusion.speed,
        effect.reaction_diffusion.evolution,speed.minimum,speed.maximum,range.minimum,range.maximum};
  };
  auto grow_grid_simulation=[&](const Uuid& owner,const EffectEntry& effect) {
    if (include_owner && !include_owner(owner)) return;
    const auto clock=grid_clock(effect);
    const auto prefix=effect_animation_property(effect.id,clock.family);
    const auto key=owner.text()+':'+prefix;
    const auto value=[&](std::string_view field) -> const AnimationValue* {
      const auto at=sampled.find(key+std::string(field));
      return at==sampled.end() ? nullptr : &samples[at->second].value;
    };
    auto mode=clock.mode;
    if (const auto* sampled_mode=value("mode"); sampled_mode && std::holds_alternative<std::string>(*sampled_mode))
      mode=parse_reaction_diffusion_mode(std::get<std::string>(*sampled_mode)).value_or(mode);
    if (mode!=ReactionDiffusionMode::timeline) return;
    const auto* speed_track=document.find_raw_only_animation_track(owner,prefix+"speed");
    const bool keyed=speed_track && speed_track->enabled && !speed_track->keys.empty();
    const double base_speed=clock.speed;
    if (base_speed==0 && !keyed) return;
    const double fps=document.timeline().fps;
    const double start=document.timeline().playback_start;
    if (!(fps>0)) return;
    double evolution=clock.evolution;
    if (const auto* sampled_evolution=value("evolution"); sampled_evolution &&
        std::holds_alternative<double>(*sampled_evolution)) evolution=std::get<double>(*sampled_evolution);
    if (offsets) offsets->push_back({{},owner,prefix+"evolution",evolution});
    double grown=0;
    if (frame>start) {
      const double integral=keyed
          ? speed_track_integral(*speed_track,start,frame,base_speed,clock.speed_minimum,clock.speed_maximum)
          : base_speed*(frame-start);
      grown=std::isfinite(integral) ? integral/fps : base_speed*(frame-start)/fps;
    }
    const double steps=std::clamp(evolution+grown,clock.evolution_minimum,clock.evolution_maximum);
    if (const auto at=sampled.find(key+"evolution");at!=sampled.end()) samples[at->second].value=steps;
    else samples.push_back({Uuid{"grid-simulation-time:"+key},owner,prefix+"evolution",steps,
        bind_authored_property(prefix+"evolution")});
  };
  auto evolve=[&](const Uuid& owner,const std::string& prefix,const ScalarNoiseSettings& base) {
    evolve_signal(owner,prefix,base);
  };
  auto entries=[&](const Uuid& owner,const std::vector<AppearanceEntry>& values) {
    const bool unsampled=!sampled_owners.contains(owner);
    for(const auto& entry:values) {
      if(unsampled && stationary(entry.material.noise) &&
          (!entry.path_length_material || stationary(entry.path_length_material->noise)) &&
          stationary_brush(entry.brush_behavior.get())) continue;
      if(entry.kind==AppearanceEntryKind::fill && entry.material.type==FillMaterialType::noise)
        evolve(owner,material_noise_animation_property(entry.id,""),entry.material.noise);
      if(entry.kind==AppearanceEntryKind::stroke && entry.path_length_material &&
          entry.path_length_material->kind==PathLengthMaterialKind::path_length)
        evolve(owner,material_noise_animation_property(entry.id,""),entry.path_length_material->noise);
      if(entry.kind==AppearanceEntryKind::stroke)
        for_each_brush_mapping(entry.brush_behavior.get(),[&](const auto& prefix,const auto& mapping) {
          evolve(owner,stroke_animation_property(entry.id,prefix+"noise."),mapping.noise);
          evolve(owner,stroke_animation_property(entry.id,prefix+"variation_noise."),mapping.variation_noise);
        });
    }
  };
  for(const auto& appearance:document.appearance.appearances())entries(appearance.owner,appearance.base_entries);
  for(const auto& style:document.appearance.style_definitions()) {
    entries(style.id,style.entries);
    for(const auto& effect:style.effects) {
      if(effect.type==EffectType::noise_deform)
        evolve(style.id,effect_animation_property(effect.id,"noise."),effect.noise_deform_noise);
      else if(effect.type==EffectType::organic_flow)
        evolve(style.id,effect_animation_property(effect.id,"noise."),effect.organic_flow.noise);
      else if(effect.type==EffectType::transition)
        evolve(style.id,effect_animation_property(effect.id,"noise."),effect.transition_noise);
      else if(effect.type==EffectType::noise)
        evolve(style.id,effect_animation_property(effect.id,"noise."),effect.noise_texture.noise);
      else if(is_grid_simulation(effect.type))
        grow_grid_simulation(style.id,effect);
    }
  }
  for(const auto& field:document.fields())evolve(field.id,"scalar_noise.",field.noise);
  for(const auto& effector:document.effectors())evolve(effector.id,"scalar_noise.",effector.shader_noise);
  for(const auto& deformer:document.bends())
    if(deformer.kind==DeformerKind::noise)evolve(deformer.id,"scalar_noise.",deformer.noise);
  for(const auto& generate:document.generate_modifiers())
    if(generate.kind==GenerateModifierKind::flow_trails)evolve(generate.id,"scalar_noise.",generate.trail_noise);
  // Physics Forces evolve on their deterministic solver clock, not a render frame.
}
