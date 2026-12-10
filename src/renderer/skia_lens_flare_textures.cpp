#include "skia_lens_flare_textures.hpp"
#include "lens_flare_features_shader.hpp"
#include "skia_lens_flare_moon.hpp"
#include "skia_render_caches.hpp"
#include "skia_scene_draw.hpp"
#include "skia_scene_draw_internal.hpp"
#include "skia_working_color.hpp"
#include "vecto/core/evaluated_lens_flare.hpp"
#include "vecto/core/lens_flare_textures.hpp"
#include "include/core/SkBlender.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkData.h"
#include "include/core/SkImage.h"
#include "include/core/SkImageInfo.h"
#include "include/core/SkMatrix.h"
#include "include/core/SkPaint.h"
#include "include/core/SkSamplingOptions.h"
#include "include/core/SkShader.h"
#include "include/core/SkTileMode.h"
#include "include/effects/SkRuntimeEffect.h"
#include "include/gpu/ganesh/GrDirectContext.h"
#include "include/gpu/ganesh/SkImageGanesh.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <stdexcept>
#include <string>
#include <string_view>

namespace vecto::renderer::detail {
namespace {
// One Textured instance. The plain variant samples its three channel children at the
// pass-through coordinate (each child's local matrix maps the stage to its texture,
// red scaled out and blue in by the Chromatic Spread), so the GPU picks the mip level;
// the Bright Spots variant first moves and scales the coordinate by the light's spot.
//   occ = (Occlusion Response, light texel, follow, -)
//   lensShape = (Lens Sweep, its circles' distance, outward direction)
constexpr const char* kTextureEffect = R"(
  uniform shader red;
  uniform shader green;
  uniform shader blue;
  uniform shader visibility;
  uniform shader spotState;
  uniform shader spotColor;
  uniform float3 tint;
  uniform int encoded;
  uniform int mode;
  uniform int useVisibility;
  uniform float4 occ;
  uniform float2 center;
  uniform float4 lensShape;$MASK_UNIFORMS$
$LENS_SPACE$

  float occlusionGain(float response, float V) {
    return response > 0.0 ? pow(V, response) : 1.0;
  }

  float decode(float value) {
    return encoded != 0 ? value * value : value;
  }

  half4 main(float2 p) {
    float3 lit = tint;
    float V = 1.0;
    float2 at = float2(occ.y + 0.5, 0.5);
$SPOT$    // Lens Sweep (sweep, distance, outward): the texture and its mask bend together.
    if (lensShape.y > 0.0) p = center + ghostLensSpace(p - center, lensShape.zw, lensShape.x, lensShape.y);
    if (mode == 1) V = clamp(float(visibility.eval(float2(0.5)).r), 0.0, 1.0);
    if (mode == 2) V = clamp(float(visibility.eval(at).r), 0.0, 1.0);
    lit *= occlusionGain(occ.x, V);
    float3 c = float3(decode(float(red.eval(p).r)), decode(float(green.eval(p).g)), decode(float(blue.eval(p).b)));
    c *= lit;$MASK$
    float coverage = clamp(max(max(c.r, c.g), c.b), 0.0, 1.0);
    return half4(half3(c), half(coverage));
  }
)";

constexpr const char* kSpotCode = R"(    if (mode == 3) {
      half4 st = spotState.eval(at);
      if (float(st.a) <= 0.0) return half4(0);
      half4 sc = spotColor.eval(at);
      if (float(sc.a) < 0.5) return half4(0);
      float scale = max(float(st.b), 0.05);
      lit *= float3(sc.rgb) * float(st.a);
      p = center + (p - center - float2(st.rg) * occ.z) / scale;
      if (useVisibility != 0) V = clamp(float(visibility.eval(at).r), 0.0, 1.0);
    }
)";

// A ghost's Texture (LF-7) stays inside the ghost's aperture shape: a rounded polygon
// of `shape` = (radius, edge softness, blades, roundness) turned by `shapeFrame.x` with
// the ghost's aspect `shapeFrame.y`, as the flare shader draws ghosts.
constexpr const char* kMaskUniforms = R"(
  uniform float4 shape;
  uniform float2 shapeFrame;)";
