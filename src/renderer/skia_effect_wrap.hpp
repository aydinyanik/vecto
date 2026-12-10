#pragma once

#include "vecto/core/document_value_types.hpp"
#include "vecto/core/effect_wrap.hpp"
#include "vecto/core/noise_tiling.hpp"
#include "vecto/core/pattern_intent.hpp"

#include <array>
#include <optional>

class SkCanvas;
class SkSurface;

namespace vecto::core {
struct DrawItem;
struct EvaluatedArtboard;
struct EvaluatedPatternTile;
}  // namespace vecto::core

namespace vecto::renderer::detail {

// Cache identity of a stack's wrap or of its Seamless paint (see EffectWrap::identity).
using WrapIdentity = std::array<double, 12>;

// The rectangle an item's FX and Seamless noise repeat with: a Pattern's tile, on
// its lattice, or a seamless artboard's page, on the axes the artboard repeats.
// Area-local units put the rectangle at [-W/2, W/2) x [-H/2, H/2).
struct WrapArea final {
  core::AffineTransform area_to_world{};
  double width{};
  double height{};
  core::PatternLatticeBasis basis{};
  bool horizontal{true};
  bool vertical{true};
  // A seamless artboard rather than a Pattern tile.
  bool artboard{};
};

// The page of a seamless artboard as a wrap area; nullopt when it is not seamless.
[[nodiscard]] std::optional<WrapArea> artboard_wrap_area(const core::EvaluatedArtboard& board) noexcept;

// Active while a Pattern draws its members' lattice copies (skia_pattern_draw.cpp) or
// a seamless artboard draws its artwork (skia_scene_draw.cpp): FX stacks wrap at this
// area's edges and Seamless noise repeats with it. Areas nest; an empty scope hides
// the outer area, for a board drawn inside another board that is not seamless.
class WrapAreaScope final {
 public:
  explicit WrapAreaScope(const core::EvaluatedPatternTile& tile) noexcept;
  explicit WrapAreaScope(std::optional<WrapArea> area) noexcept;
  ~WrapAreaScope();
  WrapAreaScope(const WrapAreaScope&) = delete;
  WrapAreaScope& operator=(const WrapAreaScope&) = delete;

 private:
  std::optional<WrapArea> area_;
  const WrapArea* previous_;
};

// The innermost wrap area being drawn, or null outside every Pattern and seamless board.
[[nodiscard]] const WrapArea* active_wrap_area() noexcept;

// The axes a Seamless noise repeats on inside `area`.
[[nodiscard]] core::NoiseTileAxes noise_tile_axes(const WrapArea& area) noexcept;

// Cache identity of the active wrap area for an item whose paint repeats with it
// (a Seamless noise): its FX raster depends on the area even when the stack does not
// wrap. Zero outside a wrap area or without such paint.
[[nodiscard]] WrapIdentity seamless_paint_identity(const core::DrawItem& item) noexcept;

// An FX stage raster's pixels in the active wrap area's space, anchored at the owner's
// origin: a Seamless noise mapped through it repeats with the area and slides with
// its owner, whose rotation and scale it ignores. `bounds` and `scale` describe the
// raster; `world` is its owner's matrix, unless `world_to_owner` marks a world-space
// scope raster. Nullopt outside a wrap area.
struct SeamlessEffectFrame final {
  const WrapArea* area{};
  core::AffineTransform pixels_to_pattern{};
};
[[nodiscard]] std::optional<SeamlessEffectFrame> seamless_effect_frame(
    core::Rect bounds, double scale, core::AffineTransform world,
    const std::optional<core::AffineTransform>& world_to_owner) noexcept;

// One tile as a periodic cell of whole pixels, for a filter that labels the tile as a
// torus instead of reading it through padding (Flood Fill, texture-maps.md section
// 6.5). Pixel (u, v) covers [u, u+1) x [v, v+1) of the cell; its lattice neighbours
// across an edge that wraps lie `shift_x` pixels along on the opposite row (Brick) or
// `shift_y` pixels down on the opposite column (Half-drop).
struct WrapCell final {
  int width{}, height{};
  int shift_x{}, shift_y{};
  bool wrap_x{}, wrap_y{};
  // Cell pixels to the stage raster's pixels.
  core::AffineTransform cell_to_raster{};
  // Tile size in area-local units, and owner-local area per area-local square unit.
  double tile_width{}, tile_height{};
  double owner_area_scale{};
};

// How one item's FX stack wraps at the edges of the wrap area drawing it (a Pattern's
// tile or a seamless artboard's page; "the tile" below).
//
// The stack raster grows to hold the whole tile plus the filters' reach. Before the
// first spatial stage, every lattice copy of the content is folded into the tile.
// Each spatial stage then reads the tile as a periodic image across the edges it
// wraps and as a hard edge across the others, and the composited result is clipped
// to the tile: the copies of the item tile it seamlessly. Across an axis a seamless
// artboard does not repeat, the stack reads its input as on any other artboard.
//
// Inactive outside a wrap area, without an active filter that has a Wrap Edges setting
// (Off included: it confines the filter to the tile) or a graph with a Data result (opaque
// across its raster), and when the stack's bounds
// stay inside the tile on its repeating axes (nothing reaches an edge there).
class EffectWrap final {
 public:
  [[nodiscard]] static EffectWrap plan(const core::DrawItem& item) noexcept;

  [[nodiscard]] bool active() const noexcept { return active_; }
  // The stack's owner-local bounds grown to the tile and the filters' reach.
  [[nodiscard]] core::Rect raster_bounds(core::Rect bounds) const noexcept;
  // Cache identity: owner-local to area-local, tile size, lattice shifts and axes.
  [[nodiscard]] WrapIdentity identity() const noexcept;

  // Folds every lattice copy of the stack's input into the tile, once, before the
  // first stage and before any branch keeps a copy of that input.
  void fold_input(SkSurface& current, core::Rect bounds, double scale);
  // Runs before each stage. `bounds` (owner-local) and `scale` describe `current`.
  void prepare_stage(SkSurface& current, core::Rect bounds, double scale, core::EffectType type,
                     core::EffectWrapEdges edges);
  // Clips the composited result to the tile; `target` draws in owner-local units.
  void clip(SkCanvas& target) const;
  // The tile as a torus for a stage of `type` with `edges` over a raster of `bounds`
  // (owner-local) at `scale`, about as fine as that raster and at most `max_pixels`.
  // Nullopt when the stack does not wrap, the stage wraps no axis, or the area
  // repeats on one axis only (a one-axis seamless artboard).
  [[nodiscard]] std::optional<WrapCell> cell(core::Rect bounds, double scale, core::EffectType type,
                                             core::EffectWrapEdges edges, double max_pixels) const noexcept;

 private:
  void fold(SkSurface& current, core::Rect bounds, double scale) const;

  bool active_{};
  bool folded_{};
  core::AffineTransform owner_to_pattern_{};
  core::AffineTransform pattern_to_owner_{};
  double width_{}, height_{};
  core::Point a_{}, b_{};  // lattice basis, area-local
  bool horizontal_{true};  // the area repeats along x
  bool vertical_{true};    // the area repeats along y
  double reach_{};         // owner-local FX outset around the content
};

}  // namespace vecto::renderer::detail
