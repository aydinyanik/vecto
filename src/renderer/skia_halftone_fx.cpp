#include "skia_halftone_fx.hpp"
#include "skia_effect_parameter.hpp"
#include "skia_light_alpha_sksl.hpp"
#include "skia_render_caches.hpp"
#include "skia_scene_draw_internal.hpp"
#include "skia_working_color.hpp"
#include "vecto/core/evaluated_effect.hpp"
#include "vecto/geometry/halftone_glyphs.hpp"
#include "include/core/SkCanvas.h"
#include "include/core/SkImage.h"
#include "include/core/SkM44.h"
#include "include/core/SkPaint.h"
#include "include/core/SkSamplingOptions.h"
#include "include/core/SkShader.h"
#include "include/core/SkSurface.h"
#include "include/core/SkTileMode.h"
#include "include/effects/SkRuntimeEffect.h"
#include "include/gpu/ganesh/GrDirectContext.h"
#include "include/gpu/ganesh/GrRecordingContext.h"
#include "include/gpu/ganesh/SkImageGanesh.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace vecto::renderer::detail {
namespace {

// Tone of a sampled premultiplied working color, matching the Halftone
// generator: luminosity from linear Rec.709 weights; hue, saturation and RGB
// from display-encoded sRGB; alpha as is.
constexpr auto kToneSource = R"(
  uniform int channel;
  float3 displayRgb(float4 c) {
    float3 v = clamp(lightStraight(c, .00001), 0, 1);
    return mix(12.92 * v, 1.055 * pow(v, float3(1. / 2.4)) - .055, step(float3(.0031308), v));
  }
  float tone(float4 c) {
    if (channel == 0) {
      return clamp(dot(lightStraight(c, .00001), float3(.2126, .7152, .0722)), 0, 1);
    }
    if (channel == 6) return clamp(c.a, 0, 1);
    float3 rgb = displayRgb(c);
    if (channel == 3) return rgb.r;
    if (channel == 4) return rgb.g;
    if (channel == 5) return rgb.b;
    float high = max(rgb.r, max(rgb.g, rgb.b));
    float low = min(rgb.r, min(rgb.g, rgb.b));
    float delta = high - low;
    if (channel == 2) return high > 0 ? delta / high : 0.0;
    if (delta <= 1e-6) return 0.0;
    float h = high == rgb.r ? (rgb.g - rgb.b) / delta
        : high == rgb.g ? (rgb.b - rgb.r) / delta + 2
        : (rgb.r - rgb.g) / delta + 4;
    return fract(h / 6 + 1);
  }
)";

