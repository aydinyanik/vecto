#include "skia_flood_fill.hpp"
#include "flood_fill_compute.hpp"
#include "skia_color_adjustment_math.inc"
#include "skia_effect_parameter.hpp"
#include "skia_effect_wrap.hpp"
#include "skia_height_source_sksl.hpp"
#include "skia_light_alpha_sksl.hpp"
#include "skia_scene_draw_internal.hpp"
#include "skia_working_color.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/evaluated_effect.hpp"
#include "include/core/SkCanvas.h"
#include "include/core/SkImage.h"
#include "include/core/SkPaint.h"
#include "include/core/SkSamplingOptions.h"
#include "include/core/SkShader.h"
#include "include/core/SkSurface.h"
#include "include/effects/SkRuntimeEffect.h"
#include "include/gpu/ganesh/SkSurfaceGanesh.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <optional>
#include <string>
#include <string_view>

// Flood Fill runs in three steps. A classify pass renders the labelling image: in
// Mask mode a flag for pixels whose Source Channel is above the (Field-varied)
// Threshold, in Color mode the input itself; for Gradient with Fields a second pass
// renders Angle and Angle Variation. Both sample the stage raster through the cell
// mapping, which is the identity outside a wrapping Pattern. The compute program
// (flood_fill_compute.hlsl) labels the image and writes one value per island; the
// returned shader maps every stage pixel into that value image and applies the
// input's alpha.
namespace vecto::renderer::detail {
namespace {
constexpr std::string_view kClassifySource = R"(
  uniform shader image; uniform shader threshold;
  uniform float4 toRaster; uniform float2 toRasterOffset;
  uniform int source; uniform int colorIslands;
  half4 main(float2 q) {
    float2 p = float2(toRaster.x * q.x + toRaster.z * q.y, toRaster.y * q.x + toRaster.w * q.y) + toRasterOffset;
    float4 c = float4(image.eval(p));
    if (colorIslands != 0) return half4(c);
    float flag = heightSource(c, source) > float(threshold.eval(p).r) ? 1 : 0;
    return half4(flag * c.a, 0, 0, c.a);
  }
)";

constexpr std::string_view kParamsSource = R"(
  uniform shader angle; uniform shader variation;
  uniform float4 toRaster; uniform float2 toRasterOffset;
  half4 main(float2 q) {
    float2 p = float2(toRaster.x * q.x + toRaster.z * q.y, toRaster.y * q.x + toRaster.w * q.y) + toRasterOffset;
    // Turns keep the angle exact in half precision; only the angle modulo 360 matters.
    return half4(fract(float(angle.eval(p).r) / 360), clamp(float(variation.eval(p).r) / 180, 0, 1), 0, 1);
  }
)";

// Stage pixels into the value image: through the lattice (as the FX wrap shader) on
// the axes that wrap, nearest cell pixel, times the input's alpha.
constexpr std::string_view kComposeSource = R"(
  uniform shader values; uniform shader image;
  uniform float4 toCell; uniform float2 toCellOffset;
  uniform float2 size; uniform float2 shift; uniform float2 wraps;
  half4 main(float2 p) {
    float a = float(image.eval(p).a);
    if (a <= 0) return half4(0);
    float2 q = float2(toCell.x * p.x + toCell.z * p.y, toCell.y * p.x + toCell.w * p.y) + toCellOffset;
    if (shift.y == 0) {
      if (wraps.y > .5) { float row = floor(q.y / size.y); q -= row * float2(shift.x, size.y); }
      if (wraps.x > .5) q.x -= floor(q.x / size.x) * size.x;
    } else {
      if (wraps.x > .5) { float column = floor(q.x / size.x); q -= column * float2(size.x, shift.y); }
      if (wraps.y > .5) q.y -= floor(q.y / size.y) * size.y;
    }
    q = clamp(floor(q), float2(0), size - 1) + .5;
    return half4(values.eval(q).rgb * a, a);
  }
)";