constexpr const char* kMaskCode = R"(
    float2 m = p - center;
    float2 e = float2(m.x / shapeFrame.y, m.y);
    float scale = 1.0;
    if (shape.z >= 3.0) {
      float sector = 6.2831853 / shape.z;
      float t = mod(atan(e.y, e.x) - shapeFrame.x + 0.5 * sector, sector) - 0.5 * sector;
      scale = mix(cos(t) / cos(0.5 * sector), 1.0, shape.w);
    }
    float edge = max(shape.y, 0.001);
    c *= smoothstep(edge, -edge, length(e) * scale - shape.x);)";

const SkRuntimeEffect& texture_effect(bool spots, bool masked) {
  const auto make = [](bool with_spots, bool with_mask) {
    std::string source(kTextureEffect);
    const auto replace = [&](std::string_view marker, std::string_view code) {
      source.replace(source.find(marker), marker.size(), code);
    };
    replace("$SPOT$", with_spots ? kSpotCode : "");
    replace("$LENS_SPACE$", lens_flare_ghost_lens_space_code());
    replace("$MASK_UNIFORMS$", with_mask ? kMaskUniforms : "");
    replace("$MASK$", with_mask ? kMaskCode : "");
    auto result = SkRuntimeEffect::MakeForShader(SkString(source.c_str()));
    if (!result.effect)
      throw std::runtime_error("Lens Flare texture shader unavailable: " + std::string(result.errorText.c_str()));
    return result.effect;
  };
  if (masked) {
    static const auto plain = make(false, true);
    static const auto spotted = make(true, true);
    return spots ? *spotted : *plain;
  }
  static const auto plain = make(false, false);
  static const auto spotted = make(true, false);
  return spots ? *spotted : *plain;
}

// The bytes as an image: GPU-resident with mipmaps on a GPU canvas, raster otherwise.
struct OpticalCache final {
  const void* context{};
  std::array<sk_sp<SkImage>, core::kLensFlareOpticalTextures> images;
  std::array<std::uint64_t, core::kLensFlareOpticalTextures> used{};
  std::uint64_t clock{};
};
constexpr std::size_t kResidentOptical = 16;

struct SurfaceKey final {
  const void* context{};
  core::LensFlareSurface surface{};
  std::int32_t seed{};
  std::int32_t size{};
  friend bool operator==(const SurfaceKey&, const SurfaceKey&) = default;
};
struct SurfaceEntry final {
  SurfaceKey key;
  sk_sp<SkImage> image;
  std::uint64_t used{};
};
// Bounded at a few 2048 px masks (about 5.6 MB each with mipmaps). The least recently drawn
// leaves first, so flares that draw every frame never push each other out.
struct SurfaceCache final {
  std::array<SurfaceEntry, 8> entries;
  std::uint64_t clock{};
};

SkRect sk_rect(const core::Rect& rect) {
  return SkRect::MakeXYWH(float(rect.x), float(rect.y), float(rect.width), float(rect.height));
}
} // namespace

sk_sp<SkImage> upload_lens_flare_pixels(SkCanvas& canvas, const core::LensFlareTexturePixels& pixels, SceneDrawMetrics& metrics) {
  if (pixels.bytes.empty()) return {};
  const auto info = pixels.channels == 1
      ? SkImageInfo::MakeA8(pixels.width, pixels.height)
      : SkImageInfo::Make(pixels.width, pixels.height, kRGBA_8888_SkColorType, kPremul_SkAlphaType);
  auto data = SkData::MakeWithCopy(pixels.bytes.data(), pixels.bytes.size());
  auto raster = SkImages::RasterFromData(info, std::move(data), info.minRowBytes());
  if (!raster) return {};
  auto* direct = GrAsDirectContext(canvas.recordingContext());
  if (!direct) return raster;
  auto texture = SkImages::TextureFromImage(direct, raster, skgpu::Mipmapped::kYes, skgpu::Budgeted::kNo);
  if (!texture) return raster;
  ++metrics.image_uploads;
  metrics.image_upload_bytes += pixels.bytes.size();
  return texture;
}

