#include "skia_lens_flare_dirt.hpp"
#include "skia_lens_flare_textures.hpp"
#include "skia_render_caches.hpp"
#include "skia_scene_draw.hpp"
#include "skia_scene_draw_internal.hpp"
#include "skia_working_color.hpp"
#include "vecto/core/evaluated_lens_flare.hpp"
#include "vecto/core/image_intent.hpp"
#include "include/core/SkBlendMode.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkImage.h"
#include "include/core/SkImageInfo.h"
#include "include/core/SkMatrix.h"
#include "include/core/SkPaint.h"
#include "include/core/SkSamplingOptions.h"
#include "include/core/SkShader.h"
#include "include/core/SkSurface.h"
#include "include/core/SkTileMode.h"
#include "include/effects/SkImageFilters.h"
#include "include/effects/SkRuntimeEffect.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <stdexcept>
#include <string>

namespace vecto::renderer::detail {
namespace {
// The procedural lens surface, drawn once per parameter change. Coordinates are
// the frame's height-normalised space divided by Scale, so the mask looks the same
// at every texture resolution. Each layer is weighted by its Type mix value and
// the layers combine like light (screen):
// - Dust: mostly powder, a few irregular specks and flecks, a handful of thin curved
//   fibres and some faint soft blurs for dust out of focus, gathered in patches so
//   part of the glass stays clean. Nothing here is a round dot or has a rim: rims read
//   as bubbles.
// - Smudges: warped low-frequency blotches plus a directional wipe smear.
// - Fingerprints: partial elliptical ridge patches broken up by noise.
// - Scratches: thin, slightly curved, broken hairlines plus fine cleaning marks:
//   many short hairlines and arcs of circular wiping in every direction, faint until
//   the Highlights catch the ones running across the light.
// Density scales how many specks, prints and scratches appear and how much of the
// surface the smudges cover.
constexpr const char* kDirtGenerator = R"(
  uniform float2 size;
  uniform float4 weights;
  uniform float density;
  uniform float scale;
  uniform float2 seed;

  float hash1(float2 p) {
    float3 p3 = fract(float3(p.xyx) * 0.1031);
    p3 += dot(p3, p3.yzx + 33.33);
    return fract((p3.x + p3.y) * p3.z);
  }

  float2 hash2(float2 p) {
    float3 p3 = fract(float3(p.xyx) * float3(0.1031, 0.1030, 0.0973));
    p3 += dot(p3, p3.yzx + 33.33);
    return fract((p3.xx + p3.yz) * p3.zy);
  }

  // The value-noise lattice hash in exact float integer arithmetic (every intermediate
  // stays below 2^24), so the cells sharing a corner see bit-identical values with any
  // GPU compiler. hash1 of large coordinates is chaotic: the last-bit rounding
  // differences between those cells left straight seams in the mask.
  float wrap289(float x) { return x - floor(x / 289.0) * 289.0; }
  float permute(float x) { return wrap289((34.0 * x + 1.0) * x); }
  float lattice(float2 i) { return permute(permute(wrap289(i.x)) + wrap289(i.y)) / 289.0; }

  float vnoise(float2 p) {
    float2 i = floor(p);
    float2 f = fract(p);
    float2 u = f * f * (3.0 - 2.0 * f);
    float a = lattice(i);
    float b = lattice(i + float2(1, 0));
    float c = lattice(i + float2(0, 1));
    float d = lattice(i + float2(1, 1));
    return mix(mix(a, b, u.x), mix(c, d, u.x), u.y);
  }

  float fbm(float2 p) {
    float value = 0.0;
    float amplitude = 0.5;
    for (int i = 0; i < 5; ++i) {
      value += amplitude * vnoise(p);
      p = p * 2.03 + 17.1;
      amplitude *= 0.5;
    }
    return value;
  }

  // Distance to a grain's outline in units of its radius: squashed along its own axis and
  // bent by two angular waves, so no two read as the same round dot. Built from the
  // direction's components, because atan has no defined value at the grain's centre.
  float grain(float2 d, float radius, float2 key) {
    float turn = 6.2831853 * hash1(key + 2.9);
    float c = cos(turn);
    float s = sin(turn);
    float squash = 1.0 + 0.7 * hash1(key + 8.1);
    float2 e = float2(c * d.x + s * d.y, squash * (c * d.y - s * d.x));
    float reach = length(e);
    float2 n = e / max(reach, 0.0001);
    float wave2 = n.x * n.x - n.y * n.y;
    float wave3 = n.y * (3.0 - 4.0 * n.y * n.y);
    float bent = 1.0 + 0.3 * (hash1(key + 4.4) - 0.5) * 2.0 * wave2 + 0.25 * (hash1(key + 6.6) - 0.5) * 2.0 * wave3;
    return reach / (radius * bent);
  }

