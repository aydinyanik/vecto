#pragma once
#include "vecto/core/paint_layer.hpp"

#include <span>
#include <stop_token>

namespace vecto::core {
class PaintBackdrop;

// Native layer pixels, independent of view zoom, object placement and density.
struct PixelRect final {
  int x{}, y{}, width{}, height{};
  [[nodiscard]] bool empty() const noexcept { return width <= 0 || height <= 0; }
  [[nodiscard]] bool contains(int px, int py) const noexcept {
    return px >= x && py >= y && px < x + width && py < y + height;
  }
  friend bool operator==(const PixelRect&, const PixelRect&) = default;
};

// `paint` is Quick Select (an edge-aware brush); `object` and `magnetic` are the
// smart Object and Magnetic Lasso modes (application/smart_pixel_selection.hpp).
enum class PixelSelectionShape : std::uint8_t { rectangle, ellipse, lasso, polygon, color, paint, object, magnetic };
enum class PixelSelectionCombine : std::uint8_t { replace, add, subtract, intersect };
// Grow, Shrink and Border are round (Euclidean); Smooth rounds corners by majority.
enum class PixelSelectionRefine : std::uint8_t { feather, grow, shrink, invert, smooth, border };
// How the canvas shows a selection. Every mode but marching ants shows partial
// (feathered) coverage; Overlay tints unselected pixels like Quick Mask.
enum class PixelSelectionDisplay : std::uint8_t { marching_ants, overlay, greyscale, spectrum };
struct PixelSelectionContours final {
  PixelRect bounds;
  std::vector<std::vector<Point>> paths; // Closed, connected rings, including holes.
  std::size_t point_count{};
};

// Immutable, shared by selection history, paint workers and overlays. Only its
// nonzero bounding rectangle is retained; no renderer/framework types enter it.
class PixelMask final {
 public:
  PixelMask() = default;
  PixelMask(PixelRect bounds, std::vector<std::uint8_t> coverage, std::stop_token stop = {});
  [[nodiscard]] bool empty() const noexcept { return !data_; }
  [[nodiscard]] PixelRect bounds() const noexcept;
  [[nodiscard]] std::uint8_t at(std::int64_t x, std::int64_t y) const noexcept;
  [[nodiscard]] float sample(double x, double y, bool nearest = false) const noexcept;
  // The outline, traced on first use and kept: call it on a worker before the
  // mask reaches the UI when the outline will be drawn. Null when empty or when
  // the outline is too complex to trace (over a million edges).
  [[nodiscard]] std::shared_ptr<const PixelSelectionContours> contours() const noexcept;
  // Identity of this mask's shared coverage, for caches keyed on a mask.
  [[nodiscard]] const void* identity() const noexcept { return data_.get(); }
  // Row-major coverage of bounds(), one byte per pixel.
  [[nodiscard]] std::span<const std::uint8_t> coverage() const noexcept;
  // The same mask and outline offset by whole pixels; nothing is rebuilt.
  [[nodiscard]] PixelMask translated(int dx, int dy) const;
  friend bool operator==(const PixelMask& a, const PixelMask& b) noexcept;
 private:
  struct Data;
  std::shared_ptr<const Data> data_;
};

// One document-wide selection, like a canvas selection: `mask` lies on the pixel
// grid of the Paint Layer it was made on (`layer`), and `to_world` maps that grid
// to world space. Every Paint Layer sees the same world region, reprojected onto
// its own grid (exact when the grids match), so switching layers keeps it.
struct PixelSelectionState final {
  Uuid layer;
  PixelMask mask;
  AffineTransform to_world;
  bool active{}; // Deselect retains the mask for Reselect. Never serialized.
  friend bool operator==(const PixelSelectionState&, const PixelSelectionState&) = default;
};

// Selection › Save Selection: a named selection kept in the document, like a
// Photoshop channel. `mask` lies on the grid it was saved from and `to_world`
// maps that grid to world space, so it loads onto any Paint Layer and survives
// the layer it was made on. Not animated: masks are pixel data, not parameters.
struct SavedPixelSelection final {
  Uuid id;
  std::string name;
  PixelMask mask;
  AffineTransform to_world;
  friend bool operator==(const SavedPixelSelection&, const SavedPixelSelection&) = default;
};
inline constexpr std::size_t kMaximumSavedPixelSelections = 256;
inline constexpr std::size_t kMaximumSavedSelectionName = 128;
// Unique v7 ids, unique non-empty names, non-empty masks, invertible mappings.
[[nodiscard]] bool valid_saved_pixel_selections(std::span<const SavedPixelSelection>);

// Operations reject work above 64 million pixels before allocating. Cancellation
// is checked during scans; callers publish complete results atomically.
inline constexpr std::size_t kMaximumSelectionPixels = 64 * 1024 * 1024;
inline constexpr int kMaximumSelectionRefineRadius = 500;  // layer pixels
void check_pixel_selection_work(PixelRect, std::stop_token = {});
[[nodiscard]] PixelRect pixel_rect(Rect);
[[nodiscard]] PixelRect unite_pixel_rects(PixelRect, PixelRect);
[[nodiscard]] PixelRect transformed_pixel_rect(PixelRect, const AffineTransform&);
[[nodiscard]] PixelMask shape_pixel_selection(PixelSelectionShape, std::span<const Point>,
                                               bool antialias, std::stop_token = {});
[[nodiscard]] PixelMask combine_pixel_selection(const PixelMask&, const PixelMask&,
                                                 PixelSelectionCombine, std::stop_token = {});
[[nodiscard]] PixelMask refine_pixel_selection(const PixelMask&, PixelSelectionRefine,
                                                int radius, PixelRect domain, std::stop_token = {});
// Color Select. `sampled` matches the colors under the seeds; the others pick a
// tonal range (OKLab lightness) or skin tones everywhere, and ignore seeds and
// Contiguous.
enum class PixelColorRange : std::uint8_t { sampled, highlights, midtones, shadows, skin };
struct PixelColorMatch final {
  double tolerance{.12};  // perceptual (OKLab) distance, 0..1 = black to white
  double falloff{};       // a soft band past the tolerance that fades to unselected
  bool contiguous{true};
  PixelColorRange range{PixelColorRange::sampled};
  friend bool operator==(const PixelColorMatch&, const PixelColorMatch&) = default;
};
// Each domain pixel's perceptual distance from the nearest sample color (or from
// the Color Range), quantized to 1/254, computed on first read and kept: a live
// retune of Tolerance, Falloff or Contiguous only rereads it. Samples are the
// alpha-weighted colors under `samples`, read when constructed. Not thread-safe.
class PixelColorDistances final {
 public:
  PixelColorDistances(PaintTileMap tiles, PixelRect domain, std::span<const Point> samples, PixelColorRange);
  [[nodiscard]] PixelRect domain() const noexcept { return domain_; }
  [[nodiscard]] PixelColorRange range() const noexcept { return range_; }
  [[nodiscard]] std::size_t sample_count() const noexcept { return colors_.size(); }
  [[nodiscard]] std::uint8_t at(int x, int y);  // 0 = same color .. 254 = farthest
  // Computes every distance not computed yet, split across the work pool.
  void compute_all(std::stop_token = {});
 private:
  [[nodiscard]] std::uint8_t compute(int x, int y);
  [[nodiscard]] std::uint8_t distance_of(const std::array<std::uint8_t, 4>& straight) const;
  static constexpr int kColorCacheBits = 16;
  static constexpr std::size_t kColorCacheSize = std::size_t(1) << kColorCacheBits;
  static constexpr std::uint64_t kNoDistance = 0xFF;
  static constexpr std::uint64_t kNoColor = kNoDistance << 32;
  std::vector<std::uint64_t> color_cache_;  // color | distance << 32, per hashed color
  PaintTileMap tiles_;
  PaintTileKey reader_key_{};  // the last tile read
  const PaintTile* reader_tile_{};
  bool reader_valid_{};
  PixelRect domain_;
  PixelColorRange range_;
  std::vector<std::array<float, 4>> colors_;  // OKLab of alpha-weighted samples, plus alpha
  std::vector<std::uint8_t> cache_;           // 255 = not computed yet
  bool complete_{};                           // every distance is in cache_
};
// Color Select over `distances`: seeds flood contiguous regions (sampled colors
// with Contiguous only); otherwise every matching pixel. Coverage is full within
// the tolerance and fades over the falloff band.
[[nodiscard]] PixelMask color_pixel_selection(PixelColorDistances&, std::span<const Point> seeds,
                                               const PixelColorMatch&, std::stop_token = {});
// Straight sRGB bytes of pixel `index` of `tile`, exactly as PaintTile::encode_rgba8
// gives them. Opaque half-float pixels (most of a photo) read through a table.
[[nodiscard]] std::array<std::uint8_t, 4> paint_tile_rgba8(const PaintTile&, std::size_t index);
// Sample All Layers / Reference Layers: the rendered pixels over `domain` as
// rgba8 tiles on the layer's grid, so every selection mode reads them like the
// layer's own pixels. Tiles render on the calling thread.
[[nodiscard]] PaintTileMap backdrop_paint_tiles(const PaintBackdrop&, PixelRect domain, std::stop_token = {});
[[nodiscard]] PixelMask transform_pixel_mask(const PixelMask&, const AffineTransform&,
                                             bool nearest, std::stop_token = {});
[[nodiscard]] PaintTileMap transform_selected_pixels(const PaintLayerIntent&, const PixelMask&,
    const AffineTransform&, PaintResampling, bool duplicate = false, std::stop_token = {});
[[nodiscard]] PaintTileMap erase_selected_pixels(const PaintLayerIntent&, const PixelMask&,
                                                 std::stop_token = {});
// Quick Mask: a mask as white rgba8 tiles whose alpha is the coverage, and
// tiles back to a mask with coverage = encoded luminance x alpha, so painting
// white selects and black or erasing deselects. The round trip is exact.
[[nodiscard]] PaintTileMap pixel_mask_tiles(const PixelMask&, std::stop_token = {});
[[nodiscard]] PixelMask tiles_pixel_mask(const PaintTileMap&, std::stop_token = {});
// Composites the selected pixels of `source`, transformed, over `base`.
[[nodiscard]] PaintTileMap composite_selected_pixels(const PaintLayerIntent& source, const PixelMask&,
    const AffineTransform&, PaintResampling, PaintTileMap base, std::stop_token = {});
// The selected pixels alone, weighted by coverage: what erase_selected_pixels removes.
[[nodiscard]] PaintTileMap lift_selected_pixels(const PaintLayerIntent&, const PixelMask&,
                                                std::stop_token = {});
// Selected pixels of `source` moved by whole pixels over `base`: exact copies.
[[nodiscard]] PaintTileMap move_selected_pixels(PaintTileMap base, const PaintLayerIntent& source, const PixelMask&,
                                                int dx, int dy, std::stop_token = {});

} // namespace vecto::core