sk_sp<SkImage> lens_flare_optical_image(SkCanvas& canvas, std::int32_t index, SceneDrawMetrics& metrics) {
  if (index < 0 || std::size_t(index) >= core::kLensFlareOpticalTextures) return {};
  auto& cache = render_caches().get<OpticalCache>();
  if (cache.context != canvas.recordingContext()) cache = OpticalCache{canvas.recordingContext()};
  const auto slot = std::size_t(index);
  cache.used[slot] = ++cache.clock;
  if (cache.images[slot]) return cache.images[slot];
  // Bounded: the least recently drawn texture leaves when more are resident.
  std::size_t resident = 0;
  for (const auto& image : cache.images) resident += image ? 1U : 0U;
  if (resident >= kResidentOptical) {
    std::size_t oldest = slot;
    for (std::size_t i = 0; i < cache.images.size(); ++i)
      if (cache.images[i] && (oldest == slot || cache.used[i] < cache.used[oldest])) oldest = i;
    cache.images[oldest].reset();
  }
  cache.images[slot] = upload_lens_flare_pixels(canvas, core::generate_lens_flare_optical_texture(slot, core::kLensFlareOpticalTextureSize),
                              metrics);
  return cache.images[slot];
}

sk_sp<SkImage> lens_flare_surface_image(SkCanvas& canvas, core::LensFlareSurface surface, std::int32_t seed,
                                        double stage_pixels,
                                        SceneDrawMetrics& metrics) {
  const std::int32_t size = stage_pixels > 1100 ? core::kLensFlareSurfaceTextureMaxSize : stage_pixels > 560 ? 1024 : 512;
  const SurfaceKey key{canvas.recordingContext(), surface, seed, size};
  auto& cache = render_caches().get<SurfaceCache>();
  ++cache.clock;
  auto* oldest = &cache.entries.front();
  for (auto& entry : cache.entries) {
    if (entry.image && entry.key == key) {
      entry.used = cache.clock;
      return entry.image;
    }
    if (entry.used < oldest->used) oldest = &entry;
  }
  auto image = upload_lens_flare_pixels(canvas, core::generate_lens_flare_surface_texture(surface, size, seed), metrics);
  *oldest = {key, image, cache.clock};
  return image;
}

