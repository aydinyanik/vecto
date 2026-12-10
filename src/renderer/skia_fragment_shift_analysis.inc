// Bounded GPU moments, used only to classify regions. Rendered pixels always
// come from the original stage input. Packing the pyramid keeps one shader child
// regardless of image size; there is no image readback or CPU fragment mesh.
namespace {
struct FragmentImageAnalysis final {
  sk_sp<SkImage> atlas;
  int edge{};
};

FragmentImageAnalysis fragment_image_analysis(SkSurface& target,
    const sk_sp<SkImage>& input, SkV2 origin, SkV2 frame, SceneDrawMetrics& metrics) {
  static const auto moments = effect_field_runtime(R"(
    uniform shader image;
    uniform float2 origin; uniform float2 frame; uniform float edge;
    float4 sampleMoment(float2 uv) {
      float4 c=image.eval(origin+clamp(uv,float2(0),float2(1))*frame);
      // Bounded features retain HDR contrast and transparent silhouette edges.
      float3 f=c.rgb/(float3(1)+abs(c.rgb))+.25*c.a;
      return float4(f,dot(f,f)/3);
    }
    float4 main(float2 p) {
      return (sampleMoment((p+float2(-.25,-.25))/edge)+
              sampleMoment((p+float2(.25,-.25))/edge)+
              sampleMoment((p+float2(-.25,.25))/edge)+
              sampleMoment((p+float2(.25,.25))/edge))*.25;
    }
  )");
  static const auto reduce = effect_field_runtime(R"(
    uniform shader previous;
    float4 main(float2 p) {
      return (previous.eval(p*2+float2(-.5,-.5))+
              previous.eval(p*2+float2(.5,-.5))+
              previous.eval(p*2+float2(-.5,.5))+
              previous.eval(p*2+float2(.5,.5)))*.25;
    }
  )");
  if (!moments || !reduce || !input) return {};
  int edge = 64;
  while (edge < 512 && edge < std::max(frame.x, frame.y)) edge *= 2;
  const auto info = SkImageInfo::Make(edge, edge, kRGBA_F16_SkColorType, kPremul_SkAlphaType);
  auto level = target.makeSurface(info);
  auto atlas = target.makeSurface(info.makeWH(edge + edge / 2, edge));
  if (!level || !atlas) return {};
  metrics.effect_surface_allocations += 2;
  atlas->getCanvas()->clear(SK_ColorTRANSPARENT);
  SkRuntimeEffectBuilder first(moments);
  first.child("image") = input->makeShader(SkTileMode::kDecal, SkTileMode::kDecal,
      SkSamplingOptions(SkFilterMode::kLinear));
  first.uniform("origin") = origin; first.uniform("frame") = frame;
  first.uniform("edge") = float(edge);
  SkPaint paint; paint.setBlendMode(SkBlendMode::kSrc); paint.setShader(first.makeShader());
  if (!paint.getShader()) return {};
  level->getCanvas()->drawPaint(paint);
  auto previous = level->makeImageSnapshot();
  if (!previous) return {};
  SkPaint copy; copy.setBlendMode(SkBlendMode::kSrc);
  atlas->getCanvas()->drawImage(previous, 0, 0, SkSamplingOptions{}, &copy);
  int top = 0;
  for (int size = edge / 2; size; size /= 2) {
    auto next = target.makeSurface(info.makeWH(size, size));
    if (!next) return {};
    ++metrics.effect_surface_allocations;
    SkRuntimeEffectBuilder step(reduce);
    step.child("previous") = previous->makeRawShader(SkTileMode::kClamp, SkTileMode::kClamp,
        SkSamplingOptions(SkFilterMode::kNearest));
    paint.setShader(step.makeShader()); if (!paint.getShader()) return {};
    next->getCanvas()->drawPaint(paint);
    previous = next->makeImageSnapshot(); if (!previous) return {};
    atlas->getCanvas()->drawImage(previous, float(edge), float(top), SkSamplingOptions{}, &copy);
    top += size;
  }
  return {atlas->makeImageSnapshot(), edge};
}
} // namespace
