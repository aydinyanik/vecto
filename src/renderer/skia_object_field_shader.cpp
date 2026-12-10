#include "skia_object_field_shader.hpp"

#include "skia_render_caches.hpp"
#include "skia_scene_draw_internal.hpp"
#include "vecto/core/evaluated_object_field.hpp"

#include "include/core/SkCanvas.h"
#include "include/core/SkColorSpace.h"
#include "include/core/SkImage.h"
#include "include/core/SkMatrix.h"
#include "include/core/SkPaint.h"
#include "include/core/SkPicture.h"
#include "include/core/SkPictureRecorder.h"
#include "include/core/SkSamplingOptions.h"
#include "include/core/SkShader.h"
#include "include/core/SkTileMode.h"
#include "include/effects/SkImageFilters.h"
#include "include/effects/SkRuntimeEffect.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include "skia_artwork_antialias.hpp"

namespace vecto::renderer::detail {
namespace {

sk_sp<SkRuntimeEffect> compile(const char* source) {
  auto compiled = SkRuntimeEffect::MakeForShader(SkString(source));
  if (!compiled.effect) std::fprintf(stderr, "Object Field shader: %s\n", compiled.errorText.c_str());
  return std::move(compiled.effect);
}

// One object's signals at an owner-local point: X, Y and scalar in RGB, before coverage.
sk_sp<SkShader> shape_shader(const core::EvaluatedObjectFieldProgram& program, const core::EvaluatedObjectFieldShape& shape) {
  static const auto runtime = compile(R"(
    uniform float3 ax; uniform float3 ay; uniform float constant;
    uniform int scalarMode; uniform int whole; uniform int coverage;
    uniform float inLow; uniform float inSpan; uniform int invert;
    float signal(float v) {
      float s = abs(inSpan) > 1e-12 ? clamp((v - inLow) / inSpan, 0, 1) : (v >= inLow ? 1 : 0);
      return invert != 0 ? 1 - s : s;
    }
    half4 main(float2 p) {
      float2 v = float2(ax.x * p.x + ax.y * p.y + ax.z, ay.x * p.x + ay.y * p.y + ay.z);
      float s = scalarMode == 0 ? constant : scalarMode == 1 ? v.x : scalarMode == 2 ? v.y :
          scalarMode == 3 ? length(v) : degrees(atan(v.y, v.x));
      float scalar = coverage != 0 ? 1 : signal(s);
      float2 vector = whole != 0 ? float2(signal(v.x), signal(v.y)) : float2(scalar);
      return half4(half2(vector), half(scalar), 1);
    }
  )");
  if (!runtime) return nullptr;
  SkRuntimeShaderBuilder builder(runtime);
  const auto& m = shape.value;
  builder.uniform("ax") = SkV3{float(m.a), float(m.c), float(m.tx)};
  builder.uniform("ay") = SkV3{float(m.b), float(m.d), float(m.ty)};
  builder.uniform("constant") = float(shape.constant);
  builder.uniform("scalarMode") = int(program.scalar);
  builder.uniform("whole") = program.whole ? 1 : 0;
  builder.uniform("coverage") = program.coverage ? 1 : 0;
  builder.uniform("inLow") = float(program.input_low);
  builder.uniform("inSpan") = float(program.input_high - program.input_low);
  builder.uniform("invert") = program.invert ? 1 : 0;
  return builder.makeShader();
}

// The premultiplied (signals × weight, weight) texture: every outline with the shared soft
// edge, composited source-over in stacking order, then smoothed by Blur. Drawn lazily by
// the GPU when first sampled.
sk_sp<SkImage> field_image(const core::EvaluatedObjectFieldProgram& program, core::Rect field_bounds, double scale,
                           double& raster_scale) {
  const double longest = std::max(field_bounds.width, field_bounds.height) * scale;
  raster_scale = longest > 8192 ? scale * 8192 / longest : scale;
  const int width = std::max(1, int(std::ceil(field_bounds.width * raster_scale)));
  const int height = std::max(1, int(std::ceil(field_bounds.height * raster_scale)));
  SkPictureRecorder recorder;
  auto* canvas = recorder.beginRecording(SkRect::MakeWH(float(width), float(height)));
  canvas->scale(float(raster_scale), float(raster_scale));
  canvas->translate(float(-field_bounds.x), float(-field_bounds.y));
  // One float-precision Gaussian over the composite softens the grown outlines and Blur
  // together (an 8-bit coverage mask filter would band the falloff).
  const double sigma = std::hypot(program.spread_sigma, program.blur_sigma);
  if (sigma > 0) {
    SkPaint layer;
    layer.setImageFilter(SkImageFilters::Blur(float(sigma), float(sigma), nullptr));
    canvas->saveLayer(nullptr, &layer);
  }
  for (const auto& shape : program.shapes) {
    if (!shape.outline) continue;
    SkPaint paint;
    paint.setAntiAlias(artwork_antialias());
    paint.setShader(shape_shader(program, shape));
    if (program.grow > 0) {
      paint.setStyle(SkPaint::kStrokeAndFill_Style);
      paint.setStrokeWidth(float(2 * program.grow));
      paint.setStrokeJoin(SkPaint::kRound_Join);
    }
    canvas->drawPath(sk_path(*shape.outline), paint);
  }
  if (sigma > 0) canvas->restore();
  // F16 requires a color space; signals come from runtime shaders in that working space,
  // so linear sRGB stores them unchanged and the raw shader reads them back untouched.
  return SkImages::DeferredFromPicture(recorder.finishRecordingAsPicture(), {width, height}, nullptr, nullptr,
                                       SkImages::BitDepth::kF16, SkColorSpace::MakeSRGBLinear());
}

struct CachedFieldImage final {
  std::shared_ptr<const core::EvaluatedObjectFieldProgram> program;
  core::Rect bounds;
  double scale{}, raster_scale{};
  sk_sp<SkImage> image;
};

// X and Y parameters, and unchanged frames, share one drawn texture.
sk_sp<SkImage> cached_field_image(const std::shared_ptr<const core::EvaluatedObjectFieldProgram>& program,
                                  core::Rect bounds, double scale, double& raster_scale) {
  struct Cache { std::array<CachedFieldImage, 8> entries; std::size_t next{}; };
  auto& cache = render_caches().get<Cache>();
  for (const auto& entry : cache.entries)
    if (entry.image && entry.bounds == bounds && entry.scale == scale &&
        (entry.program == program || *entry.program == *program)) {
      raster_scale = entry.raster_scale;
      return entry.image;
    }
  auto image = field_image(*program, bounds, scale, raster_scale);
  cache.entries[cache.next] = {program, bounds, scale, raster_scale, image};
  cache.next = (cache.next + 1) % cache.entries.size();
  return image;
}

}  // namespace

sk_sp<SkShader> object_field_parameter_shader(const core::EvaluatedObjectFieldParameter& parameter,
    core::Rect field_bounds, core::Rect bounds, double scale, double multiplier) {
  static const auto runtime = compile(R"(
    uniform shader field;
    uniform int channel; uniform int valueMode; uniform int coverage; uniform int blend;
    uniform float low; uniform float high; uniform float strength;
    uniform float base; uniform float neutral; uniform float minimum; uniform float maximum; uniform float multiplier;
    uniform float inLow; uniform float inSpan; uniform int invert;
    float signal(float v) {
      float s = abs(inSpan) > 1e-12 ? clamp((v - inLow) / inSpan, 0, 1) : (v >= inLow ? 1 : 0);
      return invert != 0 ? 1 - s : s;
    }
    // FieldBlendMode order: add, subtract, multiply, divide, minimum, maximum, difference,
    // exclude, replace, average, power.
    float operation(float current, float operand) {
      float r = current;
      if (blend == 0) r = current + operand;
      else if (blend == 1) r = current - operand;
      else if (blend == 2) r = current * operand;
      else if (blend == 3) r = abs(operand) > 1e-12 ? current / operand : current;
      else if (blend == 4) r = min(current, operand);
      else if (blend == 5) r = max(current, operand);
      else if (blend == 6) r = abs(current - operand);
      else if (blend == 7) r = current + operand - 2 * current * operand;
      else if (blend == 8) r = operand;
      else if (blend == 9) r = (current + operand) * 0.5;
      else r = pow(current, operand);
      return r;
    }
    float4 main(float2 p) {
      float4 c = field.eval(p);
      float w = c.a;
      float result;
      if (valueMode != 0) {
        // A Value blends from the incoming value by the soft weight.
        result = base;
        if (w > 1e-5) {
          float s = coverage != 0 ? signal(w) : (channel == 0 ? c.r : channel == 1 ? c.g : c.b) / w;
          result = base + strength * w * (operation(base, low + (high - low) * s) - base);
        }
      } else {
        // A Mask reads the signal already weighted, zero away from the objects.
        float sample = coverage != 0 ? signal(w) : c.b;
        float mask = 1 + strength * (operation(1, sample) - 1);
        result = neutral + (base - neutral) * clamp(mask, 0, 1);
      }
      return float4(clamp(result, minimum, maximum) * multiplier, 0, 0, 1);
    }
  )");
  if (!runtime || !parameter.program) return nullptr;
  double raster_scale = scale;
  const auto image = cached_field_image(parameter.program, field_bounds, scale, raster_scale);
  SkRuntimeShaderBuilder builder(runtime);
  if (image) {
    SkMatrix matrix;
    matrix.setScaleTranslate(float(scale / raster_scale), float(scale / raster_scale),
                             float((field_bounds.x - bounds.x) * scale), float((field_bounds.y - bounds.y) * scale));
    builder.child("field") = image->makeRawShader(SkTileMode::kDecal, SkTileMode::kDecal,
                                                  SkSamplingOptions(SkFilterMode::kLinear), &matrix);
  } else {
    builder.child("field") = SkShaders::Color(SK_ColorTRANSPARENT);
  }
  const auto& program = *parameter.program;
  builder.uniform("channel") = parameter.channel;
  builder.uniform("valueMode") = parameter.value ? 1 : 0;
  builder.uniform("coverage") = program.coverage ? 1 : 0;
  builder.uniform("blend") = int(parameter.blend);
  builder.uniform("low") = float(parameter.low);
  builder.uniform("high") = float(parameter.high);
  builder.uniform("strength") = float(parameter.strength);
  builder.uniform("base") = float(parameter.base);
  builder.uniform("neutral") = float(parameter.neutral);
  builder.uniform("minimum") = float(parameter.minimum);
  builder.uniform("maximum") = float(parameter.maximum);
  builder.uniform("multiplier") = float(multiplier);
  builder.uniform("inLow") = float(program.input_low);
  builder.uniform("inSpan") = float(program.input_high - program.input_low);
  builder.uniform("invert") = program.invert ? 1 : 0;
  return builder.makeShader();
}

}  // namespace vecto::renderer::detail
