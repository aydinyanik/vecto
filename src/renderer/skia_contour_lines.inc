// Scalar extraction, remapping and contour coverage stay on the GPU. Only the
// bounded authored curve/color lookups are uploaded; no input pixels are read back.
namespace {
#include "skia_contour_fields.inc"
#include "skia_contour_geometry.inc"
sk_sp<SkImage> contour_lookup(const core::ContourSettings& settings, core::BlendColorSpace space, bool longest_hue_route) {
  // A small ring (like ParameterTextureCache) so several Contour effects do not thrash.
  struct Cache {core::ContourSettings settings;sk_sp<SkImage> image;core::BlendColorSpace space{core::BlendColorSpace::oklch};bool longest_hue_route{};};
  struct Ring {std::array<Cache,8> caches;std::size_t next{};};
  auto& [caches,next]=render_caches().get<Ring>();
  for(const auto& cache:caches)
    if(cache.image && cache.space==space && cache.longest_hue_route==longest_hue_route && cache.settings.amount==settings.amount && cache.settings.gradient==settings.gradient &&
        cache.settings.color==settings.color && cache.settings.ramp_repetitions==settings.ramp_repetitions &&
        cache.settings.stops==settings.stops && cache.settings.remap==settings.remap) return cache.image;
  std::array<std::array<float,4>,1024*2> pixels{};
  for(int i=0;i<1024;++i) {
    const double t=double(i)/1023;
    pixels[std::size_t(i)]=contour_scalar_texel(core::evaluate_spline_profile(settings.remap,t).value_or(t));
  }
  for(int i=0;i<settings.amount;++i) {
    double t=settings.amount>1?double(i)/(settings.amount-1)*settings.ramp_repetitions:0;
    // Keep the upper endpoint at exact cycle boundaries, including the default
    // one-cycle ramp, rather than wrapping the final line back to the first stop.
    if(t>0) t-=std::floor(std::nextafter(t,0.));
    auto color=working_color(settings.color);
    if(settings.gradient) {
      const auto c=core::sample_gradient_ramp(settings.stops,t,space,longest_hue_route);
      color={float(c.red),float(c.green),float(c.blue),float(c.alpha)};
    }
    pixels[1024+std::size_t(i)]={color.fR*color.fA,color.fG*color.fA,color.fB*color.fA,color.fA};
  }
  const auto info=SkImageInfo::Make(1024,2,kRGBA_F32_SkColorType,kPremul_SkAlphaType);
  auto image=working_raster_image(SkPixmap(info,pixels.data(),info.minRowBytes()));
  caches[next]={settings,image,space,longest_hue_route};next=(next+1)%caches.size();return image;
}
} // namespace
sk_sp<SkShader> contour_lines_shader(SkSurface& target,const core::EvaluatedEffect& effect,
    core::Rect bounds,double scale,const sk_sp<SkImage>& input,SceneDrawMetrics& metrics) {
  // The F16 seed encoding has 16 bits per coordinate. Refuse an unsupported
  // raster through the existing stage-failure path instead of aliasing cells.
  if (!input || input->width() > 65536 || input->height() > 65536) return {};
  static const auto seed_runtime=effect_field_runtime((std::string(kColorAdjustmentMath)+kContourFieldSampling+kContourGeometry+R"(
    float4 main(float2 p) {
      float4 a,b,c,d;cellValues(p,a,b,c,d);
      float4 best=float4(0);float distance=1e20;
      for(int i=0;i<256;++i) {
        if(i>=count) break;
        float next=squaredDistance(p+float2(.5),centerline(p+float2(.5),p,i,a,b,c,d));
        if(next<distance) {distance=next;best=packCell(floor(p),i);}
      }
      return best;
    }
  )").c_str());
  static const auto flood_runtime=effect_field_runtime((std::string(kColorAdjustmentMath)+kContourFieldSampling+kContourGeometry+R"(
    uniform shader seeds;uniform float jump;uniform float reach;
    float4 main(float2 p) {
      float4 best=float4(0);float distance=reach*reach;
      for(int y=-1;y<=1;++y) for(int x=-1;x<=1;++x) {
        float2 q=p+float2(x,y)*jump;
        if(q.x<0 || q.y<0 || q.x>=extent.x || q.y>=extent.y) continue;
        float4 candidate=seeds.eval(q);if(candidate.a<=0) continue;
        float2 delta=max(abs(p-unpackCell(candidate)-.5)-.5,0);
        if(dot(delta,delta)>distance) continue;
        float next=squaredDistance(p,nearest(candidate,p));
        if(next<distance) {distance=next;best=candidate;}
      }
      return best;
    }
  )").c_str());
  static const auto runtime=effect_field_runtime((std::string(kColorAdjustmentMath)+kContourFieldSampling+kContourGeometry+R"(
    uniform shader seeds;
    uniform blender contourBlend;
    uniform int removeInput;
    half4 main(float2 p) {
      half4 original=image.eval(p);
      if(original.a<=0) return removeInput!=0?half4(0):original;
      float width=contourField(p,2,widthTransform,widthRange);
      float4 seed=seeds.eval(p);
      if(width<=0 || seed.a<=0) return removeInput!=0?half4(0):original;
      float4 center=nearest(seed,p);float distance=length(p-center.xy);
      float2 normal=distance>1e-5?(p-center.xy)/distance:center.zw;
      float coverage=boxCoverage(width*.5-distance,normal)-boxCoverage(-width*.5-distance,normal);
      float index=seed.a*256-1;
      half4 line=lookup.eval(float2(index+.5,1.5))*half(coverage)*original.a;
      return removeInput!=0?line:contourBlend.eval(line,original);
    }
  )").c_str());
  if(!runtime || !seed_runtime || !flood_runtime || !input || scale<=0) return {};
  const auto& c=effect.contour;const auto lookup=contour_lookup(c,effect.ramp_interpolation,effect.ramp_longest_hue_route);
  const auto spacing=contour_field(effect,"contour.spacing",c.spacing,bounds,scale);
  const auto offset=contour_field(effect,"contour.offset",c.offset,bounds,scale);
  const auto width=contour_field(effect,"contour.thickness",c.thickness,bounds,scale,scale);
  if(!lookup || !spacing.grid || !offset.grid || !width.grid) return {};
  const auto image_shader=input->makeShader(SkTileMode::kDecal,SkTileMode::kDecal,SkSamplingOptions(SkFilterMode::kLinear));
  const auto lookup_shader=lookup->makeRawShader(SkTileMode::kClamp,SkTileMode::kClamp,SkSamplingOptions{});
  const auto bind=[&](SkRuntimeShaderBuilder& builder) {
    builder.child("image")=image_shader;builder.child("lookup")=lookup_shader;
    builder.child("spacingMap")=spacing.grid;builder.child("offsetMap")=offset.grid;builder.child("widthMap")=width.grid;
    builder.uniform("spacingTransform")=spacing.transform;builder.uniform("spacingRange")=spacing.range;
    builder.uniform("offsetTransform")=offset.transform;builder.uniform("offsetRange")=offset.range;
    builder.uniform("widthTransform")=width.transform;builder.uniform("widthRange")=width.range;
    builder.uniform("source")=int(c.source);builder.uniform("count")=int(c.amount);
    builder.uniform("start")=int(c.start);builder.uniform("distribution")=int(c.distribution);
    builder.uniform("wrapOffset")=int(c.wrap_offset);
    builder.uniform("extent")=SkV2{float(input->width()),float(input->height())};
  };
  // Same GPU-only ping-pong workflow as Bevel's distance transform. Keep the
  // full, already bounded FX raster grid so thin centerlines are never coarsened.
  const auto info=SkImageInfo::Make(input->width(),input->height(),kRGBA_F16_SkColorType,kPremul_SkAlphaType);
  auto first=target.makeSurface(info),second=target.makeSurface(info);
  if(!first || !second) return {};
  metrics.effect_surface_allocations+=2;
  metrics.largest_effect_surface_bytes=std::max(metrics.largest_effect_surface_bytes,info.computeMinByteSize());
  SkRuntimeShaderBuilder seed(seed_runtime);bind(seed);
  SkPaint paint;paint.setBlendMode(SkBlendMode::kSrc);paint.setShader(seed.makeShader());
  first->getCanvas()->drawPaint(paint);++metrics.draw_calls;
  const float reach=float(std::min(double(std::max(input->width(),input->height())),
      std::max(2.,field_support(effect,"contour.thickness",c.thickness)*scale*.5+1)));
  int jump=1;while(jump<reach) jump*=2;
  const auto flood=[&](int step) {
    SkRuntimeShaderBuilder builder(flood_runtime);bind(builder);
    builder.uniform("jump")=float(step);builder.uniform("reach")=reach;
    builder.child("seeds")=first->makeImageSnapshot()->makeRawShader(SkTileMode::kClamp,SkTileMode::kClamp,SkSamplingOptions{});
    paint.setShader(builder.makeShader());second->getCanvas()->drawPaint(paint);++metrics.draw_calls;
    std::swap(first,second);
  };
  for(jump/=2;jump>=1;jump/=2) flood(jump);
  flood(1); // Resolve adjacent competing segments after the coarse jumps.
  SkRuntimeShaderBuilder builder(runtime);bind(builder);
  builder.child("seeds")=first->makeImageSnapshot()->makeRawShader(SkTileMode::kClamp,SkTileMode::kClamp,SkSamplingOptions{});
  builder.child("contourBlend")=blend_mode_blender(effect.blend_mode);
  builder.uniform("removeInput")=int(c.remove_input);
  return builder.makeShader();
}
