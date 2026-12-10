#pragma once
#include "vecto/core/brush.hpp"

#include <array>
#include <cstdint>
#include <memory>
#include <vector>

namespace vecto::core {

// A raster brush tip as a signed distance field in dab space, where the unit disc
// is the round tip. Distance fields keep edges sharp and antialiased at any dab
// size and let hardness soften any shape the way it softens the round tip.
struct PaintTipShape final {
  static constexpr int kSize = 128;
  std::vector<float> distance;  // kSize² texels over [-extent, extent]²; negative inside
  double extent{1};             // half-size of the texel domain, in unit-disc radii
  double depth{1};              // deepest inside distance; normalizes hardness falloff
  // Bounds of the shape in dab space (min x, min y, max x, max y): the kernel
  // visits only this box, which matters for narrow tips such as ribbon strips.
  std::array<double, 4> bounds{-1, -1, 1, 1};
  // Image tips: coverage is the tip image (white = paint) spanning `bounds`, with
  // a box-filtered mip chain; hardness does not apply and `distance` is empty.
  struct ImageLevel { int width{}, height{}; std::vector<std::uint8_t> texels; };
  std::vector<ImageLevel> image;
};

// Contours are in vector tip units (the round tip has radius 0.5), as the vector
// brush tips and captured tip artwork use; they are doubled into dab space.
[[nodiscard]] std::shared_ptr<const PaintTipShape> make_paint_tip(
    const std::vector<std::vector<Point>>& contours, bool even_odd = false);
// A union of captured artwork shapes (each with its own fill rule) clipped to
// low <= x <= high and shifted so x = center is the dab origin. Infinite bounds
// keep the whole shape. Cached by content within a fixed memory bound.
[[nodiscard]] std::shared_ptr<const PaintTipShape> paint_art_tip(
    const std::vector<const BrushArtShape*>& shapes, double low, double high, double center);
// An image tip's mip chain, cached by content within a fixed memory bound; null
// without an image (the round tip then applies).
[[nodiscard]] std::shared_ptr<const PaintTipShape> paint_image_tip(const BrushTextureImage& image);
// Built-in tips are built once and shared; the round tip is analytic (null).
[[nodiscard]] std::shared_ptr<const PaintTipShape> builtin_paint_tip(BrushTip tip);
struct AppearanceEntry;
// The brush cursor: a preset's tip at rest, in world units around `center` for
// a brush of `radius` — its shape, direction and flips, flattening and nib
// angle, before dynamics and with the stroke heading +x. Empty where a circle
// shows it: no preset, an unflattened round tip, or captured artwork.
[[nodiscard]] std::vector<Point> paint_tip_outline(const AppearanceEntry& preset, Point center, double radius);

}  // namespace vecto::core
