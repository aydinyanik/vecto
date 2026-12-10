#include "skia_combine_channels.hpp"

#include "vecto/core/combine_channels_effect.hpp"
#include "vecto/core/evaluated_effect.hpp"

#include "include/core/SkCanvas.h"
#include "include/core/SkImage.h"
#include "include/core/SkM44.h"
#include "include/core/SkPaint.h"
#include "include/core/SkShader.h"
#include "include/core/SkSurface.h"
#include "include/effects/SkRuntimeEffect.h"

#include <cstddef>
#include <cstdint>

namespace vecto::renderer::detail {
namespace {

// Each output channel's number: a Data input's value (in every working channel), otherwise the
// Color input's encoded channel or encoded luminance, or its alpha as is. Working values are
// linear and premultiplied, so transparent areas give 0, as in skia_data_image.cpp. The result
// stores the numbers as encoded color, premultiplied by its alpha.
sk_sp<SkRuntimeEffect> combine_effect() {
  static const auto effect = SkRuntimeEffect::MakeForShader(SkString(R"(
    uniform shader redImage;
    uniform shader greenImage;
    uniform shader blueImage;
    uniform shader alphaImage;
    uniform float4 sources;
    uniform float4 data;
    uniform float alphaWired;

    float encode(float c) {
      c = max(c, 0.0);
      return c <= 0.0031308 ? c * 12.92 : 1.055 * pow(c, 1.0 / 2.4) - 0.055;
    }
    float decode(float c) {
      c = max(c, 0.0);
      return c <= 0.04045 ? c / 12.92 : pow((c + 0.055) / 1.055, 2.4);
    }
    float pick(float4 pixel, float source, float isData) {
      if (isData > 0.5) return pixel.r;
      if (source > 3.5) return encode(dot(pixel.rgb, float3(0.2126, 0.7152, 0.0722)));
      if (source > 2.5) return pixel.a;
      if (source > 1.5) return encode(pixel.b);
      if (source > 0.5) return encode(pixel.g);
      return encode(pixel.r);
    }
    half4 main(float2 xy) {
      float r = pick(float4(redImage.eval(xy)), sources.x, data.x);
      float g = pick(float4(greenImage.eval(xy)), sources.y, data.y);
      float b = pick(float4(blueImage.eval(xy)), sources.z, data.z);
      float a = 1.0;
      if (alphaWired > 0.5) a = clamp(pick(float4(alphaImage.eval(xy)), sources.w, data.w), 0.0, 1.0);
      return half4(half3(float3(decode(r), decode(g), decode(b)) * a), half(a));
    })"));
  return effect.effect;
}

sk_sp<SkShader> image_shader(const sk_sp<SkImage>& image) {
  if (!image) return SkShaders::Color(SK_ColorTRANSPARENT);
  return image->makeShader(SkTileMode::kDecal, SkTileMode::kDecal, SkSamplingOptions{});
}

float bit(std::uint32_t bits, std::size_t port) {
  return ((bits >> port) & 1U) != 0 ? 1.0F : 0.0F;
}

}  // namespace

bool draw_combine_channels(SkSurface& target, const core::EvaluatedEffect& effect, const sk_sp<SkImage>& red,
                           GraphSideImages sides) {
  const auto runtime = combine_effect();
  if (!runtime) return false;
  const auto side = [&](std::size_t index) { return index < sides.size() ? sides[index] : nullptr; };
  const auto alpha = graph_side_image(effect, sides, "combine_channels.alpha");
  SkRuntimeShaderBuilder builder(runtime);
  builder.child("redImage") = image_shader(red);
  builder.child("greenImage") = image_shader(side(0));
  builder.child("blueImage") = image_shader(side(1));
  builder.child("alphaImage") = image_shader(side(2));
  const auto& value = effect.combine_channels;
  builder.uniform("sources") = SkV4{static_cast<float>(value.red_source), static_cast<float>(value.green_source),
                                    static_cast<float>(value.blue_source), static_cast<float>(value.alpha_source)};
  const auto bits = effect.fx_graph_data_inputs;
  builder.uniform("data") = SkV4{bit(bits, 0), bit(bits, 1), bit(bits, 2), bit(bits, 3)};
  builder.uniform("alphaWired") = alpha.wired ? 1.0F : 0.0F;
  auto shader = builder.makeShader();
  if (!shader) return false;
  SkPaint paint;
  paint.setBlendMode(SkBlendMode::kSrc);
  paint.setShader(std::move(shader));
  target.getCanvas()->drawPaint(paint);
  return true;
}

}  // namespace vecto::renderer::detail