// Each pixel visits the lattice cells around it (up to +-3 cells) and keeps the
// strongest mark covering it. Per-cell values (Fields, tone, hashes) are read at
// the cell's unjittered lattice center, so a cell's mark is identical in every
// pixel that draws it.
constexpr auto kMarkSource = R"(
  uniform shader image;
  uniform shader markSize;
  uniform shader markRotation;
  uniform shader markJitter;
  uniform shader markReveal;
  uniform shader markCycle;
  uniform shader atlas;
  uniform float2 origin;
  uniform float2 center;
  uniform float spacingPx;
  uniform float angle;
  uniform float reachPx;
  uniform float cycleRate;
  uniform float4 ink;
  uniform int grid;
  uniform int markKind;
  uniform int fit;
  uniform int invertTone;
  uniform int preserveColors;
  uniform int neighbors;
  uniform int seed;
  uniform int cycleTick;
  uniform int glyphCount;
  uniform int atlasColumns;
  uniform float atlasCell;
  uniform float atlasPad;
  uniform float atlasInner;

  float2 rotate(float2 p, float a) {
    float c = cos(a), s = sin(a);
    return float2(c * p.x - s * p.y, s * p.x + c * p.y);
  }

  uint cellHash(int2 id, int z, uint salt) {
    uint h = uint(id.x) * 0x1f123bb5u ^ uint(id.y) * 0x5f356495u ^ uint(z) * 0x9e3779b9u ^
        uint(seed) * 0x2c1b3c6du ^ salt;
    h = (h ^ (h >> 16)) * 0x7feb352du;
    h = (h ^ (h >> 15)) * 0x846ca68bu;
    return h ^ (h >> 16);
  }

  float cellRandom(int2 id, int z, uint salt) {
    return (float(cellHash(id, z, salt)) + .5) / 4294967296.0;
  }

  int pickGlyph(float value) {
    return min(glyphCount - 1, int(floor(clamp(value, 0, 1) * float(glyphCount))));
  }

  // Unit marks span the cell at full size, like the shared point markers:
  // diameter 1 circle, side 1 square, regular polygons of circumradius .5
  // with a vertex pointing up.
  float shapeDistance(float2 u) {
    if (markKind == 0) return length(u) - .5;
    if (markKind == 2) return max(abs(u.x), abs(u.y)) - .5;
    float sides = markKind == 1 ? 3.0 : markKind == 3 ? 4.0 : 6.0;
    float halfSector = 3.14159265 / sides;
    float sector = 2.0 * halfSector;
    float a = atan(u.y, u.x) + 1.57079633 - halfSector;
    a -= sector * floor(a / sector + .5);
    return length(u) * cos(a) - .5 * cos(halfSector);
  }

  float4 sampleCell(float2 c) {
    float2 q = float2(.25 * spacingPx, 0);
    return (image.eval(c) + image.eval(c + q) + image.eval(c - q) +
            image.eval(c + q.yx) + image.eval(c - q.yx)) * .2;
  }

  void consider(float2 p, float2 c, int2 id, float markAngle, inout float4 best) {
    if (length(p - c) > reachPx) return;
    // Reveal grows each mark from nothing to its size; a Field sets it per cell.
    float reveal = clamp(float(markReveal.eval(c).r), 0, 1);
    if (reveal <= 0) return;
    float sizeValue = clamp(float(markSize.eval(c).r), 0, 4);
    if (sizeValue <= 0) return;
    float4 sampled = sampleCell(c);
    if (sampled.a < .002) return;
    float t = tone(sampled);
    t = clamp(invertTone != 0 ? 1 - t : t, 0, 1);
    float jitter = clamp(float(markJitter.eval(c).r), 0, 1);
    float2 offset = float2(cellRandom(id, 0, 0x4au), cellRandom(id, 0, 0x4bu)) - .5;
    float2 markCenter = c + offset * jitter * spacingPx;
    float rotation = float(markRotation.eval(c).r) + markAngle;
    float2 local = rotate(p - markCenter, -rotation);
    float coverage = 0;
    if (markKind < 5) {
      float extent = reveal * sizeValue * sqrt(t) * spacingPx;
      if (extent <= 1e-4) return;
      coverage = clamp(.5 - shapeDistance(local / extent) * extent, 0, 1);
    } else {
      if (glyphCount <= 0) return;
      // Every tick draws its own share of cells, so different cells change each time.
      bool cycling = cycleRate > 0 && cellRandom(id, cycleTick, 0x43u) < float(markCycle.eval(c).r);
      int index = 0;
      if (cycling) {
        index = pickGlyph(cellRandom(id, cycleTick, 0x54u));
      } else if (fit == 1) {
        index = pickGlyph(cellRandom(id, 0, 0x50u));
      } else {
        index = min(glyphCount - 1, int(floor(t * float(glyphCount - 1) + .5)));
      }
      float extent = reveal * (fit == 1 ? sizeValue * sqrt(t) : sizeValue) * spacingPx;
      if (extent <= 1e-4) return;
      float2 uv = local / extent;
      if (abs(uv.x) > .5 || abs(uv.y) > .5) return;
      int row = index / atlasColumns;
      int column = index - row * atlasColumns;
      float2 texel = float2(float(column), float(row)) * atlasCell + atlasPad + (uv + .5) * atlasInner;
      coverage = float(atlas.eval(texel).a);
    }
    float alpha = coverage * sampled.a * (preserveColors != 0 ? 1.0 : ink.a);
    if (alpha > best.a) {
      float3 rgb = preserveColors != 0 ? lightStraight(sampled, .00001) : ink.rgb;
      best = float4(rgb * alpha, alpha);
    }
  }

  half4 main(float2 p) {
    float4 best = float4(0);
    if (grid == 2) {
      // Radial: ring k at radius k cells holds max(1, round(2 pi k)) cells.
      float2 d = p - center;
      int ringBase = int(floor(length(d) / spacingPx + .5));
      float phi = atan(d.y, d.x);
      for (int dk = -3; dk <= 3; ++dk) {
        if (dk * dk > neighbors * neighbors) continue;
        int ring = ringBase + dk;
        if (ring < 0) continue;
        int count = ring == 0 ? 1 : max(1, int(floor(6.28318531 * float(ring) + .5)));
        float slotAngle = 6.28318531 / float(count);
        int slotBase = int(floor((phi - angle) / slotAngle + .5));
        for (int dm = -3; dm <= 3; ++dm) {
          if (dm * dm > neighbors * neighbors) continue;
          if (count == 1 && dm != 0) continue;
          int slot = slotBase + dm;
          slot -= count * int(floor(float(slot) / float(count)));
          float a = angle + float(slot) * slotAngle;
          float2 c = center + float(ring) * spacingPx * float2(cos(a), sin(a));
          int2 id = int2(ring, slot);
          // Radial marks also turn with their ring position.
          consider(p, c, id, ring == 0 ? 0.0 : a + 1.57079633, best);
        }
      }
    } else {
      float2 q = rotate(p - origin, -angle) / spacingPx;
      float rowPitch = grid == 1 ? .866025404 : 1.0;
      int rowBase = grid == 1 ? int(floor(q.y / rowPitch + .5)) : int(floor(q.y));
      for (int dy = -3; dy <= 3; ++dy) {
        if (dy * dy > neighbors * neighbors) continue;
        int row = rowBase + dy;
        // Odd hexagonal rows sit half a cell over.
        float shift = 0;
        if (grid == 1 && row - 2 * int(floor(float(row) * .5)) == 1) shift = .5;
        int columnBase = grid == 1 ? int(floor(q.x - shift + .5)) : int(floor(q.x));
        for (int dx = -3; dx <= 3; ++dx) {
          if (dx * dx > neighbors * neighbors) continue;
          int column = columnBase + dx;
          float2 cell = grid == 1 ? float2(float(column) + shift, float(row) * rowPitch)
                                  : float2(float(column) + .5, float(row) + .5);
          float2 c = origin + rotate(cell * spacingPx, angle);
          int2 id = int2(column, row);
          consider(p, c, id, 0.0, best);
        }
      }
    }
    return half4(best);
  }
)";