  // Dust settles unevenly: 0 on clean glass, 1 where it has gathered.
  float gathered(float2 q) {
    float patches = 0.65 * vnoise(q * 2.3 + seed) + 0.35 * vnoise(q * 7.1 + seed.yx);
    return smoothstep(0.3, 0.7, patches);
  }

  float fibres(float2 q, float aspect) {
    float result = 0.0;
    for (int k = 0; k < 10; ++k) {
      float2 key = seed + float2(float(k) * 9.7, 3.1);
      if (hash1(key) < 0.15 + 0.7 * density) {
        float2 c = hash2(key + 1.1) * float2(aspect, 1.0) / scale;
        float turn = 6.2831853 * hash1(key + 2.3);
        float2 along_axis = float2(cos(turn), sin(turn));
        float extent = 0.01 + 0.035 * hash1(key + 4.7);
        float2 l = q - c;
        float along = dot(l, along_axis);
        if (abs(along) < extent) {
          float bend = (hash1(key + 5.9) - 0.5) * 2.4 / extent;
          float wiggle = 0.12 * extent * sin(along / extent * (3.0 + 4.0 * hash1(key + 7.3)) + key.x);
          float side = dot(l, float2(-along_axis.y, along_axis.x)) + bend * along * along + wiggle;
          float width = 0.00045 + 0.00045 * hash1(key + 3.4);
          float line = exp(-side * side / (width * width)) * smoothstep(extent, extent * 0.7, abs(along));
          result = max(result, line * (0.35 + 0.5 * hash1(key + 8.8)));
        }
      }
    }
    return result;
  }

  float dust(float2 q, float aspect) {
    float result = 0.0;
    for (int o = 0; o < 4; ++o) {
      // Octave 0: powder. 1: specks. 2: flecks. 3: faint soft blurs, dust out of focus.
      float cell = o == 0 ? 0.0045 : (o == 1 ? 0.012 : (o == 2 ? 0.035 : 0.11));
      float chance = density * (o == 0 ? 0.75 : (o == 1 ? 0.34 : (o == 2 ? 0.16 : 0.12)));
      float2 g = q / cell;
      float2 base = floor(g);
      for (int y = -1; y <= 1; ++y) {
        for (int x = -1; x <= 1; ++x) {
          float2 id = base + float2(float(x), float(y));
          float2 key = id + seed + float(o) * 71.3;
          float gather = o == 3 ? 1.0 : 0.35 + 1.3 * gathered(id * cell);
          if (hash1(key) < chance * gather) {
            float2 c = id + 0.15 + 0.7 * hash2(key + 19.7);
            float h = hash1(key + 5.1);
            // Many small, few large: the size falls off steeply within each octave.
            float radius = o == 0 ? 0.24 + 0.24 * h : (o == 1 ? 0.14 + 0.3 * h * h * h : (o == 2 ? 0.06 + 0.14 * h * h * h * h : 0.16 + 0.24 * h));
            float dist = grain(g - c, radius, key);
            float bright = hash1(key + 9.3);
            float speck;
            if (o == 3) {
              speck = exp(-dist * dist * 1.6) * (0.06 + 0.14 * bright);
            } else {
              speck = smoothstep(1.0, o == 2 ? 0.2 : 0.45, dist) * (0.45 + 0.55 * bright);
            }
            result = 1.0 - (1.0 - result) * (1.0 - speck);
          }
        }
      }
    }
    return 1.0 - (1.0 - result) * (1.0 - fibres(q, aspect));
  }

  float smudges(float2 q) {
    float2 w = q * 1.7 + seed * 0.37;
    float warp = fbm(w * 1.9);
    float blotch = fbm(w + 2.0 * warp);
    float a = 6.2831853 * hash1(seed + 4.2);
    float2 d = float2(cos(a), sin(a));
    float2 s = float2(dot(q, d), dot(q, float2(-d.y, d.x)));
    float smear = fbm(float2(s.x * 2.5, s.y * 14.0) + seed);
    float threshold = 0.6 - 0.16 * density;
    return 0.75 * smoothstep(threshold, threshold + 0.25, blotch) +
           0.45 * smoothstep(threshold + 0.05, threshold + 0.3, smear);
  }

