#pragma once
#include "vecto/core/brush.hpp"
#include "vecto/core/brush_grain.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <future>
#include <memory>
#include <vector>

namespace vecto::core {

// A periodic one-channel raster texture with a box-filtered mip chain. Level 0
// spans one period in both axes with power-of-two dimensions, so sampling wraps
// with a mask. Brush textures are baked into these once per process: evaluating
// the procedural noise per pixel is far too slow for large raster brushes.
struct PaintTextureSource final {
  struct Level {
    int width{}, height{};
    double scale_x{}, scale_y{};  // texels per texture unit
    std::vector<std::uint16_t> texels;
  };
  std::vector<Level> levels;
  double period{1};      // texture units spanned by level 0
  float low{}, high{1};  // decoded value range

  [[nodiscard]] double density() const noexcept { return levels.empty() ? 1 : levels[0].scale_x; }
  // Bilinear sample at texture coordinates (s, t) in texture units.
  [[nodiscard]] float sample(double s, double t, int level) const noexcept {
    const auto& l = levels[std::size_t(std::clamp(level, 0, int(levels.size()) - 1))];
    const double fx = s * l.scale_x - .5, fy = t * l.scale_y - .5;
    const double ix = std::floor(fx), iy = std::floor(fy);
    const float tx = float(fx - ix), ty = float(fy - iy);
    const auto mx = std::int64_t(l.width - 1), my = std::int64_t(l.height - 1);
    const auto x0 = std::size_t(std::int64_t(ix) & mx), x1 = std::size_t((std::int64_t(ix) + 1) & mx);
    const auto y0 = std::size_t(std::int64_t(iy) & my) * std::size_t(l.width);
    const auto y1 = std::size_t((std::int64_t(iy) + 1) & my) * std::size_t(l.width);
    const float a = l.texels[y0 + x0], b = l.texels[y0 + x1], c = l.texels[y1 + x0], d = l.texels[y1 + x1];
    const float top = a + (b - a) * tx, bottom = c + (d - c) * tx;
    return low + (high - low) * ((top + (bottom - top) * ty) * (1.F / 65535.F));
  }
};

// Procedural bakes span kPaintTexturePeriod texture units at kPaintTextureDensity
// texels per unit; images span one unit at their power-of-two width.
inline constexpr double kPaintTexturePeriod = 16;
inline constexpr double kPaintTextureDensity = 64;
[[nodiscard]] inline double paint_image_texture_density(const BrushTextureImage& image) noexcept {
  return double(std::bit_ceil(std::max(image.width, 4U)));
}

// Shared and built asynchronously; the stroke kernel waits only on first use.
using PaintTextureFuture = std::shared_future<std::shared_ptr<const PaintTextureSource>>;
// Procedural sources are cached per kind; `aux` selects crayon's paper drift.
[[nodiscard]] PaintTextureFuture paint_procedural_texture(BrushTexture kind, bool aux = false);
[[nodiscard]] PaintTextureFuture paint_image_texture(const BrushTextureImage& image);

// Per-dab texture parameters: tile size, rotation and strength per layer.
struct PaintTextureParameters final {
  float tile{1};  // canvas/along stroke: layer pixels per texture unit; tip: dab diameters
  float inverse_tile{1};  // 1 / tile: per-pixel work avoids divisions
  float cosine{1}, sine{}, strength{};
  int level{};    // mip level (canvas/along stroke)
};

// Where a stroke's texture is evaluated for one dab: the unscattered path point
// and frame, in layer pixels. Pixels take the frame of the dab that last covered
// them, so along-stroke coordinates continue across dabs and tiles.
struct PaintTextureFrame final {
  std::uint32_t index{};
  double x{}, y{};
  float tangent_x{1}, tangent_y{};
  double along{};
  float inverse_half_width{1}, pressure{.55F};
  std::array<PaintTextureParameters, 9> layers{};  // eight stroke layers and the Dual Brush grain
};

// Whether a Paint Layer evaluates a grain layer in each dab: tip grain, and
// canvas grain with Height blend, which the tip's coverage rises over.
inline bool paint_grain_in_dab(const BrushTextureLayer& layer) noexcept {
  return layer.space == BrushMappingSpace::tip || (layer.space == BrushMappingSpace::canvas && layer.height > 0);
}

// One texture layer prepared for a raster stroke.
struct PaintTextureLayer final {
  PaintTextureFuture source, aux;
  BrushTexture kind{BrushTexture::grain};
  bool image{}, invert{}, deposition{};
  bool dual{};  // the Dual Brush grain: masks the secondary mask instead of the stroke
  BrushMaskBlend blend{BrushMaskBlend::multiply};
  BrushMappingSpace space{BrushMappingSpace::along_stroke};
  float opacity{1}, aspect{1};
  float brightness{}, contrast{};  // brush_grain_value, after invert
  float deposition_softness{};
  float height{};                  // Height blend amount (brush_grain_height)
  // Evaluated in each dab against the tip's coverage rather than when the stroke
  // composites: tip grain, and canvas grain with Height blend.
  bool dab{};
  float movement{1};               // along-stroke grain: scale of the along coordinate
  double density{64};             // texels per texture unit at level 0
  double offset_s{}, offset_t{};  // seed offset in texture units
  PaintTextureParameters fixed;   // canvas layers whose parameters never vary
};

// The art image spans this many artwork heights across, centered on the path,
// so artwork slightly taller than its unit height is kept.
inline constexpr double kPaintArtAcross = 1.1;

// An art brush's artwork rasterized once: premultiplied linear RGBA, 16 bits per
// channel, `width` texels along the artwork and `height` across it.
struct PaintArtImage final {
  int width{}, height{};
  std::vector<std::uint16_t> texels;  // 4 per texel
};

// How an art brush maps the stroke onto its artwork: the vector fitting rules
// (brush_art_position) inverted, from a position along the stroke to a position
// along the artwork.
struct PaintArtworkMap final {
  std::shared_ptr<const PaintArtImage> image;
  BrushFitting fitting{BrushFitting::stretch};
  float guide_start{}, guide_end{1};
  double natural{1};  // artwork length at its own size, layer pixels
  // Stroke-color colorization by grey level (artwork carries only luminance and
  // alpha), linear RGB; empty to keep the artwork's own colors.
  std::vector<std::array<float, 3>> colors;
  // The brush's Hue shift, Saturation and Brightness follow a control or vary:
  // each ribbon vertex carries their values and `colors` leaves them out.
  bool color_dynamics{};

