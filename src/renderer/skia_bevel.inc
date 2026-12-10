// Included beside the other production FX shaders; no geometry or input pixels
// are baked into authored state. All intermediates are bounded and disposable.
// External linkage: Light Wrap reuses the distance field (skia_bevel_distance.hpp).
#include "skia_bevel_distance.inc"
namespace {
#include "skia_bevel_height_filter.inc"
#include "skia_bevel_surface.inc"
#include "skia_bevel_shader.inc"
sk_sp<SkShader> bevel_profile_lookup(const core::EvaluatedEffect& effect) {
  std::array<std::array<float,4>,1024*3> pixels{};
  for (std::size_t channel=0;channel<3;++channel) for (int i=0;i<1024;++i) {
    const double t=double(i)/1023;
    const float value=float(core::evaluate_spline_profile(effect.bevel_profiles[channel],t).value_or(t));
    pixels[channel*1024+std::size_t(i)]={value,0,0,1};
  }
  const auto info=SkImageInfo::Make(1024,3,kRGBA_F32_SkColorType,kPremul_SkAlphaType);
  const auto image=working_raster_image(SkPixmap(info,pixels.data(),info.minRowBytes()));
  return image ? image->makeRawShader(SkTileMode::kClamp,SkTileMode::kClamp,
      SkSamplingOptions(SkFilterMode::kLinear)) : nullptr;
}
SkV3 bevel_light(double azimuth,double elevation) {
  const double a=azimuth*std::numbers::pi/180, e=elevation*std::numbers::pi/180;
  return {float(std::cos(a)*std::cos(e)),float(-std::sin(a)*std::cos(e)),float(std::sin(e))};
}
} // namespace
sk_sp<SkShader> bevel_shader(SkSurface& surface,const core::EvaluatedEffect& effect,
    core::Rect bounds,core::Rect source,double scale,core::EvaluationQuality quality,
    const sk_sp<SkImage>& input,const sk_sp<SkImage>& stroke_mask,SceneDrawMetrics& metrics,
    core::AffineTransform world) {
  if (!input || scale<=0) return {};
  const auto& b=effect.bevel;
  const bool separate=core::bevel_spans_outline(b.mode) && b.separate_outer;
  const auto mask=b.mode==core::BevelMode::stroke ? stroke_mask : input;
  if (!mask) return input->makeShader(SkSamplingOptions{});
  const bool filtered=b.technique!=core::BevelTechnique::chisel_hard || b.soften>0;
  // Chisel Hard reads seeds unfiltered, so they must sit on the stable contour.
  const auto distance=bevel_distance_image(surface,mask,filtered,metrics,1024.0*1024.0,0.0,true);
  static const auto runtime=effect_field_runtime((std::string(kBevelSurfaceShader)+bevel_height_sampling_source()+kBevelShader).c_str());
  if (!distance.image || !runtime) return {};
  const auto mask_shader=mask->makeRawShader(SkTileMode::kDecal,SkTileMode::kDecal,
      SkSamplingOptions(SkFilterMode::kLinear));
  const auto seeds=distance.image->makeRawShader(SkTileMode::kClamp,SkTileMode::kClamp,SkSamplingOptions{});
  const auto profiles=bevel_profile_lookup(effect);
  const auto width_map=effect_parameter(effect,"bevel.width",b.width,bounds,scale,scale);
  const auto depth_map=effect_parameter(effect,"bevel.depth",b.depth,bounds,scale,scale);
  const auto outer_width_map=effect_parameter(effect,"bevel.outer_width",b.outer_width,bounds,scale,scale);
  const auto outer_depth_map=effect_parameter(effect,"bevel.outer_depth",b.outer_depth,bounds,scale,scale);
  const auto texture_amount=effect_parameter(effect,"bevel.texture_amount",b.texture_amount,bounds,scale);
  auto noise_shader=SkShaders::Color(SK_ColorBLACK);
  if (b.texture_enabled) {
    core::ScalarNoiseSettings noise;
    noise.frequency=core::kScalarNoiseObjectUnit/b.texture_scale;
    noise.seed=b.texture_seed;noise.w=b.texture_evolution;
    noise_shader=scalar_noise_shader(noise,
        effect_noise_mapping(effect,noise.mapping,bounds,source,scale,world),quality);
  }
  const auto bind_surface=[&](SkRuntimeShaderBuilder& builder) {
    builder.child("mask")=mask_shader;builder.child("seeds")=seeds;builder.child("profiles")=profiles;
    builder.child("widthMap")=width_map;builder.child("depthMap")=depth_map;
    builder.child("outerWidthMap")=outer_width_map;builder.child("outerDepthMap")=outer_depth_map;
    builder.child("textureAmount")=texture_amount;builder.child("noise")=noise_shader;
    builder.uniform("gridScale")=distance.scale;builder.uniform("miterLimit")=float(b.miter_limit);
    builder.uniform("profileRange")=float(b.profile_range);builder.uniform("profileSteps")=float(b.steps);
    builder.uniform("mode")=int(b.mode);builder.uniform("profile")=int(b.profile);
    builder.uniform("outerProfile")=int(b.outer_profile);builder.uniform("corner")=int(b.corner);
    builder.uniform("preserveFace")=int(b.preserve_face);builder.uniform("separateOuter")=int(separate);
    builder.uniform("recessed")=int(b.recessed);
    builder.uniform("textureEnabled")=int(b.texture_enabled);
  };
  const float height_unit=float(std::max(1.,scale*std::max(
      field_support(effect,"bevel.depth",b.depth),
      separate ? field_support(effect,"bevel.outer_depth",b.outer_depth) : 0.)));
  BevelHeightPyramid heights;
  if (filtered) {
    static const auto height_runtime=effect_field_runtime((std::string(kBevelSurfaceShader)+kBevelHeightEncoding+kBevelHeightShader).c_str());
    if (!height_runtime) return {};
    // Reuse the spare flood target for relief, keeping both intermediates inside
    // the shared 16 MiB budget, including its smaller filtered levels.
    const auto& relief=distance.scratch;
    SkRuntimeShaderBuilder height_builder(height_runtime);bind_surface(height_builder);
    height_builder.uniform("heightUnit")=height_unit;
    SkPaint paint;paint.setBlendMode(SkBlendMode::kSrc);paint.setShader(height_builder.makeShader());
    if (!paint.getShader()) return {};
    relief->getCanvas()->drawPaint(paint);++metrics.draw_calls;
    const double width=scale*std::max(field_support(effect,"bevel.width",b.width),
        separate ? field_support(effect,"bevel.outer_width",b.outer_width) : 0.);
    double step=std::max(.5/distance.scale,b.soften*scale*.5);
    if(b.technique==core::BevelTechnique::smooth) step=std::max(step,width*b.profile_range/8);
    if(b.technique==core::BevelTechnique::chisel_soft) step=std::max(step,width*b.profile_range/18);
    auto pyramid=bevel_height_pyramid(surface,relief->makeImageSnapshot(),float(step*distance.scale),metrics);
    if(!pyramid) return {};
    heights=std::move(*pyramid);
  }
  SkRuntimeShaderBuilder builder(runtime);bind_surface(builder);
  builder.child("image")=input->makeShader(SkTileMode::kDecal,SkTileMode::kDecal,SkSamplingOptions{});
  heights.bind(builder);builder.uniform("heightUnit")=height_unit;
  builder.child("highlightBlend")=blend_mode_blender(b.highlight_blend);
  builder.child("shadowBlend")=blend_mode_blender(b.shadow_blend);
  builder.child("secondBlend")=blend_mode_blender(b.highlight_blend);
  builder.uniform("soften")=float(b.soften*scale);
  builder.uniform("gloss")=float(b.gloss);builder.uniform("highlightOpacity")=float(b.highlight_opacity);
  builder.uniform("shadowOpacity")=float(b.shadow_opacity);builder.uniform("secondIntensity")=float(b.second_intensity);
  builder.uniform("shadowStrength")=float(b.shadow_strength);
  builder.uniform("highlightColor")=working_color(b.highlight_color);
  builder.uniform("shadowColor")=working_color(b.shadow_color);
  builder.uniform("secondColor")=working_color(b.second_color);
  builder.uniform("light")=bevel_light(b.azimuth,b.elevation);
  builder.uniform("secondLight")=bevel_light(b.second_azimuth,b.second_elevation);
  builder.uniform("technique")=int(b.technique);builder.uniform("glossProfile")=int(b.use_gloss_profile);
  builder.uniform("secondEnabled")=int(b.second_light);
  return builder.makeShader();
}