const SkRuntimeEffect* halftone_runtime() {
  static const auto runtime = [] {
    const auto source = std::string("#version 300\n") + kLightAlphaSksl + kToneSource + kMarkSource;
    auto result = SkRuntimeEffect::MakeForShader(SkString(source.c_str()));
    if (!result.effect) std::fprintf(stderr, "Halftone FX shader: %s\n", result.errorText.c_str());
    return result.effect;
  }();
  return runtime.get();
}

// The largest value a parameter can take over the raster: its base or the
// range of a Field driving it.
double parameter_ceiling(const core::EvaluatedEffect& effect, std::string_view property, double base) {
  double result = base;
  for (const auto& map : effect.parameter_maps) {
    if (map.property == property) result = std::max({result, map.maximum, map.support_maximum});
  }
  return result;
}

// Glyph coverage atlas: each glyph rasterized into its own square cell. The
// resolution tier follows the drawn glyph size, so plain bilinear sampling
// stays close to 1:1 without derivative-based mip selection in the loop.
struct GlyphAtlas final {
  core::ContentFingerprint key;
  std::size_t count{};
  int inner{};
  int pad{};
  int columns{};
  sk_sp<SkImage> image;
};
struct GlyphAtlases : std::vector<GlyphAtlas> {};
constexpr std::size_t kGlyphAtlasEntries = 4;
constexpr int kGlyphAtlasPad = 2;

int glyph_tier(double glyph_pixels) {
  for (const int tier : {16, 32, 64, 128}) {
    if (glyph_pixels <= tier) return tier;
  }
  return 256;
}

