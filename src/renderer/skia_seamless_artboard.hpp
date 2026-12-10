#pragma once

#include "skia_effect_wrap.hpp"
#include "vecto/core/document_value_types.hpp"

#include <functional>
#include <optional>
#include <vector>

class SkCanvas;
struct SkRect;

namespace vecto::core {
struct DrawItem;
struct EvaluatedArtboard;
struct EvaluatedScene;
}  // namespace vecto::core

namespace vecto::renderer::detail {

// Seamless artboards (docs/features/procedural-materials.md, section 7).
//
// While a seamless board draws its artwork, its page is the active wrap area
// (skia_effect_wrap.hpp). Each item that reaches past a repeating edge draws again
// once per neighbouring tile it reaches from, shifted by whole pages, right after
// the item itself, so stacking order holds. FX stacks that wrap fold their copies
// themselves and clip to the page, so their shifted draws only show in bleed.

// True when a board of `scene` is seamless: its items draw wrapped copies where the
// items themselves are not, so damage regions and artwork tiles cannot select them.
[[nodiscard]] bool scene_has_seamless_board(const core::EvaluatedScene& scene) noexcept;

// True while the innermost wrap area is a seamless artboard's page: items draw
// their wrapped copies, and batched draws that bypass the per-item path are off.
[[nodiscard]] bool seamless_artboard_active() noexcept;

// Canvas translations of the wrapped copies of `item`, at most a bounded number.
// `canvas_from_world` maps world units into the canvas the item draws on.
[[nodiscard]] std::vector<core::Point> seamless_copy_offsets(const WrapArea& area, const core::DrawItem& item,
                                                             const core::AffineTransform& canvas_from_world);

// The wrap area a board pushes while drawing its artwork: its page when it is
// seamless, an empty area when it is not seamless but drawn inside a seamless
// board (a placed artboard keeps its own coordinates), otherwise none.
[[nodiscard]] std::optional<std::optional<WrapArea>> board_wrap_scope(const core::EvaluatedArtboard& board);

// View > Show Tile Repeats: draws the board's artwork, at full opacity, in the
// tile positions around its page on the axes it repeats. `canvas` is board-local and
// `board_bounds` is the board's rectangle in it.
//
// The page is rendered once into an image whose edges are whole pixels, then
// repeated by the image shader. Content edges on the page edge therefore cover
// their pixels completely, and the board and its tiles share each edge pixel
// exactly, so the view shows no seam the artwork does not have. Returns true when
// that image also drew the board itself; the caller then skips its own artwork
// draw. False when the board is not seamless or no offscreen surface exists; the
// tiles are then drawn directly, with hard tile clips.
[[nodiscard]] bool draw_tile_repeats(SkCanvas& canvas, const core::EvaluatedArtboard& board,
                                     const SkRect& board_bounds,
                                     const std::function<void(SkCanvas&)>& draw_artwork);

}  // namespace vecto::renderer::detail
