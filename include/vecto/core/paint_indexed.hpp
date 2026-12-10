#pragma once
// Indexed Color operations (docs/features/fill.md, FILL-004): resolving entry
// slots to pixels, writing fills, applying pixel edits back, and conversion.
#include "vecto/core/paint_fill.hpp"
#include "vecto/core/paint_layer.hpp"

#include <cstdint>
#include <optional>
#include <stop_token>
#include <vector>

namespace vecto::core {

// Pixels of an indexed layer with its current entry colors. Unchanged index tiles
// with unchanged colors resolve to the same tile objects (a bounded cache), so
// renderers and edits see which tiles changed.
[[nodiscard]] PaintTileMap resolve_indexed_paint(const PaintIndexedColor&, PaintPixelFormat);

// Writes entry `slot` (1-based) at `coverage` through the region, clipped by
// `selection`; Target compares existing coverage with one half. `behind_lines`
// keeps pixels mostly covered by another entry (the layer's own lines).
[[nodiscard]] PaintIndexTileMap fill_index_pixels(const PaintIndexedColor&, const PaintFillRegion&, std::uint16_t slot,
                                                  double coverage, const PixelMask* selection,
                                                  PaintFillTarget = PaintFillTarget::any, bool behind_lines = false,
                                                  std::stop_token = {});

// A pixel edit (eraser, Fill Leftovers) made on `base_resolved`, mapped back:
// changed pixels keep their entry with the edited alpha as coverage, take the
// entry whose color they now show, or empty when transparent.
[[nodiscard]] PaintIndexTileMap apply_indexed_edit(const PaintIndexedColor& base, const PaintTileMap& base_resolved,
                                                   const PaintTileMap& edited);

// Convert to Indexed Color: one private entry per distinct color (alpha becomes
// coverage). Fails above kMaximumPaintColorEntries colors. `soft` counts pixels
// that were partly transparent.
struct PaintIndexConversion final {
  PaintIndexedColor indexed;
  std::size_t soft{};
};
[[nodiscard]] std::optional<PaintIndexConversion> index_paint_tiles(const PaintTileMap&, std::stop_token = {});

// Pixels using entry `slot`, weighted by coverage, and every entry's pixel count.
[[nodiscard]] PixelMask paint_index_entry_mask(const PaintIndexedColor&, std::uint16_t slot, std::stop_token = {});
[[nodiscard]] std::vector<std::size_t> paint_index_use_counts(const PaintIndexedColor&);

}  // namespace vecto::core