  float prints(float2 q, float aspect) {
    float result = 0.0;
    for (int k = 0; k < 4; ++k) {
      float2 key = seed + float2(float(k) * 13.1, 7.7);
      if (hash1(key) < 0.2 + 0.6 * density) {
        float2 c = hash2(key + 1.3) * float2(aspect, 1.0) / scale;
        float extent = 0.09 + 0.07 * hash1(key + 2.9);
        float a = 6.2831853 * hash1(key + 4.4);
        float2 l = q - c;
        l = float2(cos(a) * l.x + sin(a) * l.y, -sin(a) * l.x + cos(a) * l.y) / extent;
        float shape = length(l * float2(1.0, 1.3));
        if (shape < 1.2) {
          float region = smoothstep(1.05, 0.55, shape) * smoothstep(0.3, 0.6, fbm(l * 2.5 + key));
          float2 wv = l + 0.08 * float2(vnoise(l * 5.0 + key), vnoise(l * 5.0 + key + 3.1));
          float ridge = 0.5 + 0.5 * sin(length(wv * float2(1.0, 1.25)) * 56.0);
          result = max(result, region * (0.25 + 0.5 * ridge) * (0.5 + 0.5 * hash1(key + 8.8)));
        }
      }
    }
    return result;
  }

  // Fine cleaning marks: up to two short hairlines or arcs per cell, in every
  // direction. Each stays within its cell's neighbours (half length below a cell).
  float cleaningMarks(float2 q) {
    float result = 0.0;
    float cell = 0.06;
    float2 base = floor(q / cell);
    for (int y = -1; y <= 1; ++y) {
      for (int x = -1; x <= 1; ++x) {
        float2 id = base + float2(float(x), float(y));
        for (int n = 0; n < 2; ++n) {
          float2 key = id + seed * 1.3 + float(n) * 31.7 + 211.0;
          if (hash1(key) < 0.1 + 0.5 * density) {
            float2 c = (id + hash2(key + 1.9)) * cell;
            float width = 0.0007 + 0.0006 * hash1(key + 4.1);
            float extent = cell * (0.3 + 0.6 * hash1(key + 2.3));
            float a = 6.2831853 * hash1(key + 6.1);
            float2 u = float2(cos(a), sin(a));
            float side;
            float along;
            if (hash1(key + 7.7) < 0.55) {
              // An arc of a circular wipe through c, its centre `radius` behind c.
              float radius = cell * (1.5 + 6.0 * hash1(key + 8.1));
              float2 v = q - (c - radius * u);
              side = length(v) - radius;
              along = radius * atan(u.x * v.y - u.y * v.x, dot(u, v));
            } else {
              float2 l = q - c;
              along = dot(l, u);
              side = dot(l, float2(-u.y, u.x));
            }
            float line = exp(-side * side / (width * width)) * smoothstep(extent, extent * 0.5, abs(along));
            result = max(result, line * (0.3 + 0.4 * hash1(key + 5.5)));
          }
        }
      }
    }
    return result;
  }

  float scratches(float2 q, float aspect) {
    float result = cleaningMarks(q);
    for (int k = 0; k < 6; ++k) {
      float2 key = seed + float2(3.3, float(k) * 17.9);
      if (hash1(key) < 0.15 + 0.7 * density) {
        float2 c = hash2(key + 2.2) * float2(aspect, 1.0) / scale;
        float a = 6.2831853 * hash1(key + 6.1);
        float2 d = float2(cos(a), sin(a));
        float extent = 0.12 + 0.3 * hash1(key + 1.7);
        float2 l = q - c;
        float along = dot(l, d);
        float side = dot(l, float2(-d.y, d.x)) + 0.012 * sin(along * 9.0 + key.x);
        float width = 0.0016 + 0.0016 * hash1(key + 3.4);
        float line = exp(-side * side / (width * width)) * smoothstep(extent, extent * 0.6, abs(along));
        line *= 0.55 + 0.45 * vnoise(float2(along * 40.0, key.y));
        result = max(result, line * (0.4 + 0.6 * hash1(key + 5.5)));
      }
    }
    return result;
  }

