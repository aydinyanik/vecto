prepare_growth_parameters(*next, effect, quality, metrics);
if (effect.type == core::EffectType::fx_reference) {
  if (!draw_fx_reference(*next, effect, item.world_matrix, bounds, raster_scale, metrics)) continue;
} else if (core::is_ocio_effect(effect.type)) {
  sk_sp<SkShader> shader;
  try { shader = ocio_effect_shader(effect.type, effect.ocio, stage_input); }
  catch (const std::exception&) { ++metrics.effect_surface_failures; continue; }
  if (!shader) { ++metrics.effect_surface_failures; continue; }
  SkPaint paint; paint.setShader(shader); next->getCanvas()->drawPaint(paint);
} else if (effect.type == core::EffectType::hsv_curves) {
  std::array<sk_sp<SkShader>, 7> parameters;
  const auto amounts = core::hsv_curve_amounts(effect.hsv);
  for (std::size_t i = 0; i < parameters.size(); ++i)
    parameters[i] = effect_parameter(effect, core::kHsvCurveFieldTargets[i],
        i < amounts.size() ? amounts[i] : effect.hsv.hue_range_shift, bounds, raster_scale);
  const auto shader = hsv_curves_shader(effect, stage_input, parameters);
  if (!shader) { ++metrics.effect_surface_failures; continue; }
  SkPaint paint; paint.setShader(shader); next->getCanvas()->drawPaint(paint);
} else if (effect.type == core::EffectType::vignette) {
  const auto shader = vignette_shader(*next, effect, bounds, raster_scale, stage_input, metrics);
  if (!shader) { ++metrics.effect_surface_failures; continue; }
  SkPaint paint; paint.setShader(shader); next->getCanvas()->drawPaint(paint);
} else if (effect.type == core::EffectType::sdf_blend) {
  if (!draw_sdf_blend_effect(*next, effect, bounds, raster_scale, stage_input, scope_sources, metrics)) {
    ++metrics.effect_surface_failures; continue;
  }
} else if (effect.type == core::EffectType::kuwahara) {
  const auto shader = kuwahara_shader(*next, effect, bounds, raster_scale, quality, stage_input, metrics);
  if (!shader) { ++metrics.effect_surface_failures; continue; }
  SkPaint paint; paint.setShader(shader); next->getCanvas()->drawPaint(paint);
} else if (effect.type == core::EffectType::display) {
  const auto shader=display_shader(effect,bounds,raster_scale,stage_input);
  if(!shader) { ++metrics.effect_surface_failures; continue; }
  SkPaint paint; paint.setShader(shader); next->getCanvas()->drawPaint(paint);
} else if (effect.type == core::EffectType::ink_lines) {
  const auto shader = ink_lines_shader(*next, effect, bounds, raster_scale, quality, stage_input, metrics);
  if (!shader) { ++metrics.effect_surface_failures; continue; }
  SkPaint paint; paint.setShader(shader);
  draw_paint_in_bands(*next->getCanvas(), paint, width, height, "ink_lines.output");
} else if (effect.type == core::EffectType::deflicker) {
  const auto shader = deflicker_shader(*next, item, effect, bounds, raster_scale, quality, stage_input, metrics);
  if (!shader) { ++metrics.effect_surface_failures; continue; }
  SkPaint paint; paint.setShader(shader); next->getCanvas()->drawPaint(paint);
} else if (effect.type == core::EffectType::nan_cleanup) {
  const auto shader = nan_cleanup_shader(*next, item, effect, bounds, raster_scale, quality, stage_input, metrics);
  if (!shader) { ++metrics.effect_surface_failures; continue; }
  SkPaint paint; paint.setBlendMode(SkBlendMode::kSrc); paint.setShader(shader); next->getCanvas()->drawPaint(paint);
} else if (effect.type == core::EffectType::crosshatch) {
  const auto shader = crosshatch_shader(*next, effect, bounds, raster_scale, quality, stage_input, metrics);
  if (!shader) { ++metrics.effect_surface_failures; continue; }
  SkPaint paint; paint.setShader(shader);
  draw_paint_in_bands(*next->getCanvas(), paint, width, height, "crosshatch.output");
} else if (effect.type == core::EffectType::high_pass) {
  const auto shader = high_pass_shader(*next, effect, bounds, raster_scale, quality, stage_input, metrics);
  if (!shader) { ++metrics.effect_surface_failures; continue; }
  SkPaint paint; paint.setShader(shader); next->getCanvas()->drawPaint(paint);
} else if (effect.type == core::EffectType::video_denoise) {
  const auto shader = video_denoise_shader(*next, item, effect, bounds, raster_scale, quality, stage_input, metrics, effect_pass);
  if (!shader) { ++metrics.effect_surface_failures; continue; }
  SkPaint paint; paint.setShader(shader); next->getCanvas()->drawPaint(paint);
} else if (effect.type == core::EffectType::compression_cleanup) {
  const auto shader = compression_cleanup_shader(*next, effect, bounds, raster_scale,
      compression_grid(item, source_bounds), stage_input, metrics);
  if (!shader) { ++metrics.effect_surface_failures; continue; }
  SkPaint paint; paint.setShader(shader); next->getCanvas()->drawPaint(paint);
} else if (effect.type == core::EffectType::round_corners) {
  const auto shader = round_corners_shader(*next, effect, bounds, raster_scale, quality, stage_input, metrics);
  if (!shader) { ++metrics.effect_surface_failures; continue; }
  SkPaint paint; paint.setShader(shader); next->getCanvas()->drawPaint(paint);
} else if (effect.type == core::EffectType::stroke) {
  const auto shader = stroke_fx_shader(*next, effect, bounds, source_bounds, raster_scale, quality, stage_input, metrics);
  if (!shader) { ++metrics.effect_surface_failures; continue; }
  SkPaint paint; paint.setBlendMode(SkBlendMode::kSrc); paint.setShader(shader); next->getCanvas()->drawPaint(paint);
} else if (effect.type == core::EffectType::distance) {
  const auto shader = distance_fx_shader(*next, effect, bounds, raster_scale, quality, stage_input, metrics);
  if (!shader) { ++metrics.effect_surface_failures; continue; }
  SkPaint paint; paint.setBlendMode(SkBlendMode::kSrc); paint.setShader(shader); next->getCanvas()->drawPaint(paint);
} else if (effect.type == core::EffectType::ambient_occlusion) {
  const auto shader = ambient_occlusion_fx_shader(*next, effect, bounds, raster_scale, quality, stage_input, metrics);
  if (!shader) { ++metrics.effect_surface_failures; continue; }
  SkPaint paint; paint.setBlendMode(SkBlendMode::kSrc); paint.setShader(shader); next->getCanvas()->drawPaint(paint);
} else if (effect.type == core::EffectType::curvature) {
  const auto shader = curvature_fx_shader(*next, effect, bounds, raster_scale, quality, stage_input, metrics);
  if (!shader) { ++metrics.effect_surface_failures; continue; }
  SkPaint paint; paint.setBlendMode(SkBlendMode::kSrc); paint.setShader(shader); next->getCanvas()->drawPaint(paint);
} else if (effect.type == core::EffectType::flood_fill) {
  const auto shader = flood_fill_shader(*next, effect, bounds, raster_scale, context.wrap, stage_input, metrics);
  if (!shader) { ++metrics.effect_surface_failures; continue; }
  SkPaint paint; paint.setBlendMode(SkBlendMode::kSrc); paint.setShader(shader); next->getCanvas()->drawPaint(paint);
} else if (effect.type == core::EffectType::sharpen) {
  const auto shader = sharpen_shader(*next, effect, bounds, raster_scale, quality, stage_input, metrics);
  if (!shader) { ++metrics.effect_surface_failures; continue; }
  SkPaint paint; paint.setShader(shader); next->getCanvas()->drawPaint(paint);
} else if (effect.type == core::EffectType::remove_small_details) {
  const auto shader=remove_small_details_shader(*next,effect,bounds,raster_scale,stage_input,metrics);
  if (!shader) { ++metrics.effect_surface_failures; continue; }
  SkPaint paint; paint.setShader(shader); next->getCanvas()->drawPaint(paint);
} else if (effect.type == core::EffectType::color_simplify) {
  const auto shader=color_simplify_shader(*next,effect,bounds,raster_scale,quality,stage_input,metrics);
  if (!shader) { ++metrics.effect_surface_failures; continue; }
  SkPaint paint; paint.setShader(shader);
  draw_paint_in_bands(*next->getCanvas(), paint, width, height, "color_simplify.output");
} else if (effect.type == core::EffectType::edge_smoothing) {
  const auto shader = edge_smoothing_shader(*next, effect, bounds, raster_scale, quality, stage_input, metrics,
      edge_smoothing_grid(item));
  if (!shader) { ++metrics.effect_surface_failures; continue; }
  SkPaint paint; paint.setShader(shader); next->getCanvas()->drawPaint(paint);
} else if (effect.type == core::EffectType::exponential_glow) {
  const auto shader=exponential_glow_shader(*next,effect,bounds,raster_scale,stage_input,metrics);
  if (!shader) {++metrics.effect_surface_failures;continue;}
  SkPaint paint;paint.setShader(shader);next->getCanvas()->drawPaint(paint);
} else if (effect.type == core::EffectType::bloom) {
  const auto shader=bloom_shader(*next,effect,bounds,raster_scale,quality,stage_input,metrics);
  if (!shader) {++metrics.effect_surface_failures;continue;}
  SkPaint paint;paint.setShader(shader);next->getCanvas()->drawPaint(paint);
} else if (effect.type == core::EffectType::halation) {
  const auto shader=halation_shader(*next,effect,bounds,raster_scale,quality,stage_input,metrics);
  if (!shader) {++metrics.effect_surface_failures;continue;}
  SkPaint paint;paint.setShader(shader);next->getCanvas()->drawPaint(paint);
} else if (effect.type == core::EffectType::streaks) {
  if(!draw_streaks(*next,effect,bounds,raster_scale,quality,stage_input,metrics)) {++metrics.effect_surface_failures;continue;}
} else if(effect.type==core::EffectType::light_rays) {
  const auto blockers=mask_stack(core::MaskTarget::effect,effect.effect,core::MaskPlacement::occluder);
  const auto source=effect.projected_source_bounds.empty()?source_bounds:effect.projected_source_bounds;
  const auto shader=light_rays_shader(*next,effect,bounds,source,raster_scale,quality,stage_input,blockers,metrics);
  if(!shader) {++metrics.effect_surface_failures;continue;}SkPaint paint;paint.setShader(shader);next->getCanvas()->drawPaint(paint);
} else if (core::grid_simulation_live(effect)) {
  if (!draw_reaction_diffusion_live(*next, item, effect, stage_input, bounds, raster_scale, metrics)) {
    ++metrics.effect_surface_failures;
    continue;
  }
} else if (effect.type == core::EffectType::datamosh || effect.type == core::EffectType::organic_flow ||
    effect.type == core::EffectType::ink_bleed || core::is_grid_simulation(effect.type)) {
  const auto pending = [](const core::DrawItem& input) { return input.image_pending; };
  const bool inexact = item.image_pending ||
      (item.filter_input && std::ranges::any_of(item.filter_input->items.view(), pending));
  if (!draw_datamosh_stage(*next, effect, stage_input, inexact, bounds, raster_scale, quality, metrics)) {
    ++metrics.effect_surface_failures; continue;
  }
} else if (effect.type == core::EffectType::temporal_shift) {
  if (!draw_temporal_shift_stage(*next, effect, stage_input, bounds, raster_scale, quality, metrics)) {
    ++metrics.effect_surface_failures; continue;
  }
} else if (effect.type == core::EffectType::erode_dilate) {
  if (!draw_morphology_effect(*next, effect, bounds, raster_scale, stage_input, metrics)) {
    ++metrics.effect_surface_failures; continue;
  }
} else if (effect.type == core::EffectType::corner_pin) {
  const EffectRaster shared{bounds, raster_scale, width, height};  // input and output share the raster
  const auto shader = corner_pin_shader(effect, shared, shared, source_bounds, stage_input);
  if (!shader) { ++metrics.effect_surface_failures; continue; }
  SkPaint paint; paint.setShader(shader);
  next->getCanvas()->drawRect(SkRect::MakeWH(float(width),float(height)),paint);
} else if (effect.type == core::EffectType::lens_distortion) {
  const auto shader = lens_distortion_shader(effect, bounds, source_bounds, raster_scale, quality, stage_input);
  if (!shader) { ++metrics.effect_surface_failures; continue; }
  SkPaint paint; paint.setShader(shader); next->getCanvas()->drawPaint(paint);
} else if (effect.type == core::EffectType::swirl) {
  const auto shader = swirl_shader(effect, bounds, source_bounds, raster_scale, quality, stage_input);
  if (!shader) { ++metrics.effect_surface_failures; continue; }
  SkPaint paint; paint.setShader(shader); next->getCanvas()->drawPaint(paint);
} else if (effect.type == core::EffectType::transform) {
  const auto shader = transform_effect_shader(effect, bounds, source_bounds, raster_scale, stage_input);
  if (!shader) { ++metrics.effect_surface_failures; continue; }
  SkPaint paint; paint.setShader(shader);
  next->getCanvas()->drawRect(SkRect::MakeWH(float(width),float(height)),paint);
} else if (effect.type == core::EffectType::contour_lines) {
  const auto shader=contour_lines_shader(*next,effect,bounds,raster_scale,stage_input,metrics);
  if(!shader) {++metrics.effect_surface_failures;continue;}
  SkPaint paint;paint.setShader(shader);
  next->getCanvas()->drawRect(SkRect::MakeWH(float(width),float(height)),paint);
} else if (effect.type == core::EffectType::normal_map) {
  const auto shader = normal_map_shader(*next, effect, raster_scale, stage_input, metrics);
  if (!shader) { ++metrics.effect_surface_failures; continue; }
  SkPaint paint; paint.setShader(shader);
  next->getCanvas()->drawRect(SkRect::MakeWH(float(width),float(height)),paint);
} else if (effect.type == core::EffectType::focus_blur) {
  if (!draw_focus_blur(*next, effect, item.owner, item.world_matrix, bounds, source_bounds, raster_scale, quality, stage_input, metrics,
                       graph_side_image(effect, graph_sides, "focus_blur.aperture_source").image)) {
    ++metrics.effect_surface_failures; continue;
  }
} else if (effect.type == core::EffectType::texture_blend) {
  const auto shader = procedural_texture_shader(*next, effect, bounds, source_bounds,
      raster_scale, quality, stage_input, metrics, {},
      graph_side_image(effect, graph_sides, core::texture_source_property(effect.type)));
  if (!shader) {
    ++metrics.effect_surface_failures;
    continue;
  }
  SkPaint paint;
  paint.setShader(shader);
  next->getCanvas()->drawPaint(paint);
} else if (effect.type == core::EffectType::st_map) {
  const auto shader = st_map_shader(*next, effect, bounds, source_bounds, raster_scale, quality, stage_input, metrics,
                                    graph_side_image(effect, graph_sides, "st_map.source_object"));
  if (!shader) {++metrics.effect_surface_failures;continue;}
  SkPaint paint;paint.setShader(shader);next->getCanvas()->drawPaint(paint);
} else if (effect.type == core::EffectType::surface_map) {
  auto source=effect.surface_map.source==core::SurfaceMapSource::artwork_behind
      ? capture_chromatic_backdrop(target,bounds,raster_scale,metrics,core::surface_map_sampling_bounds(effect,source_bounds)) : nullptr;
  // Clamp: a windowed raster holds only part of the artwork, and the raster's padded
  // edge is transparent wherever the artwork really ends.
  if (source && reached_artwork) {
    source=SkShaders::Blend(SkBlendMode::kSrcOver,std::move(source),
        reached_artwork->makeShader(SkTileMode::kClamp,SkTileMode::kClamp,SkSamplingOptions(SkFilterMode::kLinear)));
  }
  // The latest Rain Drops before this FX frosts what it sees, even across style tags.
  if (source) {
    const core::EvaluatedEffect* rain=nullptr;
    bool reached=false;
    for (const auto& program:item.style_program) {
      for (const auto& earlier:program.effects) {
        if (&earlier==&effect) {reached=true;break;}
        if (effect.fx_graph_input && effect.group==earlier.effect) {
          // An FX Graph member: only the nodes feeding it count (fx-graph.md, section 16).
          for (const auto& step:effect.fx_graph_input->steps)
            if (const auto* fed=core::fx_graph_step_effect(program.effects,step);
                fed && fed->type==core::EffectType::rain_drops && fed->enabled) rain=fed;
          reached=true;
          break;
        }
        if (earlier.type==core::EffectType::rain_drops && earlier.enabled) rain=&earlier;
      }
      if (reached) break;
    }
    if (rain) source=rain_drops_frosted_backdrop(*next,source,*rain,bounds,raster_scale,metrics);
  }
  const auto shader = surface_map_shader(*next, effect, bounds, source_bounds, raster_scale, quality, stage_input, source,
                                         metrics, graph_sides);
  if (!shader) {++metrics.effect_surface_failures;continue;}
  SkPaint paint;paint.setShader(shader);next->getCanvas()->drawRect(SkRect::MakeWH(float(width),float(height)),paint);
} else if (effect.type == core::EffectType::light_wrap) {
  const auto behind=core::effect_reads_backdrop(effect)
      ? capture_chromatic_backdrop(target,bounds,raster_scale,metrics,core::light_wrap_sampling_bounds(effect,bounds)) : nullptr;
  const auto shader = light_wrap_shader(*next, effect, bounds, raster_scale, quality, item.world_matrix, stage_input, behind,
                                        metrics, graph_side_image(effect, graph_sides, "light_wrap.source_object"));
  if (!shader) {++metrics.effect_surface_failures;continue;}
  SkPaint paint;paint.setShader(shader);next->getCanvas()->drawPaint(paint);
} else if (effect.type == core::EffectType::seamless_blend) {
  const auto behind=core::effect_reads_backdrop(effect)
      ? capture_chromatic_backdrop(target,bounds,raster_scale,metrics,core::seamless_blend_sampling_bounds(bounds)) : nullptr;
  const auto shader=seamless_blend_shader(*next,effect,bounds,raster_scale,quality,stage_input,behind,metrics);
  if (!shader) {++metrics.effect_surface_failures;continue;}
  SkPaint paint;paint.setShader(shader);next->getCanvas()->drawPaint(paint);
} else if (effect.type == core::EffectType::speed_lines) {
  if (!draw_speed_lines_stage(*next,effect,bounds,raster_scale,stage_input,metrics)) {++metrics.effect_surface_failures;continue;}
} else if (effect.type == core::EffectType::rain_drops) {
  if (!draw_rain_drops_stage(*next,effect,bounds,raster_scale,stage_input,metrics)) {++metrics.effect_surface_failures;continue;}
} else if (effect.type == core::EffectType::lens_flare) {
  // An FX Graph's Dirt input lies in this raster, like a live Dirt stage of the stack.
  const auto wired_dirt = graph_side_image(effect, graph_sides, "lens_flare.dirt_image");
  if (!draw_lens_flare_stage(*next, effect, bounds, raster_scale, quality,
                             wired_dirt.wired ? wired_dirt.image : dirt_stage_output(effect), stage_input, metrics)) {
    ++metrics.effect_surface_failures;
    continue;
  }
} else if (effect.type == core::EffectType::tone) {
  const auto shader = tone_shader(*next, effect, bounds, raster_scale, item.world_matrix, stage_input, metrics,
                                  graph_side_image(effect, graph_sides, "tone.matte_source"));
  if (!shader) {++metrics.effect_surface_failures;continue;}
  SkPaint paint;paint.setShader(shader);next->getCanvas()->drawPaint(paint);
} else if (effect.type == core::EffectType::refine_matte) {
  const auto shader=refine_matte_shader(*next,effect,bounds,raster_scale,quality,item.world_matrix,stage_input,metrics);
  if (!shader) {++metrics.effect_surface_failures;continue;}
  SkPaint paint;paint.setShader(shader);next->getCanvas()->drawPaint(paint);
} else if (effect.type == core::EffectType::shadows_highlights) {
  const auto shader=shadows_highlights_shader(*next,effect,bounds,raster_scale,quality,stage_input,metrics);
  if (!shader) {++metrics.effect_surface_failures;continue;}
  SkPaint paint;paint.setShader(shader);next->getCanvas()->drawPaint(paint);
} else if (effect.type == core::EffectType::unmultiply) {
  const auto shader = unmultiply_shader(effect, stage_input);
  if (!shader) { ++metrics.effect_surface_failures; continue; }
  SkPaint paint; paint.setShader(shader);
  next->getCanvas()->drawPaint(paint);
} else if (effect.type == core::EffectType::color_replace || effect.type == core::EffectType::color_overlay || effect.type == core::EffectType::temperature_tint) {
  const auto shader=color_adjustment_shader(effect,bounds,raster_scale,stage_input);
  if (!shader) {++metrics.effect_surface_failures;continue;}
  SkPaint paint;paint.setShader(shader);next->getCanvas()->drawPaint(paint);
      } else if (effect.type == core::EffectType::auto_gain) {
        if (!draw_auto_gain_stage(*next, effect, stage_input, bounds, raster_scale, quality, metrics, &histogram)) {
          ++metrics.effect_surface_failures;
          continue;
        }
      } else if (effect.type == core::EffectType::posterize) {
  const auto& settings = effect.posterize;
  const auto levels = [&](const char* property, double value) {
    return effect_parameter(effect, property, value, bounds, raster_scale);
  };
  const bool together = settings.channels == core::PosterizeChannels::together;
  const auto shader = together
      ? posterize_shader(effect, stage_input, levels("posterize.levels", settings.levels),
            levels("posterize.levels", settings.levels), levels("posterize.levels", settings.levels))
      : posterize_shader(effect, stage_input, levels("posterize.red_levels", settings.red_levels),
            levels("posterize.green_levels", settings.green_levels), levels("posterize.blue_levels", settings.blue_levels));
  if (!shader) { ++metrics.effect_surface_failures; continue; }
  SkPaint paint; paint.setShader(shader);
  next->getCanvas()->drawPaint(paint);
} else if (effect.type == core::EffectType::threshold) {
  const auto shader = threshold_shader(effect, bounds, raster_scale, stage_input);
  if (!shader) { ++metrics.effect_surface_failures; continue; }
  SkPaint paint; paint.setShader(shader); next->getCanvas()->drawPaint(paint);
} else if (effect.type == core::EffectType::invert_colors) {
  const auto shader = invert_colors_shader(effect, bounds, source_bounds, raster_scale, stage_input);
  if (!shader) { ++metrics.effect_surface_failures; continue; }
  SkPaint paint; paint.setShader(shader);
  next->getCanvas()->drawPaint(paint);
} else if (effect.type == core::EffectType::channel_shuffle) {
  const auto shader = channel_shuffle_shader(effect, bounds, source_bounds, raster_scale, stage_input);
  if (!shader) { ++metrics.effect_surface_failures; continue; }
  SkPaint paint; paint.setShader(shader);
  next->getCanvas()->drawRect(SkRect::MakeWH(float(width),float(height)),paint);
} else if (effect.type == core::EffectType::delta_keyer) {
  // An FX Graph's Analysis input replaces the stack's Video Denoise analysis image.
  const auto wired_analysis = graph_side_image(effect, graph_sides, "delta_keyer.analysis");
  const auto shader = delta_keyer_shader(*next, effect, bounds, raster_scale, item.world_matrix, stage_input, metrics,
                                         wired_analysis.wired ? wired_analysis.image : analysis, graph_sides);
  if (!shader) {++metrics.effect_surface_failures;continue;}
  SkPaint paint;paint.setShader(shader);next->getCanvas()->drawPaint(paint);
} else if (effect.type == core::EffectType::gradient_map) {
  const auto shader = gradient_map_shader(effect, bounds, raster_scale, stage_input);
  if (!shader) { ++metrics.effect_surface_failures; continue; }
  SkPaint paint; paint.setShader(shader);
  next->getCanvas()->drawRect(SkRect::MakeWH(float(width),float(height)),paint);
} else if (effect.type == core::EffectType::databend) {
  const auto shader = databend_shader(effect, bounds, source_bounds, raster_scale, stage_input);
  if (!shader) { ++metrics.effect_surface_failures; continue; }
  SkPaint paint; paint.setShader(shader); next->getCanvas()->drawPaint(paint);
} else if (effect.type == core::EffectType::fragment_shift) {
  const auto shader = fragment_shift_shader(*next, effect, bounds, source_bounds, raster_scale, stage_input, metrics);
  if (!shader) { ++metrics.effect_surface_failures; continue; }
  SkPaint paint; paint.setShader(shader);
  next->getCanvas()->drawRect(SkRect::MakeWH(float(width),float(height)),paint);
} else if (effect.type == core::EffectType::mosaic) {
  const auto shader = mosaic_shader(effect, bounds, source_bounds, raster_scale, stage_input);
  if (!shader) { ++metrics.effect_surface_failures; continue; }
  SkPaint paint; paint.setShader(shader); next->getCanvas()->drawPaint(paint);
} else if (effect.type == core::EffectType::halftone) {
  const auto shader = halftone_fx_shader(*next, effect, bounds, source_bounds, raster_scale, stage_input);
  if (!shader) { ++metrics.effect_surface_failures; continue; }
  SkPaint paint;
  paint.setShader(shader);
  draw_paint_in_bands(*next->getCanvas(), paint, width, height, "halftone.output");
} else if (effect.type == core::EffectType::pixel_sort) {
  const auto shader = pixel_sort_shader(*next, effect, bounds, source_bounds, raster_scale, quality, stage_input, metrics);
  if (!shader) { ++metrics.effect_surface_failures; continue; }
  SkPaint paint; paint.setShader(shader);
  next->getCanvas()->drawRect(SkRect::MakeWH(float(width),float(height)),paint);
} else if (effect.type == core::EffectType::kaleidoscope) {
  const auto shader = kaleidoscope_shader(effect, bounds, source_bounds, raster_scale, quality, stage_input);
  if (!shader) { ++metrics.effect_surface_failures; continue; }
  SkPaint paint; paint.setShader(shader);
  next->getCanvas()->drawRect(SkRect::MakeWH(float(width),float(height)),paint);
} else if (effect.type == core::EffectType::coordinate_space) {
  const auto shader = coordinate_space_shader(*next, effect, bounds, raster_scale, quality, stage_input, metrics);
  if (!shader) { ++metrics.effect_surface_failures; continue; }
  SkPaint paint; paint.setShader(shader); next->getCanvas()->drawPaint(paint);
} else if (effect.type == core::EffectType::recursive_repeat) {
  const auto shader = recursive_repeat_shader(effect, bounds, source_bounds, raster_scale, quality, stage_input);
  if (!shader) { ++metrics.effect_surface_failures; continue; }
  SkPaint paint; paint.setShader(shader); next->getCanvas()->drawPaint(paint);
} else if (effect.type == core::EffectType::lens_blur) {
  if (!draw_lens_blur_stage(*next, effect, stage_input, bounds, raster_scale, quality, metrics,
                            graph_side_image(effect, graph_sides, "lens.source").image)) {
    ++metrics.effect_surface_failures; continue;
  }
} else if (core::effect_category(effect.type) == core::EffectCategory::blur) {
  if (!draw_color_blur_stage(*next, effect, stage_input, bounds, source_bounds,
                            raster_scale, quality, metrics,
                            graph_side_image(effect, graph_sides, core::texture_source_property(effect.type)))) {
    ++metrics.effect_surface_failures; continue;
  }
} else if (!effect.parameter_maps.empty() && core::effect_category(effect.type) == core::EffectCategory::light_and_shadow) {
  if (!draw_spatial_light_effect(*next,effect,stage_input,bounds,raster_scale,quality,metrics)) continue;
} else if (!effect.parameter_maps.empty() &&
    // Only the FX spatial_effect_shader varies per pixel. Every other FX draws itself below and
    // a Field on its Opacity mixes it in afterwards (apply_effect_opacity); the shader's blur
    // fallback once replaced Noise, Dither, Film Grain and others with a blur of their input.
    (effect.type == core::EffectType::directional_blur || effect.type == core::EffectType::pixelate ||
     effect.type == core::EffectType::chromatic_aberration || effect.type == core::EffectType::hue_saturation_luminance ||
     effect.type == core::EffectType::brightness_contrast_gamma)) {
  const auto shader = spatial_effect_shader(*next, effect, bounds, source_bounds, raster_scale, quality, stage_input, metrics, backdrop);
  if (!shader) { ++metrics.effect_surface_failures; continue; }
  SkPaint paint; paint.setShader(shader);
  next->getCanvas()->drawRect(SkRect::MakeWH(float(width),float(height)),paint);
} else if (effect.type == core::EffectType::projected_shadow) {
  if (!draw_projected_shadow(*next->getCanvas(), effect, stage_input,
                             bounds, raster_scale, quality, metrics)) continue;
} else if (effect.type == core::EffectType::film_grain ||
    effect.type == core::EffectType::noise ||
    effect.type == core::EffectType::noise_deform ||
    effect.type == core::EffectType::pixelate ||
    effect.type == core::EffectType::dither ||
    effect.type == core::EffectType::color_palette ||
    effect.type == core::EffectType::transition ||
    effect.type == core::EffectType::slice ||
    effect.type == core::EffectType::neighborhood_filter ||
    effect.type == core::EffectType::chromatic_aberration) {
  sk_sp<SkShader> shader;
  if (effect.type == core::EffectType::film_grain)
    shader = film_grain_shader(effect, bounds, raster_scale, quality,
                               item.world_matrix, stage_input);
  else if (effect.type == core::EffectType::noise_deform)
    shader = noise_deform_shader(
        effect, bounds, source_bounds, raster_scale, quality, stage_input, item.world_matrix);
  else if (effect.type == core::EffectType::noise)
    shader = noise_texture_shader(effect, bounds, source_bounds, raster_scale, quality, stage_input, item.world_matrix);
  else if (effect.type == core::EffectType::pixelate)
    shader = pixelate_shader(effect, bounds, source_bounds, raster_scale,
                             stage_input);
  else if (effect.type == core::EffectType::neighborhood_filter)
    shader = neighborhood_shader(effect, raster_scale, stage_input);
  else if (effect.type == core::EffectType::transition)
    shader = transition_shader(*next->getCanvas(), effect, bounds, source_bounds, raster_scale, quality, stage_input, metrics,
                               item.world_matrix, graph_side_image(effect, graph_sides, "transition.luma_source"));
  else if (effect.type == core::EffectType::slice)
    shader = slice_shader(*next, effect, bounds, source_bounds, raster_scale, quality, stage_input, metrics);
  else if (effect.type == core::EffectType::dither || effect.type == core::EffectType::color_palette)
    shader = dither_shader(*next, effect, bounds, raster_scale, item.world_matrix, stage_input, metrics, quality);
  else shader = chromatic_aberration_shader(effect, raster_scale, stage_input, backdrop);
  if (shader) {
    filter_paint.setShader(shader);
    next->getCanvas()->drawRect(
        SkRect::MakeWH(static_cast<float>(width), static_cast<float>(height)),
        filter_paint);
  } else {
    next->getCanvas()->drawImage(stage_input, 0.0F, 0.0F,
                                 SkSamplingOptions{}, nullptr);
  }
} else {
  next->getCanvas()->drawImage(stage_input, 0.0F, 0.0F,
                               SkSamplingOptions{}, &filter_paint);
}
