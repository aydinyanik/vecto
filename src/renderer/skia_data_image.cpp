#include "skia_data_image.hpp"

#include "skia_scene_draw.hpp"
#include "skia_stage_surfaces.hpp"

#include "vecto/core/evaluated_effect.hpp"

#include "include/core/SkCanvas.h"
#include "include/core/SkColorFilter.h"
#include "include/core/SkColorSpace.h"
#include "include/core/SkImage.h"
#include "include/core/SkPaint.h"
#include "include/core/SkSurface.h"
#include "include/effects/SkRuntimeEffect.h"
#include "include/gpu/ganesh/GrRecordingContext.h"

namespace vecto::renderer::detail {
namespace {

// The conversions between working color and Data numbers. Working values are linear and
// premultiplied, so transparent areas give 0; every result is opaque grey.
// The RGB modes keep three numbers (Data RGB, MAT-005e): `show_rgb` shows numbers as encoded
// color, `color_rgb` shows a Color image at a Data RGB output, `encoded_rgb` turns a Color image
// into its encoded channels.
enum class DataMode { encoded_luminance, value, show, show_color, show_rgb, color_rgb, encoded_rgb };

// `half_grid`: the result is stored in half floats. Numbers are then rounded to the nearest half
// float here, because the GPU may round its half-float writes toward zero (a 50 % grey would store
// 0.49976 instead of 0.5, MAT-005e).
sk_sp<SkColorFilter> data_filter(DataMode mode, bool half_grid) {
  static const auto effect = [] {
    return SkRuntimeEffect::MakeForColorFilter(SkString(R"(
      uniform float mode;
      uniform float half_grid;
      // Written so that 1 encodes and decodes to exactly 1.
      float encode(float c) { return c <= 0.0031308 ? c * 12.92 : 1.0 + 1.055 * (pow(c, 1.0 / 2.4) - 1.0); }
      float decode(float c) { return c <= 0.04045 ? c / 12.92 : pow((c + 0.055) / 1.055, 2.4); }
      float to_half(float v) {
        float a = abs(v);
        if (half_grid < 0.5 || a < 0.00006103515625) return v;
        float step = exp2(floor(log2(a)) - 10.0);
        return sign(v) * floor(a / step + 0.5) * step;
      }
      float4 stored(float3 rgb) { return float4(to_half(rgb.r), to_half(rgb.g), to_half(rgb.b), 1.0); }
      float4 main(float4 pixel) {
        float3 rgb = max(pixel.rgb, float3(0.0));
        if (mode > 5.5) return stored(float3(encode(rgb.r), encode(rgb.g), encode(rgb.b)));
        if (mode > 4.5) return float4(rgb, 1.0);
        if (mode > 3.5) return float4(decode(rgb.r), decode(rgb.g), decode(rgb.b), 1.0);
        float luminance = max(dot(pixel.rgb, float3(0.2126, 0.7152, 0.0722)), 0.0);
        float v = pixel.r;
        if (mode < 0.5) v = encode(luminance);
        else if (mode < 1.5) v = pixel.r;
        else if (mode < 2.5) v = decode(max(v, 0.0));
        else v = luminance;
        return stored(float3(v));
      })")).effect;
  }();
  if (!effect) return {};
  SkRuntimeColorFilterBuilder builder(effect);
  builder.uniform("mode") = static_cast<float>(static_cast<int>(mode));
  builder.uniform("half_grid") = half_grid ? 1.0F : 0.0F;
  return builder.makeColorFilter();
}

bool half_floats(const SkSurface& surface) {
  return surface.imageInfo().colorType() == kRGBA_F16_SkColorType;
}

// Replaces `current` with itself drawn through `mode`.
bool convert(sk_sp<SkSurface>& current, StageSurfaces& surfaces, DataMode mode) {
  if (!current) return false;
  auto next = surfaces.acquire(current->width(), current->height());
  const auto filter = next ? data_filter(mode, half_floats(*next)) : nullptr;
  if (!filter || !next) return false;
  SkPaint paint;
  paint.setBlendMode(SkBlendMode::kSrc);
  paint.setColorFilter(filter);
  next->getCanvas()->drawImage(current->makeImageSnapshot(), 0, 0, SkSamplingOptions{}, &paint);
  surfaces.replace(current, std::move(next));
  return true;
}

bool supported(SkSurface& like, SkColorType type) {
  // Raster surfaces: only R8, decided by making the surface (16-bit narrowing is a GPU conversion).
  auto* context = like.recordingContext();
  // The backend's own render and sample support: colorTypeSupportedAsSurface() refuses every
  // 16-bit one-channel type by name, although Ganesh renders R16 float where the format is.
  return context ? context->maxSurfaceSampleCountForColorType(type) > 0 && context->colorTypeSupportedAsImage(type)
                 : type == kR8_unorm_SkColorType;
}

}  // namespace

bool convert_to_data(sk_sp<SkSurface>& current, StageSurfaces& surfaces, DataConversion conversion) {
  return convert(current, surfaces,
                 conversion == DataConversion::value ? DataMode::value : DataMode::encoded_luminance);
}

bool show_data(sk_sp<SkSurface>& current, StageSurfaces& surfaces, bool from_color, bool rgb, bool values) {
  if (values) {
    // A Data image already holds its numbers; a Color image becomes its encoded value(s).
    if (!from_color) return true;
    return convert(current, surfaces, rgb ? DataMode::encoded_rgb : DataMode::encoded_luminance);
  }
  if (rgb) return convert(current, surfaces, from_color ? DataMode::color_rgb : DataMode::show_rgb);
  return convert(current, surfaces, from_color ? DataMode::show_color : DataMode::show);
}

sk_sp<SkImage> reinterpret_image(const sk_sp<SkImage>& image, StageSurfaces& surfaces, bool to_data) {
  if (!image) return image;
  // Not returned to the pool: the snapshot is read later by the step.
  auto surface = surfaces.acquire(image->width(), image->height());
  const auto filter = surface ? data_filter(to_data ? DataMode::encoded_luminance : DataMode::show, half_floats(*surface))
                              : nullptr;
  if (!filter || !surface) return nullptr;
  SkPaint paint;
  paint.setBlendMode(SkBlendMode::kSrc);
  paint.setColorFilter(filter);
  surface->getCanvas()->drawImage(image, 0, 0, SkSamplingOptions{}, &paint);
  return surface->makeImageSnapshot();
}

const core::EvaluatedEffect& data_effect_view(const core::EvaluatedEffect& effect, core::EvaluatedEffect& scratch) {
  if (effect.blur_color_space == core::BlendColorSpace::linear_srgb) return effect;
  scratch = effect;
  scratch.blur_color_space = core::BlendColorSpace::linear_srgb;
  return scratch;
}

SkColorType data_storage_type(SkSurface& like, int bits) {
  if (bits == 8 && supported(like, kR8_unorm_SkColorType)) return kR8_unorm_SkColorType;
  if (supported(like, kR16_float_SkColorType)) return kR16_float_SkColorType;
  return kUnknown_SkColorType;
}

namespace {

// `image`'s first channel drawn into a new one-channel image of `type`, or null.
sk_sp<SkImage> one_channel(SkSurface& like, const sk_sp<SkImage>& image, SkColorType type) {
  if (type == kR8_unorm_SkColorType) {
    auto surface = like.makeSurface(SkImageInfo::Make(image->width(), image->height(), type, kOpaque_SkAlphaType));
    if (!surface) return nullptr;
    SkPaint paint;
    paint.setBlendMode(SkBlendMode::kSrc);
    surface->getCanvas()->drawImage(image, 0, 0, SkSamplingOptions{}, &paint);
    return surface->makeImageSnapshot();
  }
  // Ganesh makes no SkSurface of a 16-bit one-channel type (Device::Make refuses them by name),
  // but converts a GPU image into one with a single draw on the GPU, no readback.
  auto* recorder = like.recordingContext() ? like.recordingContext()->asRecorder() : nullptr;
  // It needs a target color space. Skia reads untagged images as sRGB, so sRGB keeps the values
  // unchanged both here and when the result is drawn into an untagged working surface.
  auto narrowed = recorder ? image->makeColorTypeAndColorSpace(recorder, type, SkColorSpace::MakeSRGB(),
                                                               SkImage::RequiredProperties{})
                           : nullptr;
  return narrowed && narrowed->colorType() == type ? narrowed : nullptr;
}

}  // namespace

sk_sp<SkImage> narrow_data_image(SkSurface& like, const sk_sp<SkImage>& image, int bits, SceneDrawMetrics& metrics) {
  if (!image) return image;
  const auto type = data_storage_type(like, bits);
  auto narrowed = type == kUnknown_SkColorType ? nullptr : one_channel(like, image, type);
  if (!narrowed && type == kR8_unorm_SkColorType) narrowed = one_channel(like, image, kR16_float_SkColorType);
  if (!narrowed) {
    // The fallback changes memory only, never values.
    ++metrics.fx_graph_data_format_fallbacks;
    return image;
  }
  ++metrics.fx_graph_single_channel_kept;
  return narrowed;
}

bool single_channel_data_image(const SkImage& image) {
  return image.colorType() == kR16_float_SkColorType || image.colorType() == kR8_unorm_SkColorType;
}

void draw_kept_image(SkCanvas& canvas, const sk_sp<SkImage>& image, float x, float y) {
  if (!image) return;
  if (!single_channel_data_image(*image)) {
    canvas.drawImage(image, x, y);
    return;
  }
  // The number into every color channel, opaque; no clamping, so values outside 0..1 survive.
  const float matrix[20] = {1, 0, 0, 0, 0,
                            1, 0, 0, 0, 0,
                            1, 0, 0, 0, 0,
                            0, 0, 0, 0, 1};
  SkPaint paint;
  paint.setBlendMode(SkBlendMode::kSrc);
  paint.setColorFilter(SkColorFilters::Matrix(matrix, SkColorFilters::Clamp::kNo));
  canvas.drawImage(image, x, y, SkSamplingOptions{}, &paint);
}

}  // namespace vecto::renderer::detail