void draw_lens_flare_textures(SkCanvas& canvas, const core::EvaluatedLensFlare& flare, const LensFlareTexturePass& pass,
                              SceneDrawMetrics& metrics) {
  using Mode = LensFlareTexturePass::Mode;
  const bool spots = pass.mode == Mode::spots;
  const auto transparent = SkShaders::Color(SK_ColorTRANSPARENT);
  const SkSamplingOptions sampling(SkFilterMode::kLinear, SkMipmapMode::kLinear);
  for (const auto& instance : flare.instances) {
    if (instance.kind == core::LensFlareInstanceKind::moon) {
      if (!spots) draw_lens_flare_moon(canvas, flare, instance, pass, metrics);
      continue;
    }
    if (instance.kind != core::LensFlareInstanceKind::texture || instance.radius <= 0) continue;
    // A document image (by element), else the built-in texture.
    sk_sp<SkImage> image;
    bool encoded = true;
    for (const auto& entry : flare.images)
      if (entry.element == instance.element) {
        image = resident_image(canvas, entry.image, metrics);
        encoded = false;
      }
    if (encoded) {
      // Texture None (LF-7) without an available image draws nothing.
      if (instance.texture < 0) continue;
      image = lens_flare_optical_image(canvas, instance.texture, metrics);
    }
    if (!image || image->width() <= 0 || image->height() <= 0) continue;

    const double image_aspect = double(image->width()) / image->height();
    const double half_height = instance.radius;
    const double half_width = instance.radius * std::max(instance.aspect, 1e-3) * image_aspect;
    const double spread = std::clamp(instance.chroma, 0., 1.) * .25;
    const std::array<double, 3> channel_scale{1. + spread, 1., std::max(.5, 1. - spread)};
    std::array<sk_sp<SkShader>, 3> channels;
    for (std::size_t c = 0; c < 3; ++c) {
      // Texture pixels -> artboard units: centred, scaled, turned to the instance.
      SkMatrix local = SkMatrix::Translate(float(instance.center.x), float(instance.center.y));
      local.preRotate(float(instance.angle * 180. / 3.14159265358979323846));
      local.preScale(float(2. * half_width * channel_scale[c] / image->width()),
                     float(2. * half_height * channel_scale[c] / image->height()));
      local.preTranslate(-.5f * float(image->width()), -.5f * float(image->height()));
      channels[c] = image->makeShader(SkTileMode::kDecal, SkTileMode::kDecal, sampling, &local);
    }

    // The light's colour and the instance's own (sRGB intent) in linear light.
    const auto color = working_color(instance.color);
    SkColor4f light = pass.light;
    if (pass.mode == Mode::population || spots) {
      light = instance.light < pass.light_colors.size() ? pass.light_colors[instance.light] : SkColor4f{1, 1, 1, 1};
    }
    const float energy = float(instance.energy) * color.fA;
    SkRuntimeShaderBuilder builder(sk_ref_sp(&texture_effect(spots, instance.masked)));
    builder.child("red") = channels[0];
    builder.child("green") = channels[1];
    builder.child("blue") = channels[2];
    builder.child("visibility") = pass.visibility ? pass.visibility : transparent;
    builder.child("spotState") = pass.spot_state ? pass.spot_state : transparent;
    builder.child("spotColor") = pass.spot_color ? pass.spot_color : transparent;
    builder.uniform("tint") = SkV3{color.fR * light.fR * energy, color.fG * light.fG * energy, color.fB * light.fB * energy};
    builder.uniform("encoded") = encoded ? 1 : 0;
    builder.uniform("mode") = int(pass.mode);
    builder.uniform("useVisibility") = pass.use_visibility ? 1 : 0;
    builder.uniform("occ") = SkV4{float(instance.occlusion_response), float(instance.light), float(instance.follow), 0};
    builder.uniform("center") = SkV2{float(instance.center.x), float(instance.center.y)};
    builder.uniform("lensShape") = SkV4{float(instance.lens_sweep), float(instance.lens_distance), float(instance.axis.x), float(instance.axis.y)};
    if (instance.masked) {
      const double edge = std::max(instance.softness * instance.radius * .35, instance.radius * .02);
      const auto blades = instance.blades >= 3 ? float(instance.blades) : 0.f;
      builder.uniform("shape") = SkV4{float(instance.radius), float(edge), blades, float(instance.shape)};
      builder.uniform("shapeFrame") = SkV2{float(instance.angle), float(std::max(instance.aspect, 1e-3))};
    }

    // The rotated quad's bounds (red, the largest channel), widened by a spot's reach.
    double reach = core::lens_flare_ghost_shape_reach(instance) * std::hypot(half_width, half_height) * channel_scale[0];
    if (spots) reach = reach * pass.spot_scale + pass.spot_reach * std::max(1., std::abs(instance.follow));
    core::Rect area{instance.center.x - reach, instance.center.y - reach, 2 * reach, 2 * reach};
    const double left = std::max(area.x, flare.frame.x);
    const double top = std::max(area.y, flare.frame.y);
    const double right = std::min(area.x + area.width, flare.frame.x + flare.frame.width);
    const double bottom = std::min(area.y + area.height, flare.frame.y + flare.frame.height);
    if (right <= left || bottom <= top) continue;
    SkPaint paint;
    paint.setShader(builder.makeShader());
    paint.setBlender(pass.blender);
    canvas.drawRect(sk_rect({left, top, right - left, bottom - top}), paint);
    ++metrics.draw_calls;
  }
}
} // namespace vecto::renderer::detail
