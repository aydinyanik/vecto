#pragma once
#include "vecto/core/paint_layer_stroke.hpp"
#include "vecto/core/brush_grain.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <vector>

namespace vecto::core {

// Steps of squared distance in the round falloff table. A hard dab's one-pixel
// rim spans 2 / radius of that range, so large dabs get finer tables: at least
// 32 steps across the rim up to radius 2048 (65536 steps); 1024 up to radius 64.
[[nodiscard]] inline int paint_falloff_steps(double radius_px) noexcept {
  if (!(radius_px > 64)) return 1024;
  return int(std::min<std::uint64_t>(65536, std::bit_ceil(std::uint64_t(std::ceil(16 * std::min(radius_px, 1e6))))));
}
// sqrt(i / steps) for i in 0..steps, built once per table size.
[[nodiscard]] const std::vector<double>& paint_falloff_radii(int steps);

// One dab's kernel inputs (PaintLayerStroke::setup_dab): the layer pixels it can
// cover, its unit-disc mapping and its coverage model. The CPU kernel
// (render_once) and GPU wet mixing's coverage pass share them.
struct PaintLayerStroke::DabSetup final {
  const PaintTextureFrame* frame{};
  const PaintTipShape* tip{};
  std::array<double, 4> inv{};  // inverse axes: pixel offsets to the unit disc
  std::array<double, 4> box{};  // shaped tips: their bounds grown by the rim, unit space
  std::int64_t x0{}, y0{}, x1{}, y1{};  // inclusive layer-pixel box
  double radius_px{};
  float flow{}, ceiling{};
  // |inv * (dx, dy)|^2 = a dx^2 + 2 cross dx dy + cy dy^2.
  double a{}, cross{}, cy{};
  double anisotropy{};
  bool shaped{}, aliased{};
  const std::array<float, 8>* rings{};
  std::array<float, 4> inverse{};
  float isotropic_scale{}, depth{1}, soft{}, texels{}, texel_origin{};
  std::array<float, 3> shading{};
  // Tip textures follow each dab: unit-disc coordinates scaled to dab diameters.
  // Canvas grain with Height blend stays on the page instead (`canvas`): its
  // texture coordinates are s = map[0] u + map[1] v + map[2] and
  // t = map[3] u + map[4] v + map[5].
  struct TipLayer {
    const Texture* texture;
    PaintTextureParameters parameters;
    float scale;
    bool canvas{};
    std::array<double, 6> map{};
  };
  std::vector<TipLayer> tip_layers;
  // The paper under a leaning tip that has no grain of its own (brush_lean_marks):
  // the brush's first canvas dry grain image, at s = c[0] u + c[1] v + c[2] and
  // t = c[3] u + c[4] v + c[5] in unit-disc coordinates.
  const Texture* paper{};
  std::array<double, 6> paper_coordinates{};
  int paper_level{};
  float paper_cross{};  // scales the lean's perpendicular in the unit disc to -1..1 across the tip
  bool textured{};
  float height{};  // Height blend of the dab's grain layers (brush_grain_height)
  // Image tips: the mip level nearest one texel per pixel spans the tip bounds.
  const PaintTipShape::ImageLevel* image{};
  float image_sx{}, image_sy{};
  // Tiles are independent, so each covered tile accumulates on its own lane.
  struct Span { PaintTileKey key; Work* tile; };
  std::vector<Span> spans;

  // Stacked soft discs: coverage at unit radius rho, each disc rim antialiased
  // over one pixel (`pixels` per unit radius).
  [[nodiscard]] float ring_coverage(float rho, float pixels) const noexcept {
    float clear = 1.F;
    for (int k = 0; k < 8; ++k)
      clear *= 1.F - (*rings)[std::size_t(k)] * std::clamp(.5F - (rho - float(k + 1) / 8.F) * pixels, 0.F, 1.F);
    return 1.F - clear;
  }

  [[nodiscard]] float image_coverage(float u, float v) const noexcept {
    const float fx = (u - float(tip->bounds[0])) * image_sx - .5F, fy = (v - float(tip->bounds[1])) * image_sy - .5F;
    if (!(fx > -1.F && fy > -1.F && fx < float(image->width) && fy < float(image->height))) return 0.F;
    const int ix = int(std::floor(fx)), iy = int(std::floor(fy));
    const float tx = fx - float(ix), ty = fy - float(iy);
    const auto at = [&](int i, int j) {
      return i < 0 || j < 0 || i >= image->width || j >= image->height ? 0.F
          : float(image->texels[std::size_t(j) * std::size_t(image->width) + std::size_t(i)]);
    };
    const float top = at(ix, iy) + (at(ix + 1, iy) - at(ix, iy)) * tx;
    const float bottom = at(ix, iy + 1) + (at(ix + 1, iy + 1) - at(ix, iy + 1)) * tx;
    const float value = (top + (bottom - top) * ty) * (1.F / 255.F);
    return aliased ? (value > .5F ? flow : 0.F) : value * flow;
  }

