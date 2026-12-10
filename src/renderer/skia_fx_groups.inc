// Keep independent contributions separate from the visible source. Replacing the
// source places it over preceding branches without baking or discarding them.
// Each active scope retains two snapshots; siblings release intermediates as
// they finish. No persistent per-group cache or interactive readback is needed.
const auto compose_group = [&](SkSurface& surface, const sk_sp<SkImage>& input,
                               const sk_sp<SkImage>& output,
                               const core::EvaluatedEffect& group, bool replace) {
  auto& canvas = *surface.getCanvas();
  canvas.clear(SK_ColorTRANSPARENT);
  if (!replace && input) canvas.drawImage(input, 0, 0);
  SkPaint blend;
  if (!replace) apply_blend_mode(blend, group.blend_mode);
  canvas.drawImage(output, 0, 0, SkSamplingOptions{}, &blend);
  if (group.group_opacity < 1.0) {
    const auto completed = surface.makeImageSnapshot();
    canvas.clear(SK_ColorTRANSPARENT);
    SkPaint weight;
    weight.setAlphaf(static_cast<float>(1.0 - group.group_opacity));
    if (input) canvas.drawImage(input, 0, 0, SkSamplingOptions{}, &weight);
    weight.setAlphaf(static_cast<float>(group.group_opacity));
    weight.setBlendMode(SkBlendMode::kPlus);
    canvas.drawImage(completed, 0, 0, SkSamplingOptions{}, &weight);
  }
  apply_effect_opacity(surface, input, group, bounds, raster_scale);
};
// A repeating group (core/fx_repeat.hpp) runs its body once per pass on `current`:
// Accumulate continues from the previous pass, From Source restarts from the group
// input. Keep All layers every pass into one retained surface; Last Only keeps
// `current`. Independent From Source passes are rendered once per Step turn.
core::EvaluatedEffect pass_scratch;
sk_sp<SkImage> branch_capture;
const bool capturing_branch = std::ranges::any_of(style.effects, [](const auto& effect) { return effect.branch_output; });
const auto repeat_group = [&](auto&& self, const core::EvaluatedEffect& group, const core::FxPass& outer) -> bool {
  const auto passes = core::fx_repeat_passes(group);
  const auto& repeat = group.repeat;
  const auto loop_input = current->makeImageSnapshot();
  const auto loop_source = stage_surfaces.hold(current);
  const bool keep_all = repeat.output == core::RepeatOutput::all;
  const bool from_source = repeat.mode == core::RepeatMode::from_source;
  const bool behind = repeat.draw_order == core::RepeatDrawOrder::last_behind;
  const auto period = !capturing_branch && from_source && !core::fx_group_pass_dependent(style.effects, group.effect)
      ? core::fx_step_period(style.effects, group.effect) : passes;
  sk_sp<SkSurface> kept;
  if (keep_all) {
    kept = target.makeSurface(working_surface_info(width, height));
    if (!kept) { ++metrics.effect_surface_failures; return false; }
    ++metrics.effect_surface_allocations;
    kept->getCanvas()->clear(SK_ColorTRANSPARENT);
    if (repeat.include_source && !behind) kept->getCanvas()->drawImage(loop_input, 0, 0);
  }
  std::vector<sk_sp<SkImage>> turns;
  bool processed{};
  // From Source + Last Only depends only on the last pass.
  for (auto index = from_source && !keep_all ? passes - 1 : 0U; index < passes; ++index) {
    sk_sp<SkImage> output = index >= period && index % period < turns.size() ? turns[index % period] : nullptr;
    if (!output) {
      if (from_source && index > 0) {
        current->getCanvas()->clear(SK_ColorTRANSPARENT);
        current->getCanvas()->drawImage(loop_input, 0, 0);
      }
      // The pass reads its input to the end (parent_input): its stages must not draw into it.
      const auto pass_input = stage_surfaces.hold(current);
      processed = self(self, group.effect, current->makeImageSnapshot(), core::enter_fx_pass(outer, index, passes)) || processed;
      if (input_sample_reached) return true;
      output = current->makeImageSnapshot();
      if (from_source && index < period) turns.push_back(output);
    }
    if (!kept) continue;
    SkPaint layer;
    if (behind) layer.setBlendMode(SkBlendMode::kDstOver);
    kept->getCanvas()->drawImage(output, 0, 0, SkSamplingOptions{}, &layer);
  }
  if (kept) {
    if (repeat.include_source && behind) kept->getCanvas()->drawImage(loop_input, 0, 0);
    current = std::move(kept);
  }
  return processed;
};
const auto process_scope = [&](auto&& self, std::optional<core::Uuid> parent,
                               const sk_sp<SkImage>& parent_input, const core::FxPass& pass) -> bool {
auto source_result = parent_input;
sk_sp<SkImage> independent_branches, analysis_input;
bool processed_scope{};
const auto present_source = [&] {
  if (!independent_branches) return;
  auto& canvas = *current->getCanvas();
  canvas.clear(SK_ColorTRANSPARENT);
  canvas.drawImage(independent_branches, 0, 0);
  canvas.drawImage(source_result, 0, 0);
};
const auto children = core::fx_scope_children(style.effects, parent, pass);
for (std::size_t child_index = 0; child_index < children.size(); ++child_index) {
  const auto* child = children[child_index];
  const auto& effect = *child;
  // Stage prefix (skia_effect_cache.inc): the top-level FX before `resume` are in the kept
  // picture `current` starts from; the picture before `capture_at` is kept.
  if (!parent && !pass.path) {
    const auto at = static_cast<std::size_t>(child - style.effects.data());
    if (at < stage_prefix.resume) continue;
    if (stage_prefix.capture_at && at == stage_prefix.capture_at) stage_prefix.capture = current->makeImageSnapshot();
  }
  if (sampling_effect_input(style.definition, effect.effect)) {
    apply_mask_image(*current, mask_stack(core::MaskTarget::effect, effect.effect, core::MaskPlacement::input));
    input_sample_reached = true;
    return true;
  }
  if (effect.type == core::EffectType::mask) continue;
  // An FX Graph composes like a group; its body is the compiled graph (fx_graph_schedule).
  if (effect.type != core::EffectType::group && effect.type != core::EffectType::fx_graph) {
    if (effect.branch_uncomposited || feeds_dirt(effect.effect)) {
      const auto input = current->makeImageSnapshot(); effect_pass = pass.path;
      auto raw = pass.path ? core::pass_view(effect, pass.path, pass_scratch) : effect;
      raw.blend_mode = core::BlendMode::normal; raw.opacity = 1; raw.effect_only = true;
      std::erase_if(raw.parameter_maps, [](const auto& map) { return map.property == "opacity"; });
      if (raw.enabled && !raw.baked_bypass) apply_stage(raw, raw.type == core::EffectType::delta_keyer ? analysis_input : nullptr);
      if (effect.branch_uncomposited) branch_capture = current->makeImageSnapshot();
      keep_dirt_stage(effect.effect, current->makeImageSnapshot());
      current->getCanvas()->clear(SK_ColorTRANSPARENT); current->getCanvas()->drawImage(input, 0, 0);
    }
    if (!effect_is_active(effect)) { if (effect.branch_output && !effect.branch_uncomposited) branch_capture = current->makeImageSnapshot(); if (effect.enabled) analysis_input.reset(); continue; }
    const auto& sampled = pass.path ? core::pass_view(effect, pass.path, pass_scratch) : effect;
    effect_pass = pass.path;
    if (sampled.type == core::EffectType::video_denoise && sampled.video_denoise.apply_to == core::VideoDenoiseApplyTo::key_only &&
        !sampled.video_denoise.show_difference) {
      analysis_input.reset();
      const core::EvaluatedEffect* next_enabled = nullptr;
      for (std::size_t i = child_index + 1; i < children.size(); ++i)
        if (children[i]->enabled) { next_enabled = children[i]; break; }
      if (next_enabled && next_enabled->type == core::EffectType::delta_keyer && (sampled.video_denoise.strength > 0 || !sampled.parameter_maps.empty())) {
        const auto color = current->makeImageSnapshot();
        apply_stage(sampled); // Normal blend, Fields, masks and opacity affect analysis once.
        analysis_input = current->makeImageSnapshot();
        current->getCanvas()->clear(SK_ColorTRANSPARENT); current->getCanvas()->drawImage(color, 0, 0);
      }
      continue;
    }
    apply_stage(sampled, sampled.type == core::EffectType::delta_keyer ? analysis_input : nullptr);
    if (effect.branch_output && !effect.branch_uncomposited) branch_capture = current->makeImageSnapshot();
    analysis_input.reset();
    processed_scope = true;
    // Ordinary sequential FX consume the combined image at this point.
    source_result = current->makeImageSnapshot();
    independent_branches.reset();
    continue;
  }
  if (effect.enabled) analysis_input.reset(); // An enabled nested scope breaks adjacency.
  const bool replace = effect.group_composition == core::EffectGroupComposition::replace;
  const bool source_input = effect.group_input != core::EffectGroupInput::previous_result;
  const bool capture_output = effect.branch_output;
  // A group feeding a Lens Flare's dirt runs even at 0 %; it then leaves no other trace.
  const bool dirt_group = feeds_dirt(effect.effect);
  const bool invisible_group = !core::has_effect_opacity(effect) || effect.group_opacity <= 0.0;
  if (!effect.enabled || effect.baked_bypass || (!effect.branch_uncomposited && !dirt_group && invisible_group)) {
    if (capture_output) branch_capture = effect.group_input == core::EffectGroupInput::parent_input ? parent_input :
        effect.group_input == core::EffectGroupInput::object_original ? original : current->makeImageSnapshot();
    if (dirt_group) keep_dirt_stage(effect.effect, effect.group_input == core::EffectGroupInput::parent_input ? parent_input :
        effect.group_input == core::EffectGroupInput::object_original ? original : current->makeImageSnapshot());
    // Bypass restores the source at its stack position without moving the
    // independent branches in front of it.
    if (replace && source_input) present_source();
    continue;
  }
  const auto accumulated = current->makeImageSnapshot();
  auto branch = target.makeSurface(working_surface_info(width, height));
  if (!branch) { ++metrics.effect_surface_failures; continue; }
  ++metrics.effect_surface_allocations;
  branch->getCanvas()->clear(SK_ColorTRANSPARENT);
  const auto branch_input = effect.group_input == core::EffectGroupInput::parent_input ? parent_input :
      effect.group_input == core::EffectGroupInput::object_original ? original : accumulated;
  branch->getCanvas()->drawImage(branch_input, 0, 0);
  auto saved = std::move(current);
  current = std::move(branch);
  const auto input_mask = mask_stack(core::MaskTarget::group, effect.effect, core::MaskPlacement::input);
  apply_mask_image(*current, input_mask);
  // An object's own graph keeps the results of unchanged branches (procedural-materials.md
  // 4.3); Style FX Graphs read their changing input everywhere.
  std::optional<FxBranchReuse> branch_reuse;
  if (effect.type == core::EffectType::fx_graph && effect.fx_graph &&
      (style.definition == item.owner || style.definition == item.source))
    branch_reuse.emplace(FxBranchFrame{style.definition, bounds, raster_scale, width, height, quality},
                         *effect.fx_graph, style.effects);
  const bool processed = effect.type == core::EffectType::fx_graph
      ? effect.fx_graph && run_fx_graph(effect, *effect.fx_graph, style.effects, current, original, stage_surfaces,
                                        width, height, metrics, graph_stages, branch_reuse ? &*branch_reuse : nullptr)
      : core::fx_group_repeats(effect) ? repeat_group(self, effect, pass) :
      self(self, effect.effect, current->makeImageSnapshot(), pass);
  if (input_sample_reached) return true;
  const auto output_mask = mask_stack(core::MaskTarget::group, effect.effect, core::MaskPlacement::output);
  // A Mask object on the group limits where the group's composed result shows.
  const auto contribution_mask = mask_stack(core::MaskTarget::group, effect.effect, core::MaskPlacement::contribution);
  if (!capture_output && !dirt_group && !processed && !input_mask && !output_mask && !contribution_mask) {
    current = std::move(saved);
    if (replace && source_input) present_source();
    continue;
  }
  apply_mask_image(*current, output_mask);
  if (dirt_group) {
    if (contribution_mask) {
      auto limited = target.makeSurface(working_surface_info(width,height));
      if (!limited) { ++metrics.effect_surface_failures; return false; }
      ++metrics.effect_surface_allocations;
      limited->getCanvas()->clear(SK_ColorTRANSPARENT);
      limited->getCanvas()->drawImage(current->makeImageSnapshot(),0,0);
      apply_mask_image(*limited,contribution_mask,branch_input);
      keep_dirt_stage(effect.effect,limited->makeImageSnapshot());
    } else {
      keep_dirt_stage(effect.effect,current->makeImageSnapshot());
    }
    if (invisible_group && !capture_output) {
      current = std::move(saved);
      if (replace && source_input) present_source();
      continue;
    }
  }
  if (capture_output) {
    auto capture = target.makeSurface(working_surface_info(width,height));
    if (!capture) { ++metrics.effect_surface_failures; return false; }
    ++metrics.effect_surface_allocations;
    if (effect.branch_uncomposited) { capture->getCanvas()->clear(SK_ColorTRANSPARENT); capture->getCanvas()->drawImage(current->makeImageSnapshot(),0,0); }
    else compose_group(*capture,branch_input,current->makeImageSnapshot(),effect,true);
    apply_mask_image(*capture,contribution_mask,branch_input);
    branch_capture = capture->makeImageSnapshot();
  }
  const auto output = current->makeImageSnapshot();
  const auto& unaffected = replace && source_input ? source_result : accumulated;
  compose_group(*current, unaffected, output, effect, replace);
  apply_mask_image(*current, contribution_mask, unaffected);
  if (!source_input) {
    // Previous result explicitly processes the combined image. Its dependencies
    // are now part of this result, not independent images to composite again.
    source_result = current->makeImageSnapshot();
    independent_branches.reset();
  } else if (replace) {
    source_result = current->makeImageSnapshot();
    present_source();
  } else {
    // Preserve branch-only RGBA and its blend/opacity, excluding the source copy.
    compose_group(*saved, independent_branches, output, effect, false);
    independent_branches = saved->makeImageSnapshot();
  }
  ++metrics.effect_stages;
  processed_scope = true;
}
return processed_scope;
};
if (stage_prefix.image) {
  current->getCanvas()->clear(SK_ColorTRANSPARENT);
  current->getCanvas()->drawImage(stage_prefix.image, 0, 0);
}
process_scope(process_scope, std::nullopt, original, core::FxPass{});
if (capturing_branch) {
  current->getCanvas()->clear(SK_ColorTRANSPARENT);
  if (branch_capture) current->getCanvas()->drawImage(branch_capture,0,0);
}
if (input_sample_reached) break;
