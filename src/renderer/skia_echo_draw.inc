// Included in the FX adapter's anonymous namespace. Historical DrawItems are
// immutable, truncated pre-Echo programs; replay never asks for document state.
void draw_echo_stage(SkCanvas& canvas, const core::EvaluatedEffect& effect,
                     const sk_sp<SkImage>& original, core::Rect bounds,
                     double raster_scale, core::EvaluationQuality quality,
                     SceneDrawMetrics& metrics) {
  const auto draw_original = [&] {
    canvas.drawImage(original, 0, 0, SkSamplingOptions{}, nullptr);
    ++metrics.draw_calls;
  };
  const auto draw_copy = [&](const core::EvaluatedEchoSample& sample) {
    if (!sample.item) return;
    SkAutoCanvasRestore restore(&canvas, true);
    canvas.scale(static_cast<float>(raster_scale), static_cast<float>(raster_scale));
    canvas.translate(static_cast<float>(-bounds.x), static_cast<float>(-bounds.y));
    SkPaint paint;
    paint.setAlphaf(static_cast<float>(sample.opacity));
    apply_blend_mode(paint, effect.blend_mode);
    if (sample.hue != 0) {
      core::EvaluatedEffect hue;
      hue.type = core::EffectType::hue_saturation_luminance;
      hue.hue_shift = sample.hue;
      paint.setColorFilter(adjustment_filter(hue));
    }
    const auto& b = sample.owner_bounds;
    const auto layer_bounds = SkRect::MakeXYWH(static_cast<float>(b.x),
        static_cast<float>(b.y), static_cast<float>(b.width), static_cast<float>(b.height));
    canvas.saveLayer(&layer_bounds, &paint);
    canvas.concat(sk_matrix(sample.to_owner));
    // A source of another time is not part of this frame: never retain it in the playback cache.
    const PlaybackRenderSuspend other_time;
    (void)draw_live_effect_item(canvas, *sample.item, quality, metrics, true);
    canvas.restore();
  };
  if (effect.echo_on_top) {
    draw_original();
    for (auto at = effect.echo_samples.rbegin(); at != effect.echo_samples.rend(); ++at)
      draw_copy(*at);
  } else {
    for (const auto& sample : effect.echo_samples) draw_copy(sample);
    draw_original();
  }
}
