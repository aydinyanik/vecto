// Object motion replays current pre-FX pixels under sampled transforms, never old geometry.
// Object + deformation (FX-012) replays evaluated snapshots of other shutter times instead
// (skia_motion_exposure.hpp).
sk_sp<SkBlender> maximum_coverage_blender() {
  static const auto coverage=SkRuntimeEffect::MakeForBlender(SkString(R"(
    half4 main(half4 source, half4 destination) {
      return source.a >= destination.a ? source : destination;
    }
  )"));
  if (!coverage.effect) throw std::runtime_error(std::string("Coverage union shader: ")+coverage.errorText.c_str());
  return SkRuntimeBlendBuilder(coverage.effect).makeBlender();
}

// The stage's own input under one exposure's taps, replacing the target.
void draw_input_exposure(SkCanvas& canvas,
                         const std::vector<core::EvaluatedEchoSample>& samples,
                         const sk_sp<SkImage>& original, core::Rect bounds,
                         double raster_scale, SceneDrawMetrics& metrics) {
  if (samples.empty()) return;
  draw_motion_exposure(canvas, samples.data(), samples.size(), original, {bounds.x, bounds.y},
                       original->dimensions(), bounds, raster_scale,
                       1.0F / static_cast<float>(samples.size()), nullptr, metrics);
}

void draw_motion_blur_stage(SkCanvas& canvas, const core::EvaluatedEffect& effect,
                           const sk_sp<SkImage>& original, core::Rect bounds,
                           double raster_scale, core::EvaluationQuality quality,
                           SceneDrawMetrics& metrics) {
  if (effect.echo_samples.empty()) {
    canvas.drawImage(original, 0, 0);
    ++metrics.draw_calls;
    return;
  }
  const bool progressive = effect.motion_blur_rendering == core::MotionBlurRendering::anchored &&
      !effect.motion_blur_layers.empty() && !effect.motion_blur_layers.front().empty();
  // In Object + deformation the taps carry their own weights and name the snapshot they
  // replay. The copies of Anchored share those snapshots.
  std::optional<MotionBlurSnapshotStage> snapshots;
  if (effect.motion_blur_mode == core::MotionBlurMode::deformation)
    snapshots.emplace(canvas, effect, original, bounds, raster_scale, quality, progressive, metrics);
  const auto expose = [&](SkCanvas& target, const std::vector<core::EvaluatedEchoSample>& taps) {
    if (snapshots) snapshots->expose(target, taps);
    else draw_input_exposure(target, taps, original, bounds, raster_scale, metrics);
  };
  expose(canvas, effect.echo_samples);
  if (!progressive) return;
  // Max coverage chooses a whole premultiplied pixel, never independent RGB
  // maxima. Additional copies refine the trail instead of accumulating opacity.
  // On ties, prefer the nearer copy (the stack is visited farthest first).
  SkPaint composite; composite.setBlender(maximum_coverage_blender());
  // Layer snapshots are drawn and released within this loop, never retained.
  auto scratch = scratch_surface(canvas, original->imageInfo(), ScratchSurfaceSite::motion_blur_layers);
  if (!scratch) { ++metrics.effect_surface_failures; return; }
  ++metrics.effect_surface_allocations;
  for (std::size_t layer = effect.motion_blur_layers.size(); layer-- > 0;) {
    sk_sp<SkImage> image;
    if (layer == 0 && std::abs(effect.motion_blur_alignment) == 1) image = original;
    else {
      scratch->getCanvas()->clear(SK_ColorTRANSPARENT);
      expose(*scratch->getCanvas(), effect.motion_blur_layers[layer]);
      image = scratch->makeImageSnapshot();
    }
    canvas.drawImage(image, 0, 0, SkSamplingOptions{}, &composite);
    ++metrics.draw_calls;
  }
}