sk_sp<SkRuntimeEffect> compile(std::string_view source) {
  const auto text = std::string(kLightAlphaSksl) + kColorAdjustmentMath + kHeightSourceSksl + std::string(source);
  auto result = SkRuntimeEffect::MakeForShader(SkString(text.c_str()));
  if (!result.effect) std::fprintf(stderr, "Flood Fill FX: %s\n", result.errorText.c_str());
  return std::move(result.effect);
}

bool field_mapped(const core::EvaluatedEffect& effect, std::string_view property) {
  return std::ranges::any_of(effect.parameter_maps, [&](const auto& map) { return map.property == property; });
}

void set_affine(SkRuntimeEffectBuilder& builder, const char* linear, const char* offset,
                const core::AffineTransform& m) {
  builder.uniform(linear) = SkV4{float(m.a), float(m.b), float(m.c), float(m.d)};
  builder.uniform(offset) = SkV2{float(m.tx), float(m.ty)};
}

sk_sp<SkImage> render_pass(SkSurface& target, int width, int height, sk_sp<SkShader> shader,
                           SceneDrawMetrics& metrics) {
  auto surface = SkSurfaces::RenderTarget(target.recordingContext(), skgpu::Budgeted::kYes,
                                          working_info(width, height), 0, kTopLeft_GrSurfaceOrigin, nullptr);
  if (!surface || !shader) return nullptr;
  ++metrics.effect_surface_allocations;
  metrics.largest_effect_surface_bytes =
      std::max(metrics.largest_effect_surface_bytes, std::size_t(width) * std::size_t(height) * 8);
  SkPaint paint;
  paint.setBlendMode(SkBlendMode::kSrc);
  paint.setShader(std::move(shader));
  surface->getCanvas()->drawPaint(paint);
  ++metrics.draw_calls;
  return surface->makeImageSnapshot();
}

// The largest torus cell, matching the buffer layout's uint32 addressing.
constexpr double kMaximumCellPixels = 4096.0 * 4096.0;
} // namespace

