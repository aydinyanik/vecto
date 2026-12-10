#include "catcher_shadow_images.hpp"

#include "solid/render/catcher_shadow_source.hpp"

#include "include/core/SkCanvas.h"
#include "include/core/SkM44.h"
#include "include/core/SkPaint.h"
#include "include/core/SkPixmap.h"
#include "include/core/SkSurface.h"
#include "include/effects/SkRuntimeEffect.h"
#include "include/gpu/ganesh/GrDirectContext.h"
#include "include/gpu/ganesh/SkImageGanesh.h"
#include "include/gpu/ganesh/SkSurfaceGanesh.h"

#include <glm/gtc/packing.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <stdexcept>

namespace vecto::renderer::gltf {
namespace {
// The shadow amount of one catcher texel (catcher_shadow_source.hpp). Lengths are in
// texels. `maps` holds one band of (lowest, highest, light 0, light 1) and, with more
// than two lights, a second band of (light 2, light 3) below it. Heights are normalized
// by heightTexels; a light channel stores 1 - blocker height / light height, 0: none.
constexpr const char* kShadowShader = R"(
uniform shader maps;
uniform float2 size;
uniform float4 domain;
uniform float heightTexels;
uniform float searchTexels;
uniform float aoTexels;
uniform float aoStrength;
uniform float skyWeight;
uniform float opacity;
uniform float lightCount;
uniform float4 lightSize;
uniform float4 lightReach;
uniform float4 lightWeight;

const float kHalfPi = 1.5707963;
const float kMaxBlur = 32.0;

bool inside(float2 q) {
  return q.x >= 0 && q.y >= 0 && q.x < size.x && q.y < size.y;
}

// The lowest and highest caster over q; highest <= 0: none.
float2 heights(float2 q) {
  if (!inside(q)) {
    return float2(0);
  }
  return float2(maps.eval(q).xy) * heightTexels;
}

// Light k's lowest blocker over q as a fraction of the light's height; -1: none.
float blocker(float2 q, int k) {
  if (!inside(q)) {
    return -1;
  }
  float4 first = float4(maps.eval(q));
  float4 second = float4(maps.eval(q + float2(0, size.y)));
  float stored = k == 0 ? first.z : (k == 1 ? first.w : (k == 2 ? second.x : second.y));
  return stored > 0 ? 1 - stored : -1;
}

// Cosine-weighted sky occlusion of the height field within `radius`: per direction the
// hull of the elevation ranges the casters block. With `falloff` (AO), only surfaces
// within `radius` occlude, weighted by 1 - distance / radius like the path tracer's AO.
float occlusion(float2 p, float2 here, float radius, bool falloff) {
  float sum = 0;
  for (int d = 0; d < 12; ++d) {
    float angle = (float(d) + 0.5) * 0.5235988;
    float2 direction = float2(cos(angle), sin(angle));
    float low = kHalfPi;
    float high = 0;
    float nearest = radius;
    if (here.y > 0) {
      low = atan(here.x, 0.5);
      high = kHalfPi;
      nearest = 0;
    }
    for (int j = 0; j < 24; ++j) {
      float f = (float(j) + 1) / 24.0;
      float t = max(radius * f * f, 1.0);
      if (t > radius) {
        continue;
      }
      float2 h = heights(p + direction * t);
      if (h.y <= 0) {
        continue;
      }
      float top = h.y;
      if (falloff) {
        top = min(top, sqrt(max(radius * radius - t * t, 0)));
        if (h.x >= top) {
          continue;
        }
      }
      low = min(low, atan(h.x, t));
      high = max(high, atan(top, t));
      nearest = min(nearest, t);
    }
    if (high > low) {
      float blocked = sin(high) * sin(high) - sin(low) * sin(low);
      sum += falloff ? blocked * (1 - nearest / radius) : blocked;
    }
  }
  return sum / 12.0;
}

// Light k's visibility: a blocker search, then a filter as wide as the penumbra a light
// of this size gives at the blockers' average height (percentage-closer soft shadows).
float lightVisibility(float2 p, int k, float lightSizeTexels, float reach) {
  float sum = 0;
  float found = 0;
  for (int j = 0; j < 16; ++j) {
    float r = sqrt((float(j) + 0.5) / 16.0) * reach;
    float a = float(j) * 2.3999632;
    float ratio = blocker(p + r * float2(cos(a), sin(a)), k);
    if (ratio >= 0) {
      sum += ratio;
      found += 1;
    }
  }
  if (found == 0) {
    return 1;
  }
  float average = sum / found;
  float penumbra = clamp(lightSizeTexels * average / max(1 - average, 0.02), 0.5, kMaxBlur);
  float hit = 0;
  for (int j = 0; j < 24; ++j) {
    float r = sqrt((float(j) + 0.5) / 24.0) * penumbra;
    float a = float(j) * 2.3999632;
    hit += blocker(p + r * float2(cos(a), sin(a)), k) >= 0 ? 1 : 0;
  }
  return 1 - hit / 24.0;
}

half4 main(float2 p) {
  float s = mix(domain.x, domain.z, p.x / size.x);
  float t = mix(domain.y, domain.w, p.y / size.y);
  if (abs(s) > 1 || abs(t) > 1) {
    return half4(0);
  }
  float2 here = heights(p);
  float visibility = skyWeight * (1 - occlusion(p, here, max(searchTexels, 1), false));
  for (int k = 0; k < 4; ++k) {
    if (float(k) >= lightCount) {
      break;
    }
    float4 pick = float4(float(k == 0), float(k == 1), float(k == 2), float(k == 3));
    visibility += dot(lightWeight, pick) * lightVisibility(p, k, dot(lightSize, pick), dot(lightReach, pick));
  }
  if (aoStrength > 0 && aoTexels > 1) {
    visibility *= 1 - aoStrength * clamp(occlusion(p, here, aoTexels, true), 0, 1);
  }
  float shadow = opacity * clamp(1 - visibility, 0, 1);
  return half4(0, 0, 0, half(shadow));
}
)";

const sk_sp<SkRuntimeEffect>& shadow_effect() {
  static const auto result = SkRuntimeEffect::MakeForShader(SkString(kShadowShader));
  if (!result.effect) throw std::runtime_error("Catcher shadow shader: " + std::string(result.errorText.c_str()));
  return result.effect;
}

// The source's maps as raw F16 texels (one or two bands, see kShadowShader).
sk_sp<SkImage> upload_maps(const solid::CatcherShadowSource& source, GrDirectContext* context) {
  const unsigned bands = source.lights.size() > 2 ? 2 : 1;
  const auto texels = std::size_t(source.width) * source.height;
  std::vector<std::array<std::uint16_t, 4>> pixels(texels * bands);
  const float scale = std::max(source.tallest, 1e-6f);
  const auto light = [&](std::size_t k, std::size_t index) {
    if (k >= source.lights.size()) return 0.f;
    const auto& value = source.lights[k];
    const float blocker = value.blocker[index];
    return blocker < 0 ? 0.f : 1 - blocker / value.height;
  };
  for (std::size_t index = 0; index < texels; ++index) {
    pixels[index] = {glm::packHalf1x16(source.lowest[index] / scale), glm::packHalf1x16(source.highest[index] / scale),
                     glm::packHalf1x16(light(0, index)), glm::packHalf1x16(light(1, index))};
    if (bands == 2) {
      pixels[texels + index] = {glm::packHalf1x16(light(2, index)), glm::packHalf1x16(light(3, index)), 0, 0};
    }
  }
  const auto info = SkImageInfo::Make(int(source.width), int(source.height * bands), kRGBA_F16_SkColorType,
                                      kUnpremul_SkAlphaType);
  const SkPixmap pixmap(info, pixels.data(), std::size_t(source.width) * sizeof(pixels.front()));
  const auto raster = SkImages::RasterFromPixmapCopy(pixmap);
  auto texture = raster ? SkImages::TextureFromImage(context, raster.get()) : nullptr;
  if (!texture) throw std::runtime_error("Catcher shadow map upload failed");
  return texture;
}

sk_sp<SkImage> shadow_image(const solid::CatcherShadowSource& source, GrDirectContext* context) {
  const auto maps = upload_maps(source, context);
  const float texel = std::max(source.texel, 1e-9f);
  const float scale = std::max(source.tallest, 1e-6f);
  SkRuntimeShaderBuilder builder(shadow_effect());
  builder.child("maps") = maps->makeRawShader(SkTileMode::kDecal, SkTileMode::kDecal,
                                              SkSamplingOptions(SkFilterMode::kNearest));
  builder.uniform("size") = SkV2{float(source.width), float(source.height)};
  builder.uniform("domain") = SkV4{source.domain[0], source.domain[1], source.domain[2], source.domain[3]};
  builder.uniform("heightTexels") = scale / texel;
  builder.uniform("searchTexels") = source.search_radius / texel;
  builder.uniform("aoTexels") = source.ao_radius / texel;
  builder.uniform("aoStrength") = source.ao_strength;
  builder.uniform("skyWeight") = source.sky_weight;
  builder.uniform("opacity") = source.opacity;
  builder.uniform("lightCount") = float(source.lights.size());
  std::array<float, 4> sizes{}, reaches{}, weights{};
  for (std::size_t k = 0; k < source.lights.size() && k < sizes.size(); ++k) {
    const auto& light = source.lights[k];
    sizes[k] = light.size / texel;
    // The widest penumbra the blockers can give, which is how far a blocker can reach.
    const float ratio = std::min(light.highest / std::max(light.height, 1e-6f), .98f);
    reaches[k] = std::min(sizes[k] * ratio / (1 - ratio), 32.f);
    weights[k] = light.weight;
  }
  builder.uniform("lightSize") = SkV4{sizes[0], sizes[1], sizes[2], sizes[3]};
  builder.uniform("lightReach") = SkV4{reaches[0], reaches[1], reaches[2], reaches[3]};
  builder.uniform("lightWeight") = SkV4{weights[0], weights[1], weights[2], weights[3]};
  const auto info = SkImageInfo::Make(int(source.width), int(source.height), kRGBA_F16_SkColorType, kPremul_SkAlphaType);
  auto surface = SkSurfaces::RenderTarget(context, skgpu::Budgeted::kYes, info);
  if (!surface) throw std::runtime_error("Catcher shadow surface allocation failed");
  SkPaint paint;
  paint.setBlendMode(SkBlendMode::kSrc);
  paint.setShader(builder.makeShader());
  surface->getCanvas()->drawRect(SkRect::MakeIWH(int(source.width), int(source.height)), paint);
  auto image = surface->makeImageSnapshot();
  if (!image) throw std::runtime_error("Catcher shadow snapshot failed");
  return image;
}
}  // namespace

