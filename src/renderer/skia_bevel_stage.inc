if (effect.type==core::EffectType::bevel_emboss) {
  sk_sp<SkImage> stroke_mask;
  if (effect.bevel.mode==core::BevelMode::stroke) {
    auto mask=target.makeSurface(working_surface_info(width,height));
    if (!mask) {++metrics.effect_surface_failures;continue;}
    ++metrics.effect_surface_allocations;
    mask->getCanvas()->clear(SK_ColorTRANSPARENT);
    std::vector<core::EvaluatedAppearanceEntry> strokes;
    for (const auto& entry:base) if (entry.kind==core::AppearanceEntryKind::stroke) strokes.push_back(entry);
    for (const auto& prior:item.style_program) {
      for (const auto& entry:prior.entries) if (entry.kind==core::AppearanceEntryKind::stroke) strokes.push_back(entry);
      if (&prior==&style) break;
    }
    draw_entries(*mask->getCanvas(),strokes);
    auto& canvas=*mask->getCanvas();canvas.save();
    canvas.scale(float(raster_scale),float(raster_scale));canvas.translate(float(-bounds.x),float(-bounds.y));
    SkPaint paint;paint.setAntiAlias(artwork_antialias());
    for (const auto& layer:item.appearance_layers)
      if (layer.kind==core::AppearanceEntryKind::stroke) draw_appearance_layer(canvas,layer,item,paint,quality,metrics);
    canvas.restore();stroke_mask=mask->makeImageSnapshot();
  }
  auto shader=bevel_shader(*next,effect,bounds,source_bounds,raster_scale,quality,
      stage_input,stroke_mask,metrics,item.world_matrix);
  if (!shader) {++metrics.effect_surface_failures;continue;}
  SkPaint paint;paint.setShader(std::move(shader));paint.setBlendMode(SkBlendMode::kSrc);
  next->getCanvas()->drawPaint(paint);++metrics.draw_calls;
  apply_effect_opacity(*next,stage_input,effect,bounds,raster_scale);
  current=std::move(next);
  continue;
}
