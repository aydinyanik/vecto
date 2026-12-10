void draw_lens_aperture_preview(SkCanvas& canvas, const core::EvaluatedEffect& effect,
                               int width, int height) {
  canvas.clear(SK_ColorBLACK);
  auto factory = canvas.makeSurface(working_surface_info(1,1));
  if (!factory) return;
  SceneDrawMetrics metrics;
  const auto kernel = lens_aperture(*factory,effect,128,core::EvaluationQuality::preview,metrics);
  if (!kernel) return;
  SkAutoCanvasRestore restore(&canvas,true);
  const double edge = .9 * std::min(width,height);
  const float scale = float(edge / kernel->weights->width() / std::max(1.,effect.lens.aspect));
  canvas.translate(width*.5f,height*.5f);
  canvas.scale(scale,scale);
  canvas.rotate(float(effect.lens.rotation));
  canvas.scale(float(effect.lens.aspect),1);
  const float half = kernel->weights->width()*.5f;
  canvas.translate(-half,-half);
  auto image = kernel->weights->makeRawShader(SkTileMode::kDecal,SkTileMode::kDecal,SkSamplingOptions(SkFilterMode::kLinear));
  auto mean = kernel->mean->makeRawShader(SkTileMode::kClamp,SkTileMode::kClamp,SkSamplingOptions{});
  SkPaint preview;
  preview.setShader(lens_detail_shader(image,effect_parameter({},"blur_radius",half,{},1),mean,effect.lens.sharpness,1/half));
  if (preview.getShader()) canvas.drawRect(SkRect::MakeWH(2*half,2*half),preview);
}
