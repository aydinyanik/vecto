// Coverage stays on the rendering device. The only CPU maps are existing Field
// samples uploaded to the GPU. Every intermediate has the FX raster's bounded size.
sk_sp<SkShader> mask_image_shader(const sk_sp<SkImage>& image) {
  return image ? image->makeShader(SkTileMode::kDecal, SkTileMode::kDecal,
      SkSamplingOptions(SkFilterMode::kLinear)) : SkShaders::Color(SK_ColorTRANSPARENT);
}
// The mask_interpret mode of a Mask's Interpretation: 0 alpha, 1 luminance, 2-4 red, green,
// blue. A Cryptomatte source already drew its matte as alpha.
int mask_interpretation_mode(core::MaskInterpretation interpretation) {
  switch (interpretation) {
    case core::MaskInterpretation::luminance: return 1;
    case core::MaskInterpretation::red: return 2;
    case core::MaskInterpretation::green: return 3;
    case core::MaskInterpretation::blue: return 4;
    case core::MaskInterpretation::alpha:
    case core::MaskInterpretation::cryptomatte: return 0;
  }
  return 0;
}
sk_sp<SkShader> mask_interpret(sk_sp<SkShader> source, int interpretation, bool invert = false,
                             bool occluder = false, SkRect frame = SkRect::MakeEmpty()) {
  static const auto runtime = effect_field_runtime(R"(
    uniform shader source; uniform int mode; uniform int invert; uniform int occluder; uniform float4 frame;
    half4 main(float2 p) {
      half4 s = source.eval(p);
      half coverage = mode == 0 ? s.a : mode == 2 ? s.r : mode == 3 ? s.g : mode == 4 ? s.b
          : dot(s.rgb, half3(.2126,.7152,.0722));
      coverage = clamp(coverage, 0, occluder!=0 && mode==1?s.a:1);
      if (invert != 0) {
        if(occluder!=0 && mode==1) coverage=max(s.a-coverage,0);
        else {coverage=1-coverage;if(occluder!=0 && (p.x<frame.x || p.y<frame.y || p.x>frame.z || p.y>frame.w)) coverage=0;}
      }
      return half4(coverage,coverage,coverage,1);
    }
  )");
  if (!runtime) return {};
  SkRuntimeEffectBuilder b(runtime); b.child("source") = std::move(source);
  b.uniform("mode") = interpretation; b.uniform("invert") = int(invert);
  b.uniform("occluder")=int(occluder);b.uniform("frame")=SkV4{frame.left(),frame.top(),frame.right(),frame.bottom()};return b.makeShader();
}
// Mask mode: Heat Map tints the result pure red where the Mask covers it; Greyscale and Spectrum (blue 0% to red 100%) replace it with the coverage.
void display_mask_coverage(SkSurface& surface, const sk_sp<SkImage>& coverage, core::MaskDisplay display) {
  static const auto runtime = effect_field_runtime(R"(
    uniform shader base; uniform shader coverage; uniform int mode;
    half3 spectrum(half c) {
      return c < 0.25 ? mix(half3(0.0, 0.0, 1.0), half3(0.0, 1.0, 1.0), c * 4.0)
          : c < 0.5 ? mix(half3(0.0, 1.0, 1.0), half3(0.0, 1.0, 0.0), c * 4.0 - 1.0)
          : c < 0.75 ? mix(half3(0.0, 1.0, 0.0), half3(1.0, 1.0, 0.0), c * 4.0 - 2.0)
          : mix(half3(1.0, 1.0, 0.0), half3(1.0, 0.0, 0.0), c * 4.0 - 3.0);
    }
    half4 main(float2 p) {
      half c = clamp(coverage.eval(p).r, 0.0, 1.0);
      if (mode == 2) return half4(c, c, c, 1.0);
      if (mode == 3) return half4(spectrum(c), 1.0);
      half4 b = base.eval(p);
      // Pure red at 50% of the coverage, like a Quick Mask overlay.
      half a = 0.5 * c * b.a;
      return half4(half3(1.0, 0.0, 0.0) * a, a) + b * (1.0 - a);
    }
  )");
  if (!runtime || !coverage) return;
  const auto base = surface.makeImageSnapshot();
  SkRuntimeEffectBuilder builder(runtime);
  builder.child("base") = base->makeShader(SkSamplingOptions{});
  builder.child("coverage") = mask_image_shader(coverage);
  builder.uniform("mode") = int(display);
  SkPaint paint; paint.setShader(builder.makeShader()); paint.setBlendMode(SkBlendMode::kSrc);
  surface.getCanvas()->drawPaint(paint);
}
sk_sp<SkShader> mask_combine(const sk_sp<SkImage>& previous, const sk_sp<SkImage>& source,
                           const core::EvaluatedEffect& mask, core::Rect bounds, double raster_scale) {
  static const auto runtime = effect_field_runtime(R"(
    uniform shader previous; uniform shader source; uniform shader opacity;
    uniform int initial; uniform int operation; uniform int invert; uniform int occluder; uniform float strength;
    half4 main(float2 p) {
      half a = initial != 0 ? (occluder!=0?0:1) : previous.eval(p).r;
      half b = clamp(dot(source.eval(p).rgb,half3(.2126,.7152,.0722)),0,1);
      if (invert != 0) b=1-b;
      half c=b;
      if(initial == 0) {
        if(operation == 0) c=a*b;
        else if(operation == 1) c=a+b-a*b;
        else if(operation == 2) c=a*(1-b);
        else c=a+b-2*a*b;
      }
      half coverage=mix(a,c,half(strength*clamp(opacity.eval(p).r,0,1)));
      return half4(coverage,coverage,coverage,occluder!=0?coverage:1);
    }
  )");
  if (!runtime) return {};
  SkRuntimeEffectBuilder b(runtime);
  b.child("previous") = mask_image_shader(previous); b.child("source") = mask_image_shader(source);
  b.uniform("initial") = int(!previous); b.uniform("operation") = int(mask.mask.operation);
  const bool occluder=mask.mask.placement==core::MaskPlacement::occluder;
  b.uniform("invert") = int(mask.mask.invert && !occluder);b.uniform("occluder")=int(occluder);
  b.child("opacity") = effect_parameter(mask,"opacity",mask.opacity,bounds,raster_scale);
  b.uniform("strength") = float(mask.mask.strength); return b.makeShader();
}
// `premultiplied` (Premultiplied content, output masks only): the coverage scales
// alpha and keeps the stored color, as a renderer's premultiplied passes need. With
// `premultiplied_coverage` (the stack's Premultiplied-content Masks alone, in a mixed
// stack), color still scales by the other Masks' share: combined / premultiplied.
void apply_mask_image(SkSurface& surface, const sk_sp<SkImage>& coverage,
                      const sk_sp<SkImage>& unaffected = {}, bool premultiplied = false,
                      const sk_sp<SkImage>& premultiplied_coverage = {}) {
  if (!coverage) return;
  static const auto runtime = effect_field_runtime(R"(
    uniform shader coverage; uniform shader processedImage; uniform shader originalImage;
    uniform shader premultipliedCoverage; uniform int keepColor; uniform int mixed;
    half4 main(float2 p) {
      half4 processed = processedImage.eval(p); half c = coverage.eval(p).r;
      if (keepColor != 0) {
        half share = 1;
        if (mixed != 0) {
          half kept = premultipliedCoverage.eval(p).r;
          share = kept > 0 ? min(c / kept, 1) : 1;
        }
        return half4(processed.rgb * share, processed.a * c);
      }
      return mix(originalImage.eval(p), processed, c);
    }
  )");
  if (!runtime) return;
  SkRuntimeEffectBuilder b(runtime); b.child("coverage") = mask_image_shader(coverage);
  b.child("premultipliedCoverage") = mask_image_shader(premultiplied_coverage ? premultiplied_coverage : coverage);
  b.uniform("mixed") = int(bool(premultiplied_coverage));
  b.uniform("keepColor") = int(premultiplied && !unaffected);
  b.child("processedImage") = mask_image_shader(surface.makeImageSnapshot()); b.child("originalImage") = mask_image_shader(unaffected);
  SkPaint paint; paint.setShader(b.makeShader()); paint.setBlendMode(SkBlendMode::kSrc);
  surface.getCanvas()->drawPaint(paint);
}

class MaskedAppearanceLayer final {
 public:
  MaskedAppearanceLayer(SkCanvas& canvas, sk_sp<SkImage> coverage, core::BlendMode blend)
      : canvas_(canvas), coverage_(std::move(coverage)) {
    if (coverage_) { SkPaint paint; apply_blend_mode(paint, blend); canvas_.saveLayer(nullptr, &paint); }
  }
  ~MaskedAppearanceLayer() {
    if (!coverage_) return;
    static const auto runtime = effect_field_runtime(R"(
      uniform shader coverage;
      half4 main(float2 p) { return half4(coverage.eval(p).r); }
    )");
    if (runtime) {
      SkRuntimeEffectBuilder b(runtime); b.child("coverage") = mask_image_shader(coverage_);
      SkPaint paint; paint.setShader(b.makeShader()); paint.setBlendMode(SkBlendMode::kDstIn);
      { SkAutoCanvasRestore restore(&canvas_, true); canvas_.resetMatrix(); canvas_.drawPaint(paint); }
    }
    canvas_.restore();
  }
 private:
  SkCanvas& canvas_;
  sk_sp<SkImage> coverage_;
};
