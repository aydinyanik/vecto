namespace {
struct PreparedEffectFields {
  EvaluatedEffect* effect;
  FieldStackSampler sampler;
  std::vector<EffectFieldTarget> targets;
  std::vector<FieldAssignment> layers;
  std::vector<EvaluatedEffect>* effects{};  // the effect's stack, for repeating FX Group passes
  std::function<FieldStackSampler(RepeatIteration)> prepare_pass;
  // The document holding an object graph FX node's wired Fields; null for the scene's.
  std::shared_ptr<const Document> field_document{};
};
std::vector<PreparedEffectFields> prepare_effect_fields(const EvalContext& eval, const Document& document,
    std::vector<EvaluatedStyleProgram>& styles, AffineTransform world_to_owner) {
  std::vector<PreparedEffectFields> result;
  // FX maps inverse-sample the raster at output coordinates (copied only when Fields exist).
  std::optional<EvalContext> raster_storage;
  const auto raster_eval = [&]() -> const EvalContext& {
    if (!raster_storage) { raster_storage = eval; raster_storage->gather_fields = true; }
    return *raster_storage;
  };
  for (auto& style : styles) for (auto& effect : style.effects) {
    effect.parameter_maps.clear();
    // A bypassed reference-stage still supplies its reference-time analysis mask.
    const bool gain_analysis = effect.type == EffectType::auto_gain;
    if (!effect.enabled && !gain_analysis) continue;
    const EffectEntry* intent = nullptr;
    if (const auto* entries = document.effects.effect_entries(style.definition, effect.effect))
      for (const auto& entry : *entries) if (entry.id == effect.effect) { intent = &entry; break; }
    if (!intent || intent->fields.empty()) continue;
    // A Lens Flare's Field layers are occluders, sampled over its light's disc
    // (bind_lens_flare_effects); they never become raster parameter maps.
    if (effect.type == EffectType::lens_flare) continue;
    auto targets = effect_field_targets(effect);
    auto layers = effect_field_layers(*intent);
    // An object graph FX node's layers name the Fields wired into its sockets (MAT-012).
    std::shared_ptr<const Document> wired_document;
    if (graph_effect_owner(document, style.definition) &&
        !resolve_graph_field_layers(raster_eval(), effect.graph_fields, layers, wired_document)) continue;
    const Document& field_source = wired_document ? *wired_document : document;
    if (effect.type == EffectType::rain_drops) {
      // Most of its targets are read per drop; only these become pixel maps.
      const auto pixel = [](std::string_view property) { return property == "opacity" || rain_drop_is_pixel_target(property); };
      std::vector<FieldAssignment> kept;
      for (const auto& layer : layers) {
        const bool used = std::ranges::any_of(targets, [&](const auto& target) {
          return pixel(target.property) && std::ranges::any_of(field_layers_for_target(layers, target.property),
              [&](const auto& candidate) { return candidate.id == layer.id; });
        });
        if (used) kept.push_back(layer);
      }
      layers = std::move(kept);
      std::erase_if(targets, [&](const auto& target) { return !pixel(target.property); });
    } else if (effect.type == EffectType::slice || effect.type == EffectType::coordinate_space || effect.type == EffectType::speed_lines) {
      layers = field_layers_for_target(layers, "opacity");
      std::erase_if(targets, [](const auto& target) { return target.property != "opacity"; });
    }
    if (std::ranges::any_of(layers, [&](const auto& layer) {
      const auto* field = field_source.find_field(layer.field_id);
      return layer.kind == FieldLayerKind::source && (!field || !effect_field_source(field->kind));
    })) continue;
    if (targets.empty()) continue;
    auto sampler = prepare_field_stack_sampler(raster_eval(), field_source, world_to_owner, layers);
    if (!sampler) continue;
    // Growth maps stay on the GPU, so only other top-level Growth layers can stack with one.
    for (const auto& target : targets) {
      const auto reads = field_layers_for_target(layers, target.property);
      const auto growth = [&](const FieldAssignment& layer) {
        const auto* field = layer.kind == FieldLayerKind::source ? field_source.find_field(layer.field_id) : nullptr;
        return field && field->kind == FieldKind::growth;
      };
      const auto enabled = [](const FieldAssignment& layer) { return layer.enabled; };
      const auto stacks = [&](const FieldAssignment& layer) { return !layer.enabled || (growth(layer) && !layer.parent_id); };
      if (std::ranges::any_of(reads, [&](const auto& layer) { return enabled(layer) && growth(layer); }) &&
          !std::ranges::all_of(reads, stacks)) {
        raster_eval().warn("Growth Field: it can only stack with other top-level Growth layers, so it has no effect on " +
            std::string(target.label));
        break;
      }
    }
    for (const auto& target : targets) sampler.bind_vector_component(target.property, target.base);
    std::erase_if(targets, [&](const auto& target) {
      const bool explicit_only = target.property == "opacity" || effect.type == EffectType::rain_drops || effect.type == EffectType::datamosh ||
          effect.type == EffectType::organic_flow || effect.type == EffectType::ink_bleed || is_grid_simulation(effect.type);
      return explicit_only && field_layers_for_target(layers, target.property).empty();
    });
    for (const auto& target : targets) {
      // Transform mixes lengths, angles and ratios: a Position Value range must
      // not become a scale/pivot bound and inflate the surface by orders of magnitude.
      std::optional<FieldStackSampler> target_sampler;
      if (effect.type == EffectType::transform || effect.type == EffectType::lens_distortion || effect.type == EffectType::temporal_shift || effect.type == EffectType::datamosh || effect.type == EffectType::organic_flow || effect.type == EffectType::ink_bleed ||
          is_grid_simulation(effect.type)) target_sampler = prepare_field_stack_sampler(
          raster_eval(), field_source, world_to_owner, field_layers_for_target(layers, target.property));
      const auto& range = target_sampler ? *target_sampler : sampler;
      const auto [minimum, maximum] = range.value_bounds(target.base, target.property);
      const double support = std::max(std::abs(std::clamp(std::min(target.base, minimum), target.minimum, target.maximum)),
          std::abs(std::clamp(std::max(target.base, maximum), target.minimum, target.maximum)));
      // Mask influence blends toward neutral only where a layer reaches this target.
      const double neutral = field_layers_for_target(layers, target.property).empty() ? target.base : target.neutral;
      effect.parameter_maps.push_back({std::string(target.property), {}, 0, 0, target.minimum,
          target.maximum, support, {},
          std::clamp(std::min({neutral, target.base, minimum}), target.minimum, target.maximum),
          std::clamp(std::max({neutral, target.base, maximum}), target.minimum, target.maximum)});
    }
    auto prepare_pass = [eval = raster_eval(), source = &field_source, wired_document, world_to_owner, layers](
        RepeatIteration pass) mutable {
      eval.repeat = pass;
      return prepare_field_stack_sampler(eval, *source, world_to_owner, layers);
    };
    result.push_back({&effect, std::move(sampler), std::move(targets), std::move(layers), &style.effects, std::move(prepare_pass),
        std::move(wired_document)});
  }
  return result;
}
void sample_effect_fields(std::vector<PreparedEffectFields>& prepared, Rect bounds, EvaluationQuality quality, bool temporal_phase,
    const Document& document, AffineTransform world_to_owner, EffectFieldMapCache* cache,
    const InstancePlacements* placements = nullptr) {
  if (bounds.empty()) return;
  for (auto& entry : prepared) {
    // Temporal planning needs only the signed range. Rasterize its current-time
    // Field once, after swept bounds are known, rather than twice each frame.
    const bool live_reaction = grid_simulation_live(*entry.effect);
    if ((entry.effect->type == EffectType::temporal_shift || entry.effect->type == EffectType::datamosh || entry.effect->type == EffectType::organic_flow || entry.effect->type == EffectType::ink_bleed ||
        (is_grid_simulation(entry.effect->type) && !live_reaction)) && !temporal_phase) continue;
    // Live grid simulations take their Fields with the current frame, like an ordinary FX.
    if (live_reaction && temporal_phase) continue;
    // An unchanged static Field stack keeps its maps; repeating FX Group passes resample.
    std::optional<EffectFieldMapCache::Key> key;
    if (cache && !(entry.effects && std::ranges::any_of(fx_occurrences(*entry.effects, entry.effect->effect),
            [](const FxOccurrence& occurrence) { return occurrence.path != 0; })))
      key = EffectFieldMapCache::key(entry.field_document ? *entry.field_document : document, *entry.effect, entry.targets, entry.layers, bounds, world_to_owner,
          quality, temporal_phase, placements);
    if (key) if (const auto* maps = cache->find(*key)) { entry.effect->parameter_maps = *maps; continue; }
    // These FX read their CPU map pixels directly; the others take Object Fields per pixel on the GPU.
    const auto type = entry.effect->type;
    const bool object_gpu = type != EffectType::erode_dilate && type != EffectType::contour_lines &&
        type != EffectType::temporal_shift && type != EffectType::datamosh && type != EffectType::organic_flow &&
        type != EffectType::ink_bleed && !is_grid_simulation(type);
    sample_effect_field_maps(entry.sampler, entry.targets, entry.layers, entry.effect->parameter_maps, bounds, quality,
        type == EffectType::hue_saturation_luminance, object_gpu);
    if (entry.effects) bind_fx_pass_fields(*entry.effects, *entry.effect, entry.sampler, entry.targets, entry.layers,
        bounds, quality, entry.prepare_pass);
    if (key) cache->store(std::move(*key), entry.effect->parameter_maps);
  }
}
} // namespace
void bind_effect_fields(const EvalContext& scene_eval, const Document& document, DrawItem& item, EvaluationQuality quality,
                         bool temporal_phase, EffectFieldMapCache* cache) {
  const bool needs_binding = std::ranges::any_of(item.style_program.view(), [&](const auto& style) {
    if (style.effects.empty()) return false;
    return std::ranges::any_of(style.effects, [&](const auto& effect) {
      // Graph FX members resolve their list through the object (graph_effects.hpp).
      const auto* entries = document.effects.effect_entries(style.definition, effect.effect);
      if (effect.type == EffectType::transition || effect.type == EffectType::slice || effect.type == EffectType::coordinate_space ||
          effect.type == EffectType::vignette || effect.type == EffectType::speed_lines || effect.type == EffectType::lens_flare || effect.type == EffectType::rain_drops || effect.type == EffectType::crosshatch || effect.type == EffectType::display || effect.type == EffectType::halftone || !effect.parameter_maps.empty()) return true;
      return entries && std::ranges::any_of(*entries, [&](const auto& entry) { return entry.id == effect.effect && !entry.fields.empty(); });
    });
  });
  if (!needs_binding) return;
  // An item drawn for an Instance places the Fields inside that Instance's source with it.
  std::optional<EvalContext> placed;
  if (item.instance_placements && item.instance_placements != scene_eval.instance_placements) {
    placed = scene_eval;
    placed->instance_placements = item.instance_placements;
  }
  const EvalContext& eval = placed ? *placed : scene_eval;
  auto& styles = item.style_program.edit();
  for(auto& style : styles) for(auto& effect : style.effects) if(effect.type==EffectType::display) {
    effect.display_to_world=item.world_matrix;
    effect.display_seconds=eval.frame_of(document)/document.timeline(item.artboard_owner).fps;
  }
  bind_crosshatch_motion(eval, document, item.owner, styles);
  bind_transition_sources(eval, document, styles, quality, eval.images);
  const auto to_owner = inverse(item.world_matrix); if (!to_owner) return;
  auto prepared = prepare_effect_fields(eval, document, styles, *to_owner);
  bind_slice_effects(eval, document, styles, item.path ? item.path->bounds : item.local_bounds, *to_owner);
  const auto* board = document.find_artboard(item.artboard_owner);
  bind_vignette_effects(eval, document, styles, item.path ? item.path->bounds : item.local_bounds, item.path, *to_owner, quality);
  bind_rain_drops_effects(eval, document, styles, item.path ? item.path->bounds : item.local_bounds, *to_owner,
      item.source, document.timeline(item.artboard_owner), quality);
  bind_speed_lines_effects(eval, document, styles, item.path ? item.path->bounds : item.local_bounds, *to_owner,
      board, document.timeline(item.artboard_owner).fps, quality);
  bind_lens_flare_effects(eval, document, styles, *to_owner, board, document.timeline(item.artboard_owner).fps);
  bind_halftone_effects(eval, document, styles, document.timeline(item.artboard_owner).fps, quality);
  bind_coordinate_space_effects(eval, document, styles, item.path ? item.path->bounds : item.local_bounds, *to_owner, quality, &item);
  const bool has_slice=std::ranges::any_of(styles,[](const auto& style) {
    return std::ranges::any_of(style.effects,[](const auto& effect) {
      return effect.type==EffectType::slice || effect.type==EffectType::coordinate_space || effect.type==EffectType::speed_lines ||
          effect.type==EffectType::lens_flare || effect.type==EffectType::rain_drops;
    });
  });
  if (prepared.empty() && !has_slice) return;
  update_appearance_visual_bounds(item);
  sample_effect_fields(prepared, transformed_bounds(item.visual_bounds, *to_owner), quality, temporal_phase, document,
      *to_owner, cache, eval.instance_placements.get());
}
void bind_effect_fields(const EvalContext& eval, const Document& document, EvaluatedPaintScope& scope, EvaluationQuality quality,
                         bool temporal_phase, EffectFieldMapCache* cache) {
  const auto* board = document.owning_artboard(scope.owner);
  // The owner's own artboard clock, not the first artboard's.
  const auto& timeline = board ? board->timeline : document.timeline();
  for(auto& style : scope.filters) for(auto& effect : style.effects) if(effect.type==EffectType::display)
    effect.display_seconds=eval.frame_of(document)/timeline.fps;
  bind_transition_sources(eval, document, scope.filters, quality, eval.images);
  auto prepared = prepare_effect_fields(eval, document, scope.filters, {});
  bind_slice_effects(eval, document, scope.filters, scope.input_bounds, {});
  bind_vignette_effects(eval, document, scope.filters,
      board && document.find_group(scope.owner) && document.find_group(scope.owner)->filter_layer ? Rect{0, 0, board->width, board->height} : scope.input_bounds, {}, {}, quality);
  bind_rain_drops_effects(eval, document, scope.filters, scope.input_bounds, {}, scope.owner, timeline, quality);
  bind_speed_lines_effects(eval, document, scope.filters, scope.input_bounds, {}, board, timeline.fps, quality);
  bind_lens_flare_effects(eval, document, scope.filters, {}, board, timeline.fps);
  bind_halftone_effects(eval, document, scope.filters, timeline.fps, quality);
  bind_coordinate_space_effects(eval, document, scope.filters, scope.input_bounds, {}, quality);
  scope.visual_bounds = scope.input_bounds;
  for (auto& style : scope.filters) scope.visual_bounds = bind_effect_input_bounds(scope.visual_bounds, style.effects, scope.input_bounds);
  sample_effect_fields(prepared, padded(scope.visual_bounds, 1.), quality, temporal_phase, document, {}, cache);
}