void CatcherShadowImages::update(std::shared_ptr<const solid::CatcherShadowSet> sources, GrRecordingContext* context) {
  if (sources == sources_) return;
  std::vector<sk_sp<SkImage>> images;
  if (sources) {
    auto* direct = GrAsDirectContext(context);
    if (!direct) throw std::runtime_error("Catcher shadows require a direct GPU context");
    for (const auto& source : sources->catchers) images.push_back(shadow_image(source, direct));
  }
  sources_ = std::move(sources);
  images_ = std::move(images);
}

std::vector<Layer3DCatcherShadow> CatcherShadowImages::place(std::span<const core::CatcherOutline> outlines) const {
  std::vector<Layer3DCatcherShadow> result;
  if (!sources_) return result;
  for (std::size_t n = 0; n < sources_->catchers.size(); ++n) {
    const auto& source = sources_->catchers[n];
    const auto outline = std::ranges::find(outlines, source.owner, &core::CatcherOutline::owner);
    if (outline == outlines.end()) continue;
    // The catcher's unit square (corner order of catcher_outlines: plane-local -x-y, +x-y,
    // +x+y, -x+y) onto its projected quad, then the map's texels onto that square.
    const SkPoint square[4]{{0, 0}, {1, 0}, {1, 1}, {0, 1}};
    SkPoint quad[4];
    bool finite = true;
    for (unsigned i = 0; i < 4; ++i) {
      quad[i] = SkPoint::Make(float(outline->corners[i].x), float(outline->corners[i].y));
      finite = finite && quad[i].isFinite();
    }
    SkMatrix world_from_square;
    if (!finite || !world_from_square.setPolyToPoly(square, quad)) continue;
    const auto& d = source.domain;
    const auto square_from_image = SkMatrix::MakeAll(
        (d[2] - d[0]) / (2 * float(source.width)), 0, (d[0] + 1) / 2,
        0, (d[3] - d[1]) / (2 * float(source.height)), (d[1] + 1) / 2,
        0, 0, 1);
    Layer3DCatcherShadow shadow;
    shadow.image = images_[n];
    shadow.world_from_image = SkMatrix::Concat(world_from_square, square_from_image);
    shadow.participant = source.participant;
    shadow.shadows_on_transparent = source.shadows_on_transparent;
    result.push_back(std::move(shadow));
  }
  return result;
}
}  // namespace vecto::renderer::gltf
