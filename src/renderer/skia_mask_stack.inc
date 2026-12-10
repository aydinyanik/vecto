// A source is rendered once for all bindings in this owner-local raster. The
// evaluated source identity also participates in the existing whole-FX cache.
struct MaskSourceImage { std::shared_ptr<const core::EvaluatedScene> scene; core::AffineTransform offset; sk_sp<SkImage> image; };
std::vector<MaskSourceImage> mask_source_images;
sk_sp<SkImage> sampled_mask_input;
// Set by mask_stack: a contributing Mask uses Premultiplied content (PASS-001), and
// whether other contributing Masks do not (a mixed stack).
bool mask_stack_premultiplied{};
bool mask_stack_mixed{};
// An FX Graph node's wired Mask input (docs/features/fx-graph.md, section 14): the image
// and the node's own Mask settings. It joins the node's stack for its Placement after the
// Masks bound to the node, combined like one more Mask FX.
struct GraphMaskPort {
  core::Uuid effect;
  core::MaskSettings settings;
  sk_sp<SkImage> image;
};
std::optional<GraphMaskPort> graph_mask_port;
// Combines a Mask input's image into `previous` (null for the first Mask).
const auto graph_mask_coverage = [&](const sk_sp<SkImage>& previous, const core::MaskSettings& settings,
                                     const sk_sp<SkImage>& image) -> sk_sp<SkImage> {
  if (settings.strength <= 0) return previous;
  auto surface = target.makeSurface(working_surface_info(width, height));
  if (!surface) {
    ++metrics.effect_surface_failures;
    return previous;
  }
  ++metrics.effect_surface_allocations;
  const bool occluder = settings.placement == core::MaskPlacement::occluder;
  const int interpretation = mask_interpretation_mode(settings.interpretation);
  SkPaint paint;
  paint.setShader(mask_interpret(mask_image_shader(image), interpretation, occluder && settings.invert, occluder,
                                 SkRect::MakeWH(float(width), float(height))));
  paint.setBlendMode(SkBlendMode::kSrc);
  surface->getCanvas()->drawPaint(paint);
  if (settings.feather > 0) {
    const auto sharp = surface->makeImageSnapshot();
    surface->getCanvas()->clear(SK_ColorTRANSPARENT);
    SkPaint blur;
    const auto sigma = float(settings.feather * raster_scale);
    blur.setImageFilter(SkImageFilters::Blur(sigma, sigma, nullptr));
    surface->getCanvas()->drawImage(sharp, 0, 0, SkSamplingOptions{}, &blur);
  }
  // mask_combine reads the Mask's settings and its Opacity, which a Mask input does not have.
  core::EvaluatedEffect port;
  port.mask = settings;
  port.opacity = 1;
  const auto processed = surface->makeImageSnapshot();
  paint.setShader(mask_combine(previous, processed, port, bounds, raster_scale));
  paint.setBlendMode(SkBlendMode::kSrc);
  surface->getCanvas()->drawPaint(paint);
  return surface->makeImageSnapshot();
};
// `only` limits the stack to one binding: a Mask object's own coverage for display.
// `premultiplied_only` combines only the Masks with Premultiplied content; `ordinary_only` only
// the others.
const auto mask_stack = [&](core::MaskTarget kind, const core::Uuid& id,
                            core::MaskPlacement placement, const core::Uuid* only = nullptr,
                            bool premultiplied_only = false, bool ordinary_only = false) -> sk_sp<SkImage> {
  sk_sp<SkImage> combined;
  mask_stack_premultiplied = false;
  bool ordinary = false;
  for (const auto& mask_style : item.style_program) for (const auto& mask : mask_style.effects) {
    if (only && mask.effect != *only) continue;
    if (premultiplied_only && mask.type == core::EffectType::mask && !mask.mask.premultiplied) continue;
    if (ordinary_only && mask.type == core::EffectType::mask && mask.mask.premultiplied) continue;
    const bool occluder=placement==core::MaskPlacement::occluder;
    if(occluder && kind!=core::MaskTarget::effect) continue;
    if (mask.type != core::EffectType::mask || !mask.enabled || !core::has_effect_opacity(mask) || mask.mask.strength <= 0 ||
        !core::mask_targets(mask.mask.target, kind) || (kind != core::MaskTarget::object && mask.mask_target && mask.mask_target != id) ||
        (core::mask_targets(kind, core::MaskTarget::effect | core::MaskTarget::group) && mask.mask.placement != placement) ||
        // Object Masks apply at the output, except an FX Layer's, which limit its FX (contribution).
        (kind == core::MaskTarget::object && mask.tag == mask.effect &&
         (placement == core::MaskPlacement::contribution) != (mask.mask.placement == core::MaskPlacement::contribution)) ||
        (kind == core::MaskTarget::object && mask.tag != mask.effect && placement == core::MaskPlacement::contribution))
      continue;
    bool enabled = true;
    for (auto parent = mask.group; parent;) {
      const auto ancestor = std::ranges::find(mask_style.effects, *parent, &core::EvaluatedEffect::effect);
      if (ancestor == mask_style.effects.end() || !ancestor->enabled || !core::has_effect_opacity(*ancestor)) { enabled = false; break; }
      parent = ancestor->group;
    }
    if (!enabled) continue;
    const bool field = std::ranges::any_of(mask.parameter_maps, [](const auto& map) { return map.property == "mask.coverage"; });
    if (!mask.mask_scene && !field) continue; // None/unavailable is an explicit bypass.
    auto surface = target.makeSurface(working_surface_info(width, height));
    if (!surface) { ++metrics.effect_surface_failures; continue; }
    ++metrics.effect_surface_allocations;
    sk_sp<SkShader> coverage;
    if (field) coverage = mask_interpret(effect_parameter(mask, "mask.coverage", 1, bounds, raster_scale), 2,
        occluder && mask.mask.invert,occluder,SkRect::MakeWH(width,height));
    else {
      sk_sp<SkImage> source;
      for (const auto& cached : mask_source_images)
        if (cached.scene == mask.mask_scene && cached.offset == mask.mask_offset) { source = cached.image; break; }
      if (!source) {
        auto& canvas = *surface->getCanvas(); canvas.clear(SK_ColorTRANSPARENT);
        SkAutoCanvasRestore restore(&canvas, true);
        canvas.scale(float(raster_scale), float(raster_scale)); canvas.translate(float(-bounds.x), float(-bounds.y));
        const auto to_owner = core::inverse(item.world_matrix);
        if (!to_owner) continue;
        canvas.concat(sk_matrix(core::compose(*to_owner, mask.mask_offset)));
        core::CanvasProjection projection; projection.scale = 1; projection.device_scale = 1;
        const auto source_metrics = draw_evaluated_scene(canvas, *mask.mask_scene, width, height, {}, width, height, 1,
            nullptr, nullptr, nullptr, false, &projection);
        metrics.gpu_readbacks += source_metrics.gpu_readbacks;
        accumulate_quality_failures(metrics, source_metrics);
        metrics.effect_surface_allocations += source_metrics.effect_surface_allocations;
        metrics.effect_stages += source_metrics.effect_stages;
        metrics.largest_effect_surface_bytes = std::max(metrics.largest_effect_surface_bytes, source_metrics.largest_effect_surface_bytes);
        source = surface->makeImageSnapshot();
        // Four reusable rasters maximum, sharing the outer FX dimensions.
        if (mask_source_images.size() == 4) mask_source_images.erase(mask_source_images.begin());
        mask_source_images.push_back({mask.mask_scene, mask.mask_offset, source});
      }
      core::Rect frame;
      if(occluder && mask.mask.invert && mask.mask.interpretation!=core::MaskInterpretation::luminance)
        for(const auto& item:mask.mask_scene->items) frame=core::united(frame,item.visual_bounds);
      if(const auto inverse=core::inverse(item.world_matrix)) frame=core::transformed_bounds(frame,core::compose(*inverse,mask.mask_offset));
      const auto raster_frame=SkRect::MakeXYWH(float((frame.x-bounds.x)*raster_scale),float((frame.y-bounds.y)*raster_scale),float(frame.width*raster_scale),float(frame.height*raster_scale));
      const int interpretation = mask_interpretation_mode(mask.mask.interpretation);
      coverage = mask_interpret(mask_image_shader(source), interpretation, occluder && mask.mask.invert, occluder, raster_frame);
    }
    if (!coverage) continue;
    mask_stack_premultiplied = mask_stack_premultiplied || mask.mask.premultiplied;
    ordinary = ordinary || !mask.mask.premultiplied;
    SkPaint paint; paint.setShader(std::move(coverage)); paint.setBlendMode(SkBlendMode::kSrc);
    surface->getCanvas()->drawPaint(paint);
    // Mask FX process opaque grayscale coverage, before the final luminance
    // extraction. Color adjustments therefore affect Alpha masks as advertised.
    core::DrawItem program; program.owner = mask.effect; program.world_matrix = item.world_matrix;
    program.local_bounds = bounds; program.visual_bounds = core::transformed_bounds(bounds, item.world_matrix);
    core::EvaluatedStyleProgram processing; processing.definition = mask_style.definition;
    const auto descendant = [&](const core::EvaluatedEffect& candidate) {
      for (auto parent = candidate.group; parent;) {
        if (*parent == mask.effect) return true;
        const auto found = std::ranges::find(mask_style.effects, *parent, &core::EvaluatedEffect::effect);
        if (found == mask_style.effects.end()) break;
        parent = found->group;
      }
      return false;
    };
    for (const auto& fx : mask_style.effects) if (descendant(fx)) {
      auto child = fx; if (child.group == mask.effect) child.group.reset();
      processing.effects.push_back(std::move(child));
    }
    if (!processing.effects.empty()) {
      const bool sample_processing = std::ranges::any_of(processing.effects, [&](const auto& effect) {
        return sampling_effect_input(processing.definition, effect.effect);
      });
      program.style_program.push_back(std::move(processing));
      const auto scalar = surface->makeImageSnapshot();
      surface->getCanvas()->clear(SK_ColorTRANSPARENT);
      SkAutoCanvasRestore restore(surface->getCanvas(), true);
      surface->getCanvas()->scale(float(raster_scale), float(raster_scale));
      surface->getCanvas()->translate(float(-bounds.x), float(-bounds.y));
      const auto input = [&](SkCanvas& canvas) { canvas.drawImageRect(scalar, destination, SkSamplingOptions{}); };
      if (!draw_live_effect_item(*surface->getCanvas(), program, quality, metrics, true, input, {}, 0)) input(*surface->getCanvas());
      if (sample_processing) { sampled_mask_input = surface->makeImageSnapshot(); return {}; }
    }
    if (mask.mask.feather > 0) {
      const auto sharp = surface->makeImageSnapshot(); surface->getCanvas()->clear(SK_ColorTRANSPARENT);
      SkPaint blur;
      blur.setImageFilter(SkImageFilters::Blur(float(mask.mask.feather * raster_scale), float(mask.mask.feather * raster_scale), nullptr));
      surface->getCanvas()->drawImage(sharp, 0, 0, SkSamplingOptions{}, &blur);
    }
    const auto processed = surface->makeImageSnapshot();
    paint.setShader(mask_combine(combined, processed, mask, bounds, raster_scale)); paint.setBlendMode(SkBlendMode::kSrc);
    surface->getCanvas()->drawPaint(paint); combined = surface->makeImageSnapshot();
  }
  if (graph_mask_port && !only && kind == core::MaskTarget::effect && id == graph_mask_port->effect &&
      placement == graph_mask_port->settings.placement)
    combined = graph_mask_coverage(combined, graph_mask_port->settings, graph_mask_port->image);
  mask_stack_mixed = mask_stack_premultiplied && ordinary;
  return combined;
};
// Mask mode: one Mask's coverage, or (combined) its target's whole stack once.
const auto display_mask_stacks = [&](SkSurface& surface) {
  std::vector<const core::EvaluatedEffect*> displayed;
  for (const auto& style : item.style_program) for (const auto& mask : style.effects) {
    if (mask.mask_display == core::MaskDisplay::none) continue;
    if (mask.mask_display_combined && std::ranges::any_of(displayed, [&](const auto* shown) {
          return shown->mask.target == mask.mask.target && shown->mask_target == mask.mask_target &&
                 shown->mask.placement == mask.mask.placement;
        })) continue;
    displayed.push_back(&mask);
    // ID Colors: a Cryptomatte Mask's layer in its ID colors (matted objects at full strength)
    // replaces the masked result, so every object stays visible for picking.
    if (mask.mask_display == core::MaskDisplay::id_colors && mask.mask_display_scene) {
      const auto to_owner = core::inverse(item.world_matrix);
      auto layer = target.makeSurface(working_surface_info(width, height));
      if (!to_owner || !layer) continue;
      auto& canvas = *layer->getCanvas();
      canvas.clear(SK_ColorTRANSPARENT);
      canvas.scale(float(raster_scale), float(raster_scale));
      canvas.translate(float(-bounds.x), float(-bounds.y));
      canvas.concat(sk_matrix(core::compose(*to_owner, mask.mask_offset)));
      core::CanvasProjection projection;
      projection.scale = 1;
      projection.device_scale = 1;
      const auto drawn = draw_evaluated_scene(canvas, *mask.mask_display_scene, width, height, {}, width, height, 1,
                                 nullptr, nullptr, nullptr, false, &projection);
      accumulate_quality_failures(metrics, drawn);
      SkPaint paint;
      paint.setBlendMode(SkBlendMode::kSrc);
      surface.getCanvas()->drawImage(layer->makeImageSnapshot(), 0, 0, SkSamplingOptions{}, &paint);
      continue;
    }
    if (const auto coverage = mask_stack(mask.mask.target, mask.mask_target.value_or(core::Uuid{}),
                                         mask.mask.placement, mask.mask_display_combined ? nullptr : &mask.effect))
      display_mask_coverage(surface, coverage, mask.mask_display);
  }
};
