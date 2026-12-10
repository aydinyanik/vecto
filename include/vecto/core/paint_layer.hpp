#pragma once
#include "vecto/core/document_primitives.hpp"
#include "vecto/core/half_float.hpp"
#include "vecto/core/resampling.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace vecto::core {

// Paint Layer pixels are the authoritative raster source (owner decision,
// 2026-10-01): strokes write tiles; saved tiles are never rebuilt by replay.
inline constexpr int kPaintTileSize = 256;
inline constexpr std::size_t kPaintTilePixels = std::size_t(kPaintTileSize) * kPaintTileSize;
inline constexpr std::size_t kMaximumPaintTiles = 4096;
inline constexpr std::int32_t kPaintTileCoordinateLimit = 1 << 20;  // exclusive, both signs
inline constexpr double kMinimumPaintDensity = 0.25, kMaximumPaintDensity = 8.0;

// rgba8: straight-alpha sRGB-encoded bytes. rgba16f: linear-sRGB premultiplied
// IEEE half floats. Both are read/written as linear premultiplied floats.
enum class PaintPixelFormat : std::uint8_t { rgba8, rgba16f };

struct PaintTileKey final {
  std::int32_t x{}, y{};
  friend auto operator<=>(const PaintTileKey&, const PaintTileKey&) = default;
};

using PaintPixel = std::array<float, 4>;  // linear premultiplied RGBA

// A GPU stroke's current pixels for a tile it published without reading them
// back (PaintTile::Revision::gpu); renderers that can sample them downcast it.
class PaintTileGpuPixels {
 public:
  virtual ~PaintTileGpuPixels() = default;
};

// One immutable-once-published tile. Strokes copy a tile before writing it, so
// documents, undo snapshots and the renderer cache share unchanged tiles.
class PaintTile final {
 public:
  explicit PaintTile(PaintPixelFormat format);
  [[nodiscard]] PaintPixelFormat format() const noexcept { return format_; }
  [[nodiscard]] PaintPixel pixel(std::size_t index) const noexcept;
  void set_pixel(std::size_t index, const PaintPixel& value) noexcept;
  // Straight sRGB bytes for a linear premultiplied pixel. `threshold` in [0, 1)
  // is the quantization offset: .5 rounds, paint_dither(index) dithers.
  [[nodiscard]] static std::array<std::uint8_t, 4> encode_rgba8(const PaintPixel& value, float threshold) noexcept;
  // rgba8 only: writes already-encoded straight sRGB bytes.
  void set_rgba8(std::size_t index, const std::array<std::uint8_t, 4>& value) noexcept {
    std::copy(value.begin(), value.end(), bytes_.begin() + std::ptrdiff_t(index * 4));
  }
  [[nodiscard]] bool transparent(std::size_t index) const noexcept {
    return format_ == PaintPixelFormat::rgba8 ? bytes_[index * 4 + 3] == 0
        : bytes_[index * 8 + 6] == 0 && bytes_[index * 8 + 7] == 0;
  }
  [[nodiscard]] bool empty() const noexcept;
  // Raw little-endian storage: 4 bytes per pixel (rgba8) or 8 (rgba16f).
  [[nodiscard]] const std::vector<std::uint8_t>& bytes() const noexcept { return bytes_; }
  // Writes raw storage from pixel `first` on.
  void set_bytes(std::size_t first, std::span<const std::uint8_t> bytes) noexcept {
    std::copy(bytes.begin(), bytes.end(), bytes_.begin() + std::ptrdiff_t(first * (format_ == PaintPixelFormat::rgba8 ? 4 : 8)));
  }
  [[nodiscard]] static std::optional<PaintTile> from_bytes(PaintPixelFormat format, std::vector<std::uint8_t> bytes);
  // Derived update hint, never persisted or compared: a stroke stamps each tile
  // it publishes with a fresh id, the id of the tile version it replaces and the
  // inclusive pixel rectangle that changed, so renderers can update in place.
  // While a GPU mixing stroke paints, `gpu` holds the tile's current pixels and
  // the bytes are stale (other views show them until the stroke ends).
  struct Revision {
    std::uint64_t id{}, predecessor{};
    std::array<int, 4> changed{};  // x0, y0, x1, y1
    std::shared_ptr<const PaintTileGpuPixels> gpu;
  };
  [[nodiscard]] const Revision& revision() const noexcept { return revision_; }
  void stamp_revision(std::uint64_t predecessor, const std::array<int, 4>& changed,
                      std::shared_ptr<const PaintTileGpuPixels> gpu = {}) noexcept;
  friend bool operator==(const PaintTile& a, const PaintTile& b) noexcept {
    return a.format_ == b.format_ && a.bytes_ == b.bytes_;
  }

 private:
  PaintPixelFormat format_;
  std::vector<std::uint8_t> bytes_;
  Revision revision_;
};

using PaintTileMap = std::map<PaintTileKey, std::shared_ptr<const PaintTile>>;

[[nodiscard]] bool same_paint_tiles(const PaintTileMap& a, const PaintTileMap& b) noexcept;

// Pixel (i, j) covers local [i/d, (i+1)/d) x [j/d, (j+1)/d), d = density, in the
// layer's object-local space; the layer transform maps local to parent space.