sk_sp<SkImage> rasterize_glyphs(SkSurface& target, const geometry::HalftoneGlyphSet& set,
                                std::size_t count, int inner, int columns) {
  const int cell = inner + 2 * kGlyphAtlasPad;
  const int rows = static_cast<int>((count + std::size_t(columns) - 1) / std::size_t(columns));
  auto surface = SkSurfaces::Raster(SkImageInfo::MakeA8(columns * cell, rows * cell));
  if (!surface) return nullptr;
  auto& canvas = *surface->getCanvas();
  canvas.clear(SK_ColorTRANSPARENT);
  SkPaint paint;
  paint.setAntiAlias(true);
  paint.setColor(SK_ColorWHITE);
  for (std::size_t index = 0; index < count; ++index) {
    const auto& glyph = set.glyphs[index];
    if (!glyph.path) continue;
    const int column = static_cast<int>(index % std::size_t(columns));
    const int row = static_cast<int>(index / std::size_t(columns));
    canvas.save();
    canvas.clipRect(SkRect::MakeXYWH(float(column * cell), float(row * cell), float(cell), float(cell)));
    canvas.translate(float(column * cell + kGlyphAtlasPad) + float(inner) * .5F,
                     float(row * cell + kGlyphAtlasPad) + float(inner) * .5F);
    canvas.scale(float(inner), float(inner));
    canvas.drawPath(sk_path(*glyph.path), paint);
    canvas.restore();
  }
  auto image = surface->makeImageSnapshot();
  if (!image) return nullptr;
  if (auto* direct = GrAsDirectContext(target.recordingContext())) {
    if (auto texture = SkImages::TextureFromImage(direct, image, skgpu::Mipmapped::kNo, skgpu::Budgeted::kNo))
      return texture;
  }
  return image;
}

const GlyphAtlas* glyph_atlas(SkSurface& target, const geometry::HalftoneGlyphSet& set, std::size_t count, int inner) {
  auto& atlases = render_caches().get<GlyphAtlases>();
  for (auto entry = atlases.begin(); entry != atlases.end(); ++entry) {
    if (entry->key == set.key && entry->count == count && entry->inner == inner) {
      // Most recently used last.
      std::rotate(entry, entry + 1, atlases.end());
      return &atlases.back();
    }
  }
  const int columns = static_cast<int>(std::min<std::size_t>(count, 8));
  auto image = rasterize_glyphs(target, set, count, inner, columns);
  if (!image) return nullptr;
  if (atlases.size() >= kGlyphAtlasEntries) atlases.erase(atlases.begin());
  atlases.push_back({set.key, count, inner, kGlyphAtlasPad, columns, std::move(image)});
  return &atlases.back();
}

int glyph_shape_kind(core::HalftoneShape shape) {
  switch (shape) {
    case core::HalftoneShape::triangle: return 1;
    case core::HalftoneShape::square: return 2;
    case core::HalftoneShape::diamond: return 3;
    case core::HalftoneShape::hexagon: return 4;
    case core::HalftoneShape::characters:
    case core::HalftoneShape::shape_set: return 5;
    case core::HalftoneShape::circle:
    case core::HalftoneShape::custom: break;
  }
  return 0;
}

}  // namespace

