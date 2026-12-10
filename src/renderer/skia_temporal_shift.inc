// Time is data, not color. Ganesh's child shaders return half4 and the ordinary
// working-image adapter uploads F16. Pack a 24-bit normalized scalar into three
// exact byte lanes, decode each nearest texel to float, THEN interpolate in float.
// This retains float-mantissa precision on D3D12 as well as Vulkan, with no color
// conversion, half-precision time arithmetic, or GPU readback.
struct TemporalParameter {
  sk_sp<SkShader> grid;
  float minimum{}, extent{};
  std::array<float, 2> scale{1,1}, translate{};
};
sk_sp<SkShader> temporal_data_shader(std::span<const float> values,int width,int height) {
  std::vector<std::array<std::uint8_t,4>> pixels(values.size());
  for (std::size_t i=0;i<pixels.size();++i) {
    const auto value=std::uint32_t(std::llround(std::clamp(double(values[i]),0.,1.)*16777215.));
    pixels[i]={std::uint8_t(value>>16),std::uint8_t(value>>8),std::uint8_t(value),255};
  }
  const auto info=SkImageInfo::Make(width,height,kRGBA_8888_SkColorType,kOpaque_SkAlphaType);
  const auto image=SkImages::RasterFromPixmapCopy(SkPixmap(info,pixels.data(),std::size_t(width)*4));
  return image?image->makeRawShader(SkTileMode::kClamp,SkTileMode::kClamp,SkSamplingOptions{}):nullptr;
}
TemporalParameter temporal_parameter(const core::EvaluatedEffect& effect, std::string_view property,
                                    double base, core::Rect bounds, double raster_scale) {
  TemporalParameter result{SkShaders::Color(SK_ColorBLACK), float(base)};
  for (const auto& map : effect.parameter_maps) if (map.property == property && map.pixels) {
    result.minimum = float(map.minimum); result.extent = float(map.maximum - map.minimum);
    if (result.extent == 0) break;
    result.grid=temporal_data_shader(*map.pixels,int(map.width),int(map.height));
    if (!result.grid) return result;
    result.scale = {float(map.width/(map.bounds.width*raster_scale)),float(map.height/(map.bounds.height*raster_scale))};
    result.translate = {float((bounds.x-map.bounds.x)*map.width/map.bounds.width),
                        float((bounds.y-map.bounds.y)*map.height/map.bounds.height)};
    break;
  }
  return result;
}

#include "skia_temporal_time.inc"
#include "skia_temporal_pose.inc"
#include "skia_temporal_motion.inc"
#include "skia_temporal_curve_shader.inc"
#include "skia_temporal_curve.inc"

sk_sp<SkRuntimeEffect> temporal_shift_runtime() {
  static const auto runtime = effect_field_runtime((std::string(temporal_time_source())+R"(
    uniform shader previousImage; uniform shader nextImage;
    uniform float intervalStart; uniform float intervalEnd;
    uniform int lastInterval;
    float4 main(float2 p) {
      float2 time=temporalTime(p);if(time.y==0) return float4(0);
      float t=time.x;
      if(t<intervalStart || (lastInterval==0 ? t>=intervalEnd : t>intervalEnd)) return float4(0);
      float extent=intervalEnd-intervalStart;
      float weight=extent>0 ? clamp((t-intervalStart)/extent,0,1) : 1;
      // Snapped times land on rendered sources; a budget-limited gap picks the
      // nearest source rather than blending two frames.
      if(snapFrames!=0) weight=step(0.5,weight);
      return mix(float4(previousImage.eval(p)),float4(nextImage.eval(p)),weight);
    }
  )").c_str());
  return runtime;
}

bool draw_temporal_shift_stage(SkSurface& destination, const core::EvaluatedEffect& effect,
    const sk_sp<SkImage>& input, core::Rect bounds, double scale, core::EvaluationQuality quality, SceneDrawMetrics& metrics) {
  if (effect.temporal_geometry) return draw_temporal_curve(destination,effect,bounds,scale,quality,metrics);
  if (!effect.temporal_motion.empty()) return draw_temporal_motion(destination,effect,input,bounds,scale,metrics);
  if (effect.temporal_samples.empty()) return true;
  const auto runtime = temporal_shift_runtime(); if (!runtime) return false;
  const auto offset = temporal_parameter(effect,"temporal_shift.offset",effect.temporal_shift.offset,bounds,scale);
  if (!offset.grid) return false;
  std::array<sk_sp<SkSurface>,2> scratch{
      destination.makeSurface(working_surface_info(destination.width(),destination.height())),
      destination.makeSurface(working_surface_info(destination.width(),destination.height()))};
  if (!scratch[0] || !scratch[1]) return false;
  metrics.effect_surface_allocations += 2;
  const double origin = effect.temporal_samples.front().frame;
  const auto seconds = [&](double frame) { return float((frame-origin)/effect.temporal_fps); };
  const auto render = [&](const core::EvaluatedTemporalSample& sample, SkSurface& surface) {
    auto& canvas = *surface.getCanvas(); canvas.clear(SK_ColorTRANSPARENT);
    if (sample.source.item) {
      SkAutoCanvasRestore restore(&canvas,true);
      canvas.scale(float(scale),float(scale)); canvas.translate(float(-bounds.x),float(-bounds.y));
      canvas.concat(sk_matrix(sample.source.to_owner));
      // Sources of other times are not part of this frame: retaining their rasters
      // in the playback cache would keep a full-size texture per sample per frame.
      const PlaybackRenderSuspend other_time;
      (void)draw_live_effect_item(canvas,*sample.source.item,quality,metrics,true);
      end_image_working_set();
    }
    return surface.makeImageSnapshot();
  };
  auto previous = render(effect.temporal_samples.front(),*scratch[0]);
  const auto count = effect.temporal_samples.size();
  // Two reusable image surfaces, not a texture array proportional to history.
  for (std::size_t i = count == 1 ? 0 : 1; i < count; ++i) {
    auto next = count == 1 ? previous : render(effect.temporal_samples[i],*scratch[i%2]);
    const float begin = seconds(effect.temporal_samples[i == 0 ? 0 : i-1].frame);
    const float end = seconds(effect.temporal_samples[i].frame);
    if (begin != end || i == count-1) {
      SkRuntimeEffectBuilder builder(runtime);
      builder.child("previousImage")=previous->makeRawShader(SkTileMode::kDecal,SkTileMode::kDecal,SkSamplingOptions{});
      builder.child("nextImage")=next->makeRawShader(SkTileMode::kDecal,SkTileMode::kDecal,SkSamplingOptions{});
      bind_temporal_time(builder,effect,offset,origin,effect.temporal_samples.back().frame);
      builder.uniform("intervalStart")=begin; builder.uniform("intervalEnd")=end;
      builder.uniform("lastInterval")=int(i==count-1);
      auto shader=builder.makeShader(); if (!shader) return false;
      SkPaint paint; paint.setShader(std::move(shader)); paint.setBlendMode(SkBlendMode::kPlus);
      destination.getCanvas()->drawPaint(paint); ++metrics.draw_calls;
    }
    previous=std::move(next);
  }
  return true;
}
