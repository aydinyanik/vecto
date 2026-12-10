#pragma once
// Indexed Color writes shared by the Paint Layer commands (docs/features/fill.md, FILL-004).
#include "vecto/core/document.hpp"
#include "vecto/core/paint_fill.hpp"

#include <functional>
#include <string>

namespace vecto::core {

// Fills the region of indexed `layer` in `document` with the entry for `color`
// (linear premultiplied; alpha is the coverage), clipped by `selection`, behind
// the layer's own lines when `behind_lines`. A private ink reuses the entry whose
// color `shown` (the evaluated document at the edit frame) displays. Returns an
// error message or empty.
[[nodiscard]] std::string write_indexed_fill(Document& document, const Document& shown, const Uuid& layer,
                                             const PaintFillRegion& region, const PaintPixel& color,
                                             bool behind_lines, PaintFillTarget target, const Uuid& swatch,
                                             const PixelMask* selection);
// Makes sure indexed `layer` has the entry for `color` (as above) so pixel edits
// in that color map onto it.
[[nodiscard]] std::string ensure_indexed_entry(Document& document, const Document& shown, const Uuid& layer,
                                               const PaintPixel& color, const Uuid& swatch);
// Runs a pixel edit on an indexed layer's pixels in its entry colors and maps
// the result back onto the entries. Throws what `edit` throws.
[[nodiscard]] std::string edit_indexed_pixels(PaintLayerIntent& layer,
                                              const std::function<PaintTileMap(const PaintLayerIntent&)>& edit);
// A stroke's displayed pixels (started from the layer in `before`, shown with
// the colors of `evaluated`) mapped onto `replacement`'s entries.
[[nodiscard]] std::string map_indexed_stream(const Document& before, const Document& evaluated, const Uuid& layer,
                                             PaintLayerIntent& replacement, const PaintTileMap& tiles);

}  // namespace vecto::core