  half4 main(float2 p) {
    float aspect = size.x / size.y;
    float2 q = p / size.y / scale;
    float m = 0.0;
    if (weights.x > 0.0) m = 1.0 - (1.0 - m) * (1.0 - weights.x * dust(q, aspect));
    if (weights.y > 0.0) {
      m = 1.0 - (1.0 - m) * (1.0 - clamp(weights.y * smudges(q), 0.0, 1.0));
      // A faint uneven film, so no part of a smudged lens is perfectly clean.
      m = 1.0 - (1.0 - m) * (1.0 - 0.1 * weights.y * density * fbm(q * 3.0 + seed.yx));
    }
    if (weights.z > 0.0) m = 1.0 - (1.0 - m) * (1.0 - weights.z * prints(q, aspect));
    if (weights.w > 0.0) m = 1.0 - (1.0 - m) * (1.0 - weights.w * scratches(q, aspect));
    return half4(clamp(m, 0.0, 1.0));
  }
)";

const SkRuntimeEffect& dirt_generator() {
  static const auto effect = [] {
    auto result = SkRuntimeEffect::MakeForShader(SkString(kDirtGenerator));
    if (!result.effect)
      throw std::runtime_error("Lens Flare dirt generator unavailable: " + std::string(result.errorText.c_str()));
    return result.effect;
  }();
  return *effect;
}

struct DirtKey final {
  const void* context{};
  int width{}, height{};
  std::int32_t seed{};
  std::array<float, 6> values{}; // dust, smudges, fingerprints, scratches, density, scale
  friend bool operator==(const DirtKey&, const DirtKey&) = default;
};

// Bounded: three masks of at most 4096 x 4096 A8 per GPU context owner.
struct DirtCache final {
  std::array<std::pair<DirtKey, sk_sp<SkImage>>, 3> entries;
  std::size_t next{};
};

// The seed's offset into the generator's cell space; small enough for float hashes.
float seed_offset(std::uint32_t seed, std::uint32_t channel) {
  std::uint32_t value = seed * 747796405u + channel * 2891336453u + 12345u;
  value ^= value >> 16;
  value *= 0x7feb352du;
  value ^= value >> 15;
  return float(value % 4096u) * .25f;
}

sk_sp<SkImage> generated_mask(SkCanvas& canvas, const core::LensFlareDirtMask& mask, int width, int height,
                              SceneDrawMetrics& metrics) {
  const DirtKey key{canvas.recordingContext(), width, height, mask.seed,
      {float(mask.dust), float(mask.smudges), float(mask.fingerprints), float(mask.scratches), float(mask.density),
       float(mask.scale)}};
  auto& cache = render_caches().get<DirtCache>();
  for (const auto& [stored, image] : cache.entries)
    if (image && stored == key) return image;
  auto surface = canvas.makeSurface(SkImageInfo::MakeA8(width, height));
  if (!surface) surface = canvas.makeSurface(SkImageInfo::MakeN32Premul(width, height));
  if (!surface) return {};
  SkRuntimeShaderBuilder builder(sk_ref_sp(&dirt_generator()));
  builder.uniform("size") = SkV2{float(width), float(height)};
  builder.uniform("weights") = SkV4{key.values[0], key.values[1], key.values[2], key.values[3]};
  builder.uniform("density") = key.values[4];
  builder.uniform("scale") = std::max(key.values[5], .05f);
  const auto seed = std::uint32_t(std::max(mask.seed, 0));
  builder.uniform("seed") = SkV2{seed_offset(seed, 0), seed_offset(seed, 1)};
  SkPaint paint;
  paint.setShader(builder.makeShader());
  paint.setBlendMode(SkBlendMode::kSrc);
  surface->getCanvas()->drawPaint(paint);
  ++metrics.draw_calls;
  auto image = surface->makeImageSnapshot();
  cache.entries[cache.next] = {key, image};
  cache.next = (cache.next + 1) % cache.entries.size();
  return image;
}
} // namespace

