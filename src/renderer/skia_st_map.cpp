#include "skia_st_map.hpp"
#include "skia_scene_draw_internal.hpp"
#include "skia_effect_parameter.hpp"
#include "vecto/core/evaluated_effect.hpp"
#include "vecto/core/rect_geometry.hpp"
#include "include/core/SkImage.h"
#include "include/core/SkMatrix.h"
#include "include/core/SkM44.h"
#include "include/core/SkTileMode.h"
#include "include/core/SkSamplingOptions.h"
#include "include/core/SkShader.h"
#include "include/core/SkSurface.h"
#include "include/effects/SkRuntimeEffect.h"
#include <cstdio>
#include <string>

namespace vecto::renderer::detail {
namespace {
#include "skia_color_adjustment_math.inc"
sk_sp<SkRuntimeEffect> compile_st_map() {
  const std::string source = std::string(kColorAdjustmentMath) + R"(
    uniform shader image; uniform shader uv;
    uniform shader amount; uniform shader offsetX; uniform shader offsetY;
    uniform shader rotation; uniform shader scaleX; uniform shader scaleY;
    uniform float2 origin; uniform float2 frame;
    uniform int uChannel; uniform int vChannel; uniform int flipV; uniform int edge;
    float channel(float4 rgba, int which) {
      if (which == 0) return rgba.r;
      if (which == 1) return rgba.g;
      if (which == 2) return rgba.b;
      if (which == 3) return rgba.a;
      if (which == 9) return dot(rgba.rgb,float3(.2126,.7152,.0722));
      float3 rgb = clamp(rgba.rgb,0,1);
      rgb = float3(encode(rgb.r),encode(rgb.g),encode(rgb.b));
      float3 hsl = extract_hsl(rgb);
      float value = max(rgb.r,max(rgb.g,rgb.b));
      if (which == 4) return hsl.x;
      if (which == 5) return hsl.y;
      if (which == 6) return hsl.z;
      if (which == 7) return value > 0 ? clamp(2*(value-hsl.z)/value,0,1) : 0;
      return value;
    }
    half4 main(float2 p) {
      float2 original = (p-origin)/frame;
      if (any(lessThan(original,float2(0))) || any(greaterThanEqual(original,float2(1)))) return half4(0);
      float4 pass = float4(uv.eval(original));
      // The pass is data. Unassociate RGB, but never use its alpha as an opacity mask:
      // alpha itself is a valid coordinate, including zero. Zero-alpha RGB is read as stored.
      float4 rgba = float4(pass.a > 0 ? pass.rgb/pass.a : pass.rgb,pass.a);
      float2 q = float2(channel(rgba,uChannel),channel(rgba,vChannel));
      if (flipV != 0) q.y = 1-q.y;
      q -= .5 + float2(offsetX.eval(p).r,offsetY.eval(p).r);
      float a = rotation.eval(p).r*.017453292519943295;
      q = float2(cos(a)*q.x+sin(a)*q.y,-sin(a)*q.x+cos(a)*q.y);
      q = q/max(float2(.01),float2(scaleX.eval(p).r,scaleY.eval(p).r))+.5;
      q = mix(original,q,clamp(amount.eval(p).r,0,1));
      if (edge == 0 && (any(lessThan(q,float2(0))) || any(greaterThanEqual(q,float2(1))))) return half4(0);
      if (edge == 2) q = fract(q);
      else if (edge == 3) q = 1-abs(mod(q,2)-1);
      q = clamp(q*frame,float2(.5),max(float2(.5),frame-.5));
      return image.eval(origin+q);
    }
  )";
  auto result = SkRuntimeEffect::MakeForShader(SkString(source.c_str()));
  if (!result.effect) std::fprintf(stderr,"ST Map: %s\n",result.errorText.c_str());
  return result.effect;
}
}
sk_sp<SkShader> st_map_shader(SkSurface& target, const core::EvaluatedEffect& effect,
    core::Rect bounds, core::Rect source_bounds, double scale, core::EvaluationQuality quality,
    const sk_sp<SkImage>& input, SceneDrawMetrics& metrics, const GraphSideImage& wired_source) {
  if (!input) return {};
  const auto original = input->makeShader(SkTileMode::kDecal,SkTileMode::kDecal,SkSamplingOptions(SkFilterMode::kLinear));
  // A wired FX Graph UV Source lies in the input's raster and is read like the stack's
  // previous result (its scene is not captured).
  const bool wired = wired_source.wired;
  if (!wired && effect.st_map_source && !effect.st_map_scene) return original;
  if (!effect.st_map_source_bounds.empty()) source_bounds = effect.st_map_source_bounds;
  if (source_bounds.empty()) return original;
  const auto& s = effect.st_map;
  core::Point frame{s.frame_width,s.frame_height}, origin=effect.st_map_origin;
  if (!effect.st_map_scene) origin={source_bounds.x+source_bounds.width*.5,source_bounds.y+source_bounds.height*.5};
  if (frame.x == 0 || frame.y == 0) {
    core::Rect extent = source_bounds;
    if (effect.st_map_scene) {
      extent = {};
      for (const auto& item : effect.st_map_scene->items) extent=core::united(extent,item.visual_bounds);
      for (const auto& scope : effect.st_map_scene->paint_scopes) extent=core::united(extent,scope.visual_bounds);
    }
    if (extent.empty()) return original;
    if (frame.x == 0) { frame.x=extent.width; origin.x=extent.x+extent.width*.5; }
    if (frame.y == 0) { frame.y=extent.height; origin.y=extent.y+extent.height*.5; }
  }
  // With no reference, reuse the already-rendered preceding stack stage.
  auto pass = wired ? wired_source.image : effect.st_map_scene
      ? surface_source_image(target,effect.st_map_scene,origin,frame,quality,metrics) : input;
  if (!pass && !wired) return {};
  static const auto runtime = compile_st_map();
  if (!runtime) return {};
  SkRuntimeEffectBuilder builder(runtime);
  builder.child("image") = original;
  if (pass) {
    auto matrix = SkMatrix::Scale(1.f/pass->width(),1.f/pass->height());
    if (!effect.st_map_scene) {
      matrix.setScaleTranslate(float(1/(frame.x*scale)),float(1/(frame.y*scale)),
          float((bounds.x-origin.x+frame.x*.5)/frame.x),
          float((bounds.y-origin.y+frame.y*.5)/frame.y));
    }
    builder.child("uv") = pass->makeRawShader(SkTileMode::kClamp,SkTileMode::kClamp,SkSamplingOptions(SkFilterMode::kLinear),&matrix);
  } else {
    // A transparent wired UV Source reads (0, 0) everywhere.
    builder.child("uv") = SkShaders::Color(SK_ColorTRANSPARENT);
  }
  const auto bind = [&](const char* child, const char* property, double value) {
    auto shader = effect_parameter(effect,property,value,bounds,scale);
    if (!shader) return false;
    builder.child(child) = std::move(shader); return true;
  };
  if (!bind("amount","st_map.amount",s.amount) || !bind("offsetX","st_map.offset_x",s.offset_x) ||
      !bind("offsetY","st_map.offset_y",s.offset_y) || !bind("rotation","st_map.rotation",s.rotation) ||
      !bind("scaleX","st_map.scale_x",s.scale_x) || !bind("scaleY","st_map.scale_y",s.scale_y)) return {};
  builder.uniform("origin") = SkV2{float((source_bounds.x-bounds.x)*scale),float((source_bounds.y-bounds.y)*scale)};
  builder.uniform("frame") = SkV2{float(source_bounds.width*scale),float(source_bounds.height*scale)};
  builder.uniform("uChannel") = int(s.u_channel); builder.uniform("vChannel") = int(s.v_channel);
  builder.uniform("flipV") = s.flip_v ? 1 : 0; builder.uniform("edge") = int(s.edge);
  return builder.makeShader();
}
} // namespace vecto::renderer::detail