sk_sp<SkShader> flood_fill_shader(SkSurface& target, const core::EvaluatedEffect& effect, core::Rect bounds,
    double scale, const EffectWrap* wrap, const sk_sp<SkImage>& input, SceneDrawMetrics& metrics) {
  if (!input || !(scale > 0) || !target.recordingContext()) return nullptr;
  const auto& settings = effect.flood_fill;
  static const auto classify_runtime = compile(kClassifySource);
  static const auto params_runtime = compile(kParamsSource);
  static const auto compose_runtime = compile(kComposeSource);
  if (!classify_runtime || !params_runtime || !compose_runtime) return nullptr;

  const auto cell = wrap ? wrap->cell(bounds, scale, effect.type, effect.wrap_edges, kMaximumCellPixels)
                         : std::nullopt;
  const int width = cell ? cell->width : input->width();
  const int height = cell ? cell->height : input->height();
  const auto cell_to_raster = cell ? cell->cell_to_raster : core::AffineTransform{};
  const auto raster_to_cell = core::inverse(cell_to_raster);
  if (!raster_to_cell) return nullptr;
  const auto parameter = [&](std::string_view property, double base) {
    return effect_parameter(effect, property, base, bounds, scale);
  };
  const auto sampling = cell ? SkSamplingOptions(SkFilterMode::kLinear) : SkSamplingOptions{};

  SkRuntimeShaderBuilder classify(classify_runtime);
  classify.child("image") = input->makeRawShader(SkTileMode::kDecal, SkTileMode::kDecal, sampling);
  classify.child("threshold") = parameter("flood_fill.threshold", settings.threshold);
  set_affine(classify, "toRaster", "toRasterOffset", cell_to_raster);
  classify.uniform("source") = int(settings.source);
  classify.uniform("colorIslands") = settings.islands == core::FloodFillIslands::color ? 1 : 0;
  const auto classified = render_pass(target, width, height, classify.makeShader(), metrics);
  if (!classified) return nullptr;

  const bool gradient = settings.output == core::FloodFillOutput::gradient;
  const bool fields = gradient && (field_mapped(effect, "flood_fill.angle") ||
                                   field_mapped(effect, "flood_fill.angle_variation"));
  sk_sp<SkImage> params;
  if (fields) {
    SkRuntimeShaderBuilder builder(params_runtime);
    builder.child("angle") = parameter("flood_fill.angle", settings.angle);
    builder.child("variation") = parameter("flood_fill.angle_variation", settings.angle_variation);
    set_affine(builder, "toRaster", "toRasterOffset", cell_to_raster);
    params = render_pass(target, width, height, builder.makeShader(), metrics);
    if (!params) return nullptr;
  }

  auto dispatch = flood_fill_dispatch({.width = width, .height = height, .wrap_x = cell && cell->wrap_x,
      .wrap_y = cell && cell->wrap_y, .gradient = gradient, .params = fields});
  if (dispatch.width == 0) return nullptr;
  dispatch.mode = settings.islands == core::FloodFillIslands::color ? 1 : 0;
  dispatch.output_kind = std::uint32_t(settings.output);
  dispatch.seed = std::uint32_t(settings.seed);
  dispatch.tolerance = float(settings.color_tolerance);
  dispatch.angle = float(settings.angle);
  dispatch.variation = float(settings.angle_variation);
  dispatch.center_scale_x = float(1.0 / width);
  dispatch.center_scale_y = float(1.0 / height);
  // Minimum Area and the random key in cell pixels: owner-local units outside a
  // Pattern, Pattern-local units (tile centered on the origin) inside one.
  double pixel_area = 1 / (scale * scale);
  if (cell) {
    const double unit_x = cell->tile_width / width, unit_y = cell->tile_height / height;
    pixel_area = cell->owner_area_scale * unit_x * unit_y;
    dispatch.shift_x = cell->shift_x;
    dispatch.shift_y = cell->shift_y;
    dispatch.key_scale_x = float(unit_x);
    dispatch.key_scale_y = float(unit_y);
    dispatch.key_offset_x = float(-cell->tile_width * .5);
    dispatch.key_offset_y = float(-cell->tile_height * .5);
  } else {
    dispatch.key_scale_x = dispatch.key_scale_y = float(1 / scale);
    dispatch.key_offset_x = float(bounds.x);
    dispatch.key_offset_y = float(bounds.y);
  }
  dispatch.minimum_units = float(std::min(settings.minimum_area / pixel_area * 255.0, 4.0e9));

  auto values_surface = SkSurfaces::RenderTarget(target.recordingContext(), skgpu::Budgeted::kYes,
      working_info(width, height), 0, kTopLeft_GrSurfaceOrigin, nullptr);
  if (!values_surface) return nullptr;
  ++metrics.effect_surface_allocations;
  if (!flood_fill_compute(*values_surface, classified, params, dispatch)) return nullptr;
  const auto values = values_surface->makeImageSnapshot();
  if (!values) return nullptr;

  SkRuntimeShaderBuilder compose(compose_runtime);
  compose.child("values") = values->makeRawShader(SkTileMode::kClamp, SkTileMode::kClamp, SkSamplingOptions{});
  compose.child("image") = input->makeRawShader(SkTileMode::kDecal, SkTileMode::kDecal, SkSamplingOptions{});
  set_affine(compose, "toCell", "toCellOffset", *raster_to_cell);
  compose.uniform("size") = SkV2{float(width), float(height)};
  compose.uniform("shift") = SkV2{float(dispatch.shift_x), float(dispatch.shift_y)};
  compose.uniform("wraps") = SkV2{cell && cell->wrap_x ? 1.0F : 0.0F, cell && cell->wrap_y ? 1.0F : 0.0F};
  return compose.makeShader();
}
} // namespace vecto::renderer::detail