sk_sp<SkImage> lens_flare_blurred(SkSurface& like, const sk_sp<SkImage>& image, float sigma, int downscale,
                                  SceneDrawMetrics& metrics) {
  if (!image || downscale < 1) return nullptr;
  const int width = std::max(1, (image->width() + downscale - 1) / downscale);
  const int height = std::max(1, (image->height() + downscale - 1) / downscale);
  auto surface = like.makeSurface(working_surface_info(width, height));
  if (!surface) {
    ++metrics.effect_surface_failures;
    return nullptr;
  }
  auto* canvas = surface->getCanvas();
  canvas->clear(SK_ColorTRANSPARENT);
  const float device_sigma = std::max(sigma / float(downscale), .5f);
  SkPaint paint;
  paint.setImageFilter(SkImageFilters::Blur(device_sigma, device_sigma, SkTileMode::kClamp, nullptr));
  canvas->drawImageRect(image, SkRect::MakeIWH(width, height), SkSamplingOptions(SkFilterMode::kLinear), &paint);
  ++metrics.draw_calls;
  return surface->makeImageSnapshot();
}

LensFlareDirtShader lens_flare_image_dirt_shader(const sk_sp<SkImage>& image, const core::Rect& frame) {
  if (!image || image->width() <= 0 || image->height() <= 0) return {};
  // Cover the frame, centred, keeping the image's aspect.
  const double cover = std::max(frame.width / image->width(), frame.height / image->height());
  SkMatrix local = SkMatrix::Translate(float(frame.x + frame.width * .5), float(frame.y + frame.height * .5));
  local.preScale(float(cover), float(cover));
  local.preTranslate(-.5f * float(image->width()), -.5f * float(image->height()));
  const SkSamplingOptions sampling(SkFilterMode::kLinear);
  return {image->makeShader(SkTileMode::kMirror, SkTileMode::kMirror, sampling, &local), true, cover};
}

LensFlareDirtShader lens_flare_dirt_shader(SkCanvas& canvas, const core::LensFlareDirtMask& mask, const core::Rect& frame,
                                           double pixels_per_unit, SceneDrawMetrics& metrics) {
  if (!mask.used || frame.width <= 0 || frame.height <= 0) return {};
  const SkSamplingOptions sampling(SkFilterMode::kLinear);
  if (mask.source == core::LensFlareDirtSource::image) {
    return lens_flare_image_dirt_shader(resident_image(canvas, mask.image, metrics), frame);
  }
  if (mask.source == core::LensFlareDirtSource::library) {
    // A built-in lens-surface texture (LF-5): an A8 mask covering the frame, centred.
    const double long_side = std::max(frame.width, frame.height);
    // Enlarged, the same frame shows fewer texels: pick the size that stays sharp.
    const auto image = lens_flare_surface_image(canvas, mask.surface, mask.surface_seed,
                                                long_side * pixels_per_unit * mask.surface_scale, metrics);
    if (!image || image->width() <= 0 || image->height() <= 0) return {};
    const double cover = std::max(frame.width / image->width(), frame.height / image->height()) * mask.surface_scale;
    SkMatrix local = SkMatrix::Translate(float(frame.x + frame.width * .5), float(frame.y + frame.height * .5));
    local.preScale(float(cover), float(cover));
    local.preTranslate(-.5f * float(image->width()), -.5f * float(image->height()));
    const SkSamplingOptions smooth(SkFilterMode::kLinear, SkMipmapMode::kLinear);
    return {image->makeShader(SkTileMode::kMirror, SkTileMode::kMirror, smooth, &local), false, cover};
  }
  // Resolution buckets of 256 px keep zooming from regenerating every frame.
  const double long_side = std::max(frame.width, frame.height);
  const double stage_pixels = std::clamp(long_side * pixels_per_unit, 256., 4096.);
  const int bucket = std::clamp(int(std::ceil(stage_pixels / 256.)) * 256, 256, 4096);
  const bool wide = frame.width >= frame.height;
  const int width = wide ? bucket : std::max(1, int(std::lround(bucket * frame.width / frame.height)));
  const int height = wide ? std::max(1, int(std::lround(bucket * frame.height / frame.width))) : bucket;
  const auto image = generated_mask(canvas, mask, width, height, metrics);
  if (!image) return {};
  SkMatrix local = SkMatrix::Translate(float(frame.x), float(frame.y));
  local.preScale(float(frame.width / width), float(frame.height / height));
  return {image->makeShader(SkTileMode::kMirror, SkTileMode::kMirror, sampling, &local), false, frame.width / width};
}
} // namespace vecto::renderer::detail