  // Pattern brushes lay tile images along the stroke with the vector tile plan
  // (whole number of tiles, flush start/end tiles, touching tiles stretched).
  struct Tile {
    std::shared_ptr<const PaintArtImage> image;
    double length{};  // natural length, layer pixels
  };
  bool pattern{};
  std::vector<Tile> middle;  // [0] every shape, then each variant group
  Tile start, end;           // no image: none
  BrushVariants variants{BrushVariants::all};
  std::uint64_t seed{};
  double unit{1};         // brush width, layer pixels
  double tile_length{1};  // middle tile length, layer pixels
  double step{1};         // middle repeat, layer pixels

  // Artwork position (0..1) at stroke fraction `f` of a stroke `length` long, or
  // a value outside 0..1 where the stroke has no artwork.
  [[nodiscard]] double artwork_at(double f, double length) const noexcept {
    const double ratio = natural / std::max(length, 1e-4);
    if (fitting == BrushFitting::proportional) {
      const double m = std::min(1., ratio);
      return .5 + (f - .5) / std::max(m, 1e-6);
    }
    if (fitting != BrushFitting::guides) return f;
    const double low = std::min(guide_start, guide_end), high = std::max(guide_start, guide_end);
    const double cap = std::min(ratio, 1. / std::max(1e-4, low + 1 - high));
    const double head = low * cap, tail = 1 - (1 - high) * cap;
    if (f < head) return f / std::max(cap, 1e-9);
    if (f > tail) return 1 - (1 - f) / std::max(cap, 1e-9);
    return low + (high - low) * (f - head) / std::max(tail - head, 1e-9);
  }
};

// Texture layers and Dual Brush settings captured at stroke start.
struct PaintStrokeTexture final {
  std::vector<PaintTextureLayer> layers;  // at most eight in authored order, then the dual grain
  bool owner{};  // stroke layers need the covering dab's frame (along stroke, edge, pressure)
  bool tip{}, stroke{};
  bool dual{}, dual_grain{};
  BrushMaskBlend dual_blend{BrushMaskBlend::multiply};
  float dual_strength{1};
  // Art brushes: the stroke paints its artwork, mapped along the path.
  std::shared_ptr<const PaintArtworkMap> artwork;
};

inline float paint_smooth(float low, float high, float x) noexcept {
  const float t = std::clamp((x - low) / (high - low), 0.F, 1.F);
  return t * t * (3 - 2 * t);
}
// paint_smooth over a fixed span, without a division per pixel.
inline float paint_smooth_span(float low, float inverse_span, float x) noexcept {
  const float t = std::clamp((x - low) * inverse_span, 0.F, 1.F);
  return t * t * (3 - 2 * t);
}

inline float paint_mask_blend(float a, float b, BrushMaskBlend mode) noexcept { return brush_mask_blend(a, b, mode); }

// A layer's mask value at texture coordinates (s, t), before strength, matching
// brush_texture_alpha's procedural intent. Dry media read the paper height
// against thresholds that open toward the stroke edge and close under pressure.
inline float paint_texture_value(const PaintTextureLayer& layer, const PaintTextureSource& source,
                                 const PaintTextureSource* aux, double s, double t, int level,
                                 float edge, float pressure) noexcept {
  float value;
  if (layer.image) {
    value = source.sample(s, t * layer.aspect, level);
  } else {
    const float h = source.sample(s, t, level);
    const float fray = paint_smooth_span(.35F, 1 / .55F, edge), press = (.55F - pressure) * .25F;
    switch (layer.kind) {
      case BrushTexture::chalk: value = paint_smooth_span(.2F + .1F * fray + .5F * press, 1 / .12F, h); break;
      case BrushTexture::charcoal: value = paint_smooth_span(.18F + .1F * fray, 1 / .24F, h); break;
      case BrushTexture::crayon: {
        const float drift = aux ? aux->sample(s, t, level) : 0.F;
        const float threshold = .31F + .3F * paint_smooth_span(.5F, 2.F, edge) + drift + press;
        value = paint_smooth_span(threshold, 1 / .06F, h);
        break;
      }
      default: value = h; break;
    }
  }
  return brush_grain_value(layer.invert ? 1 - value : value, layer.brightness, layer.contrast);
}

// Kinds whose value depends on the stroke edge or pressure.
inline bool paint_texture_needs_frame(BrushTexture kind) noexcept {
  return kind == BrushTexture::chalk || kind == BrushTexture::charcoal || kind == BrushTexture::crayon;
}

}  // namespace vecto::core
