#pragma once
#include "vecto/core/appearance.hpp"
#include "vecto/core/paint_texture.hpp"
#include "vecto/core/paint_tip.hpp"

#include <array>
#include <memory>
#include <optional>
#include <vector>

namespace vecto::core {

// One tip of a captured-artwork stamp. `color` is the shapes' source color when
// the preset keeps artwork colors; otherwise the stamp takes the stroke color.
struct PaintArtPiece final {
  std::shared_ptr<const PaintTipShape> tip;
  std::optional<Color> color;
};

// A whole tile or one strip of an art ribbon section. Positions are in artwork
// units (1 = brush diameter), relative to the start of the stamp's section.
struct PaintArtStamp final {
  std::vector<PaintArtPiece> pieces;
  double low{}, high{}, center{};
};

// One pattern tile rasterized for the ribbon, centered on its own middle;
// `length` is its natural length in artwork units (1 = brush width).
struct PaintArtTile final {
  std::shared_ptr<const PaintArtImage> image;
  double length{};
};

// Captured artwork prepared for raster stamping. Scatter stamps whole variant
// groups. Art and pattern brushes paint a textured ribbon along the stroke,
// fitted to the whole stroke as on vector strokes and re-fitted live: art
// stretches one image, pattern brushes lay tile images.
struct PaintArtwork final {
  double tile_width{1};                 // middle artwork length; spacing multiplies it
  PaintArtStamp all;                    // every middle shape (Variants: All)
  std::vector<PaintArtStamp> variants;  // one stamp per variant group
  // Art: the artwork as an image, mapped along the stroke at composite.
  std::shared_ptr<const PaintArtImage> image;
  // Pattern: middle tiles (All, then each variant group) and start/end tiles.
  PaintArtTile all_tile;
  std::vector<PaintArtTile> variant_tiles;
  std::optional<PaintArtTile> start_tile, end_tile;
  bool art{}, pattern{};
  bool colored{};  // some piece keeps its source color
};

// Null unless the preset is a scatter, pattern or art brush with middle artwork.
[[nodiscard]] std::shared_ptr<const PaintArtwork> prepare_paint_artwork(const AppearanceEntry& preset);
// The Dual Brush secondary artwork: every shape as one uncolored stamp.
[[nodiscard]] std::shared_ptr<const PaintArtwork> prepare_paint_mask_artwork(const std::vector<BrushArtShape>& art);

}  // namespace vecto::core