// Selected pixels lifted off a layer while a pixel transform is dragged. The
// renderer draws them above the layer's tiles through `matrix` (layer pixel
// space), so moving them costs no recompositing or texture upload. Transient:
// merged into the tiles before the edit commits, never serialized.
struct PaintFloatingPixels final {
  PaintTileMap tiles;
  AffineTransform matrix;
};

// Indexed Color (docs/features/fill.md, FILL-004): a Color layer can store, per
// pixel, the slot of a color entry (1-based; 0 is empty) and its coverage. Each
// entry's color is an ordinary color property (paint.index.<id>.color), so it
// animates and links to Global swatches through the shared swatch links; editing
// a swatch recolors every pixel using the entry without rewriting pixels.
inline constexpr std::size_t kMaximumPaintColorEntries = 4096;
struct PaintColorEntry final {
  Uuid id;
  Color color{0, 0, 0, 255};
  friend bool operator==(const PaintColorEntry&, const PaintColorEntry&) = default;
};
// One immutable-once-published tile of slots and coverage (3 bytes per pixel).
class PaintIndexTile final {
 public:
  PaintIndexTile() : bytes_(kPaintTilePixels * 3, 0) {}
  [[nodiscard]] std::uint16_t slot(std::size_t i) const noexcept {
    return std::uint16_t(bytes_[i * 3] | (std::uint16_t(bytes_[i * 3 + 1]) << 8));
  }
  [[nodiscard]] std::uint8_t coverage(std::size_t i) const noexcept { return bytes_[i * 3 + 2]; }
  void set(std::size_t i, std::uint16_t slot, std::uint8_t coverage) noexcept {
    if (!coverage) slot = 0;
    if (!slot) coverage = 0;
    bytes_[i * 3] = std::uint8_t(slot & 0xff);
    bytes_[i * 3 + 1] = std::uint8_t(slot >> 8);
    bytes_[i * 3 + 2] = coverage;
  }
  [[nodiscard]] bool empty() const noexcept;
  [[nodiscard]] const std::vector<std::uint8_t>& bytes() const noexcept { return bytes_; }
  [[nodiscard]] static std::optional<PaintIndexTile> from_bytes(std::vector<std::uint8_t> bytes);
  friend bool operator==(const PaintIndexTile&, const PaintIndexTile&) = default;

 private:
  std::vector<std::uint8_t> bytes_;
};
using PaintIndexTileMap = std::map<PaintTileKey, std::shared_ptr<const PaintIndexTile>>;
struct PaintIndexedColor final {
  std::vector<PaintColorEntry> entries;  // slot n is entries[n - 1]
  PaintIndexTileMap tiles;
  friend bool operator==(const PaintIndexedColor& a, const PaintIndexedColor& b) noexcept {
    return a.entries == b.entries && a.tiles.size() == b.tiles.size() &&
        std::ranges::equal(a.tiles, b.tiles, [](const auto& l, const auto& r) {
          return l.first == r.first && (l.second == r.second || (l.second && r.second && *l.second == *r.second));
        });
  }
};
[[nodiscard]] inline std::string paint_index_color_property(const Uuid& entry) {
  return "paint.index." + entry.text() + ".color";
}

struct PaintLayerIntent final : VectoObjectIntent {
  PaintLayerIntent() : VectoObjectIntent("Paint Layer") {}
  double density{2.0};  // pixels per local unit; fixed while the layer has pixels
  PaintPixelFormat format{PaintPixelFormat::rgba8};
  // Like resolution and format, not animated.
  PaintResampling resampling{PaintResampling::bilinear};
  PaintTileMap tiles;
  std::shared_ptr<const PaintFloatingPixels> floating;
  // Indexed Color; when present, `tiles` stay empty and pixels live here.
  std::optional<PaintIndexedColor> indexed;
  friend bool operator==(const PaintLayerIntent& a, const PaintLayerIntent& b) noexcept {
    return static_cast<const VectoObjectIntent&>(a) == static_cast<const VectoObjectIntent&>(b) &&
        a.density == b.density && a.format == b.format && a.resampling == b.resampling &&
        same_paint_tiles(a.tiles, b.tiles) && a.floating == b.floating && a.indexed == b.indexed;
  }
};

[[nodiscard]] bool valid_paint_layer(const PaintLayerIntent&) noexcept;
// Bilinear resampling of linear premultiplied tiles from one density to another.
[[nodiscard]] PaintTileMap resample_paint_tiles(const PaintTileMap& tiles, PaintPixelFormat format,
                                                double from_density, double to_density);

// Immutable evaluated raster for rendering; tile pointers are shared with intent.
struct PaintRaster final {
  double density{1};
  PaintPixelFormat format{PaintPixelFormat::rgba8};
  PaintTileMap tiles;
  PaintResampling resampling{PaintResampling::bilinear};
  std::shared_ptr<const PaintFloatingPixels> floating;
};

// Ordered-dither threshold for a tile pixel. 8-bit alpha composited in linear
// light steps visibly near opaque; a fixed per-pixel dither hides the bands.
[[nodiscard]] float paint_dither(std::size_t index) noexcept;
[[nodiscard]] inline float paint_half_to_float(std::uint16_t value) noexcept { return half_to_float(value); }
[[nodiscard]] inline std::uint16_t paint_float_to_half(float value) noexcept { return float_to_half(value); }

}  // namespace vecto::core