sk_sp<SkShader> halftone_fx_shader(SkSurface& target, const core::EvaluatedEffect& effect,
    core::Rect bounds, core::Rect source_bounds, double scale, const sk_sp<SkImage>& input) {
  const auto* runtime = halftone_runtime();
  if (!runtime || !input || !(scale > 0)) return nullptr;
  if (!(source_bounds.width > 0) || !(source_bounds.height > 0)) source_bounds = bounds;
  const auto& settings = effect.halftone;
  SkRuntimeEffectBuilder builder(sk_ref_sp(runtime));
  const auto bind = [&](const char* child, std::string_view property, double base, double multiplier) {
    auto shader = effect_parameter(effect, property, base, bounds, scale, multiplier);
    if (!shader) return false;
    builder.child(child) = std::move(shader);
    return true;
  };
  constexpr double kRadians = .017453292519943295;
  if (!bind("markSize", "halftone.size", settings.size, 1) ||
      !bind("markRotation", "halftone.rotation", settings.rotation, kRadians) ||
      !bind("markJitter", "halftone.jitter", settings.jitter, 1) ||
      !bind("markReveal", "halftone.reveal", settings.reveal, 1) ||
      !bind("markCycle", "halftone.cycle", settings.cycle, 1)) return nullptr;

  const double spacing_px = std::max(settings.spacing * scale, 1e-3);
  const double size_ceiling = std::clamp(parameter_ceiling(effect, "halftone.size", settings.size), 0.0, 4.0);
  const double jitter_ceiling = std::clamp(parameter_ceiling(effect, "halftone.jitter", settings.jitter), 0.0, 1.0);
  // Half diagonal of the largest mark plus the farthest jitter offset and a pixel of antialiasing.
  const double reach_cells = .7072 * size_ceiling + .7072 * jitter_ceiling + 1 / spacing_px;
  // Hexagonal rows are closer than a cell, so they bound the neighbourhood.
  const int neighbors = std::clamp(static_cast<int>(std::ceil(reach_cells / .8660254 + .5)), 1, 3);

  const int mark_kind = glyph_shape_kind(settings.shape);
  const auto& set = effect.halftone_glyphs.set;
  std::size_t glyph_count = 0;
  int atlas_columns = 1;
  int atlas_inner = 1;
  int atlas_pad = 0;
  builder.child("atlas") = SkShaders::Color(SK_ColorTRANSPARENT);
  if (mark_kind == 5 && set && !set->glyphs.empty()) {
    glyph_count = std::min(set->glyphs.size(), core::kHalftoneMaxGlyphs);
    const auto* atlas = glyph_atlas(target, *set, glyph_count, glyph_tier(spacing_px * std::max(size_ceiling, .25)));
    if (!atlas) return nullptr;
    builder.child("atlas") = atlas->image->makeShader(SkTileMode::kDecal, SkTileMode::kDecal,
        SkSamplingOptions(SkFilterMode::kLinear));
    atlas_columns = atlas->columns;
    atlas_inner = atlas->inner;
    atlas_pad = atlas->pad;
  }

  // Ticks wrap long before int overflow; a wrap only reshuffles cycling glyphs once.
  const double ticks = std::floor(std::max(effect.halftone_seconds, 0.0) * std::max(settings.cycle_rate, 0.0));
  const int cycle_tick = std::isfinite(ticks) ? static_cast<int>(std::fmod(ticks, 1073741824.0)) : 0;
  const auto ink = working_color(settings.ink);

  builder.child("image") = input->makeShader(SkTileMode::kDecal, SkTileMode::kDecal,
      SkSamplingOptions(SkFilterMode::kLinear));
  builder.uniform("origin") = SkV2{float((source_bounds.x - bounds.x) * scale),
                                   float((source_bounds.y - bounds.y) * scale)};
  builder.uniform("center") = SkV2{float((source_bounds.x + source_bounds.width * .5 - bounds.x) * scale),
                                   float((source_bounds.y + source_bounds.height * .5 - bounds.y) * scale)};
  builder.uniform("spacingPx") = float(spacing_px);
  builder.uniform("angle") = float(settings.angle * kRadians);
  builder.uniform("reachPx") = float(reach_cells * spacing_px);
  builder.uniform("cycleRate") = float(settings.cycle_rate);
  builder.uniform("ink") = SkV4{ink.fR, ink.fG, ink.fB, ink.fA};
  builder.uniform("channel") = int(settings.channel);
  builder.uniform("grid") = int(settings.grid);
  builder.uniform("markKind") = mark_kind;
  builder.uniform("fit") = int(settings.fit);
  builder.uniform("invertTone") = int(settings.invert);
  builder.uniform("preserveColors") = int(settings.preserve_colors);
  builder.uniform("neighbors") = neighbors;
  builder.uniform("seed") = int(settings.seed);
  builder.uniform("cycleTick") = cycle_tick;
  builder.uniform("glyphCount") = int(glyph_count);
  builder.uniform("atlasColumns") = atlas_columns;
  builder.uniform("atlasCell") = float(atlas_inner + 2 * atlas_pad);
  builder.uniform("atlasPad") = float(atlas_pad);
  builder.uniform("atlasInner") = float(atlas_inner);
  return builder.makeShader();
}

}  // namespace vecto::renderer::detail