  // Shaped coverage: unit-space distance d with its unit-space gradient, mapped
  // to a pixel distance through the inverse axes for a one-pixel rim.
  [[nodiscard]] float shaped_coverage(float u, float v) const noexcept {
    if (image) return image_coverage(u, v);
    float d, gu, gv;
    if (tip) {
      // Bilinear distance lookup; outside the domain is outside the tip.
      const float fx = (u + texel_origin) * texels - .5F, fy = (v + texel_origin) * texels - .5F;
      constexpr int n = PaintTipShape::kSize;
      if (!(fx > -1.F && fy > -1.F && fx < float(n) && fy < float(n))) return 0.F;
      const int ix = std::clamp(int(std::floor(fx)), 0, n - 2), iy = std::clamp(int(std::floor(fy)), 0, n - 2);
      const float tx = std::clamp(fx - float(ix), 0.F, 1.F), ty = std::clamp(fy - float(iy), 0.F, 1.F);
      const float* row = tip->distance.data() + std::size_t(iy) * n + std::size_t(ix);
      const float top = row[0] + (row[1] - row[0]) * tx, bottom = row[n] + (row[n + 1] - row[n]) * tx;
      d = top + (bottom - top) * ty;
      gu = ((row[1] - row[0]) * (1.F - ty) + (row[n + 1] - row[n]) * ty) * texels;
      gv = (bottom - top) * texels;
    } else {
      const float rho = std::sqrt(u * u + v * v);
      d = rho - 1.F;
      gu = rho > 1e-6F ? u / rho : 1.F;
      gv = rho > 1e-6F ? v / rho : 0.F;
    }
    // Isotropic dabs scale distances uniformly (|grad d| = 1 in unit space).
    float scale = isotropic_scale;
    if (scale == 0.F) {
      const float gx = gu * inverse[0] + gv * inverse[1], gy = gu * inverse[2] + gv * inverse[3];
      scale = 1.F / std::max(std::sqrt(gx * gx + gy * gy), 1e-6F);
    }
    if (aliased) return d * scale < -.25F ? flow : 0.F;
    // Rings measure depth like the round tip's radius: rho = 1 at the rim.
    if (rings) return ring_coverage(1.F + d / depth, scale * depth) * flow;
    const float edge = std::clamp(.5F - d * scale, 0.F, 1.F);
    const float t = std::clamp(-d / soft, 0.F, 1.F);
    return std::min(edge, t * t * (3.F - 2.F * t)) * flow;
  }

  [[nodiscard]] float tip_texture(float u, float v) const noexcept {
    float alpha = 1.F;
    bool deposited = false;
    const float side = u*shading[1]+v*shading[2];
    // No grain in the tip: the lean shapes the contact itself. On paper the
    // lifted side keeps the marks whose tooth it still touches.
    if (tip_layers.empty()) {
      if (!paper) return brush_lean_contact(side, shading[0]);
      const float contact = brush_lean_edge(side, shading[0]);
      const float cross_shade = (v * shading[1] - u * shading[2]) * paper_cross;
      const float lift = std::max(brush_lean_lift(side, shading[0]), brush_lean_flank(cross_shade, shading[0]));
      if (!(contact > 0.F) || !(lift > 0.F)) return contact;
      const auto& c = paper_coordinates;
      const auto& layer = *paper->layer;
      const float paper_height = paper->source->sample(c[0] * u + c[1] * v + c[2], (c[3] * u + c[4] * v + c[5]) * layer.aspect, paper_level);
      return contact * brush_lean_marks(layer.invert ? 1.F - paper_height : paper_height, lift);
    }
    const float edge = std::min(1.F, std::sqrt(u * u + v * v));
    for (const auto& [t, p, scale, canvas, map] : tip_layers) {
      const double s = canvas ? map[0] * u + map[1] * v + map[2] : (u * p.cosine + v * p.sine) * scale + t->layer->offset_s;
      const double r = canvas ? map[3] * u + map[4] * v + map[5] : (-u * p.sine + v * p.cosine) * scale + t->layer->offset_t;
      float value = paint_texture_value(*t->layer, *t->source, t->aux, s, r, p.level, edge, frame->pressure);
      value = t->layer->deposition ? brush_grain_deposition(value, p.strength, side, shading[0], t->layer->deposition_softness)
          : 1.F + (value - 1.F) * p.strength;
      deposited |= t->layer->deposition;
      alpha += (paint_mask_blend(alpha, value, t->layer->blend) - alpha) * t->layer->opacity;
    }
    return deposited ? std::clamp(alpha, 0.F, 1.F) : brush_contact_shading(std::clamp(alpha, 0.F, 1.F), side, shading[0]);
  }

  // Height blend: the factor that turns `coverage` (the tip's shape times the
  // dab's flow, above zero) into the paint that rises over `grain`. Flow is the
  // load on the brush: less of it reaches less of the grain, with whole paint.
  [[nodiscard]] float relief(float coverage, float grain) const noexcept {
    return brush_grain_height(std::min(coverage, 1.F), grain, height) / coverage;
  }

  // Four-lane batches over a row's pixels (paint_dab_lanes.cpp): for each index k
  // in `pixels`, out[k] is shaped_coverage or tip_texture at (u[k], v[k]), with
  // the same operations in the same order, so the values are identical.
  void shaped_coverage_lanes(const float* u, const float* v, const std::uint16_t* pixels, std::size_t count,
                             float* out) const noexcept;
  void tip_texture_lanes(const float* u, const float* v, const std::uint16_t* pixels, std::size_t count,
                         float* out) const noexcept;
  void image_coverage_lanes(const float* u, const float* v, const std::uint16_t* pixels, std::size_t count,
                            float* out) const noexcept;
};

// A textured row's coverage accumulated into its mask, four pixels at a time, as
// render_once's loop does for pixels without owners or dab colors: grain applies
// where coverage is positive, saturated pixels keep their value. Returns whether
// any pixel changed.
[[nodiscard]] bool paint_accumulate_lanes(float* mask, const float* coverage, const float* grain, std::size_t count,
                                          bool maximum, float ceiling, bool aliased, float saturated) noexcept;

}  // namespace vecto::core
