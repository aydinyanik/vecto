#pragma once
// Fill tool regions on a Paint Layer's pixel grid (docs/features/fill.md): a
// tolerance flood bounded by sampled pixels, gap closing, and expansion under
// line art. No renderer or framework types enter these results.
#include "vecto/core/paint_layer_stroke.hpp"
#include "vecto/core/pixel_selection.hpp"

#include <array>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <stop_token>
#include <utility>
#include <vector>

namespace vecto::core {

enum class PaintFillExpand : std::uint8_t { line_center, pixels };
// Which pixels of the target a fill may write: all, only unpainted (alpha below
// half) or only painted ones (a repaint).
enum class PaintFillTarget : std::uint8_t { any, unpainted, painted };

struct PaintFillOptions final {
  double tolerance{.12};  // largest channel difference from the clicked pixel, 0..1
  bool contiguous{true};
  double gap{0};          // layer pixels: openings up to this width are closed
  PaintFillExpand expand{PaintFillExpand::line_center};
  double expand_pixels{2};  // PaintFillExpand::pixels
  friend bool operator==(const PaintFillOptions&, const PaintFillOptions&) = default;
};

// Alpha-weighted sRGB bytes of the pixels that bound fills, one tile at a time,
// converted once and shared by every boundary built from this sample.
class PaintFillSample final {
 public:
  using Tile = std::vector<std::array<std::uint8_t, 4>>;
  explicit PaintFillSample(PaintTileMap layer_tiles);                     // the target layer itself
  explicit PaintFillSample(std::shared_ptr<const PaintBackdrop> rendered);  // rendered sources
  // Null where the tile is fully transparent.
  [[nodiscard]] std::shared_ptr<const Tile> tile(PaintTileKey) const;
  [[nodiscard]] std::array<std::uint8_t, 4> pixel(int x, int y) const;

 private:
  PaintTileMap layer_tiles_;
  std::shared_ptr<const PaintBackdrop> rendered_;
  mutable std::mutex mutex_;
  mutable std::map<PaintTileKey, std::shared_ptr<const Tile>> tiles_;
};

// Pixels that differ from one seed color by more than the tolerance (walls),
// and the walls closed by half the gap size. Built once per seed color, sample
// and options; hover previews and clicks over one region reuse it.
struct PaintFillWalls final {
  PixelRect domain;
  std::array<std::uint8_t, 4> seed_color{};
  double tolerance{}, gap{};
  std::vector<std::uint8_t> state;  // kWall | kClosed bits per domain pixel
  static constexpr std::uint8_t kWall = 1, kClosed = 2;
  // Open (not closed) pixels as labelled horizontal runs, domain-local: one
  // label per 4-connected area, so a region is looked up rather than flooded.
  struct Run {
    std::int32_t x0{}, x1{};  // [x0, x1)
    std::uint32_t label{};
  };
  std::vector<std::uint32_t> row_start;  // runs of row y: [row_start[y], row_start[y + 1])
  std::vector<Run> runs;
  std::vector<std::array<int, 4>> label_bounds;  // inclusive x0, y0, x1, y1 per label
};

// One fill: per-pixel part flags over `bounds`, in layer pixels.
struct PaintFillRegion final {
  static constexpr std::uint8_t kCovered = 1;     // the fill writes this pixel
  static constexpr std::uint8_t kFlood = 2;       // the region before expansion; a click here reuses this result
  static constexpr std::uint8_t kUnderLines = 4;  // covered pixels that lie under walls
  PixelRect bounds;
  std::vector<std::uint8_t> parts;
  // Hover preview outlines; null when not requested or too complex to trace.
  std::shared_ptr<const PixelSelectionContours> outline, closures;
  [[nodiscard]] bool empty() const noexcept { return bounds.empty(); }
  [[nodiscard]] std::uint8_t at(int x, int y) const noexcept {
    return bounds.contains(x, y) ? parts[std::size_t(y - bounds.y) * std::size_t(bounds.width) + std::size_t(x - bounds.x)] : 0;
  }
};

// A hover preview or click result: the walls it was built from and its region.
struct PaintFillPreview final {
  std::shared_ptr<const PaintFillWalls> walls;
  PaintFillRegion region;
};

[[nodiscard]] std::shared_ptr<const PaintFillWalls> paint_fill_walls(const PaintFillSample&, PixelRect domain,
    std::array<std::uint8_t, 4> seed_color, const PaintFillOptions&, std::stop_token = {});
// Empty when the seed is outside the domain or nothing can be filled. Outlines
// for the hover preview are traced only when `outlines` is set.
[[nodiscard]] PaintFillRegion paint_fill_region(const PaintFillWalls&, int seed_x, int seed_y, const PaintFillOptions&,
                                                bool outlines = true, std::stop_token = {});
// Writes `color` (linear premultiplied, opacity included) through the region,
// clipped by `selection` when given. Pixels under lines are painted behind the
// layer's own pixels when `behind_lines` (the layer is one of the sampled sources).
[[nodiscard]] PaintTileMap fill_paint_pixels(const PaintLayerIntent&, const PaintFillRegion&, const PaintPixel& color,
                                             bool behind_lines, const PixelMask* selection,
                                             PaintFillTarget = PaintFillTarget::any, std::stop_token = {});

// Coloring workflow (docs/features/fill.md, FILL-002).
// Lasso fill: one seed per open area of `walls` with at least `fraction` of its
// pixels inside `lasso` (layer pixels), so a loose lasso still picks whole areas.
[[nodiscard]] std::vector<std::pair<int, int>> paint_fill_lasso_seeds(const PaintFillWalls&, const PixelMask& lasso,
                                                                      double fraction = .5);
// Fill Leftovers: unpainted specks of `layer` of at most `max_area` pixels that
// are not walls (`walls` for a transparent seed, without gap closing) take the
// most common color of the painted pixels nearest to them.
[[nodiscard]] PaintTileMap fill_paint_leftovers(const PaintLayerIntent&, const PaintFillWalls& walls, int max_area,
                                                std::stop_token = {});
// Lines mode: recolors the visible pixels 8-connected to (x, y) whose color is
// within `tolerance` of it toward `color` (linear premultiplied, opacity included),
// keeping each pixel's alpha. Selection coverage clips writes, not traversal.
// A click beside a line uses the nearest line pixel within a few pixels.
[[nodiscard]] PaintTileMap recolor_paint_lines(const PaintLayerIntent&, PixelRect domain, int x, int y,
                                               const PaintPixel& color, double tolerance,
                                               const PixelMask* selection = nullptr, std::stop_token = {});

}  // namespace vecto::core
