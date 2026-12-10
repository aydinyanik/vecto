#include "vecto/core/paint_brush_dabs.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "../geometry/brush_dynamics.hpp"
#include "paint_brush_artwork.hpp"

#include <algorithm>
#include <cmath>

// Art and pattern brushes on Paint Layers paint a textured ribbon along the
// stroke. The dabber emits ribbon vertices;
// the stroke kernel fills the ribbon's quads with the artwork, fitted to the
// whole stroke with the vector rules and re-fitted live as it grows.
namespace vecto::core {

bool PaintBrushDabber::ribbon_brush() const noexcept { return artwork_ && (artwork_->art || artwork_->pattern); }

std::shared_ptr<const PaintArtworkMap> PaintBrushDabber::artwork_map() const {
  const auto& p = *preset_;
  auto map = std::make_shared<PaintArtworkMap>();
  const double unit = base_diameter_ * pixels_per_world_;  // brush width, layer pixels
  if (artwork_->art) {
    if (!artwork_->image) return nullptr;
    map->image = artwork_->image;
    map->fitting = p.brush_fitting;
    map->guide_start = float(p.brush_guide_start);
    map->guide_end = float(p.brush_guide_end);
    map->natural = artwork_->tile_width * unit;
  } else {
    map->pattern = true;
    const auto tile = [&](const PaintArtTile& t) { return PaintArtworkMap::Tile{t.image, t.length * unit}; };
    if (!artwork_->all_tile.image) return nullptr;
    map->middle.push_back(tile(artwork_->all_tile));
    for (const auto& variant : artwork_->variant_tiles) map->middle.push_back(tile(variant));
    if (artwork_->start_tile) map->start = tile(*artwork_->start_tile);
    if (artwork_->end_tile) map->end = tile(*artwork_->end_tile);
    map->variants = p.brush_variants;
    map->seed = seed_;
    map->unit = unit;
    map->tile_length = artwork_->tile_width * unit;
    map->step = std::max(std::min(.01, p.brush_spacing), std::clamp(p.brush_spacing, .002, 10.0) * artwork_->tile_width) * unit;
  }
  // Mapped or varying color channels change along the stroke: ribbon vertices
  // carry their values and the table below holds the colorization alone.
  // Artwork that keeps its own colors has no table and always takes them there.
  const bool keeps_colors = p.brush_colorization == BrushColorization::original && p.brush_preserve_color;
  const auto& mappings = p.brush_behavior.get().mappings;
  const bool mapped = std::ranges::any_of(mappings.begin() + kBrushHueChannel, mappings.begin() + kBrushBrightnessChannel + 1, [](const BrushMapping& mapping) {
    return mapping.active();
  });
  map->color_dynamics = mapped || (keeps_colors && (p.brush_hue != 0 || p.brush_saturation != 1 || p.brush_brightness != 1));
  const double hue = map->color_dynamics ? 0.0 : p.brush_hue;
  const double saturation = map->color_dynamics ? 1.0 : std::clamp(p.brush_saturation, 0.0, 1.0);
  const double brightness = map->color_dynamics ? 1.0 : std::clamp(p.brush_brightness, 0.0, 1.0);
  const bool varied = hue != 0 || saturation != 1 || brightness != 1;
  // Artwork carries only luminance and alpha unless it keeps its own colors.
  if (!keeps_colors) {
    const auto stroke = geometry::brush_secondary_blend({session_.color[0], session_.color[1], session_.color[2], 1,
        ColorSpace::linear_srgb}, p.brush_secondary_color, std::clamp(p.brush_secondary_mix, 0.0, 1.0));
    const bool original = p.brush_colorization == BrushColorization::original;
    map->colors.resize(256);
    for (std::size_t i = 0; i < map->colors.size(); ++i) {
      const double g = double(i) / double(map->colors.size() - 1);
      const Color grey{g, g, g, 1, ColorSpace::srgb};
      // Original colorization paints the Stroke color at every grey level.
      const auto color = color_in_space(original && !varied ? stroke
          : geometry::brush_vary_color(original ? stroke : grey, stroke, p.brush_colorization, hue, saturation, brightness),
          ColorSpace::linear_srgb);
      map->colors[i] = {float(color.red), float(color.green), float(color.blue)};
    }
  }
  return map;
}

}  // namespace vecto::core
