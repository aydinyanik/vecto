#pragma once

#include "scene_damage_planner.hpp"
#include "skia_layer_3d_draw.hpp"

#include "include/core/SkRefCnt.h"

#include <cstddef>
#include <cstdint>
#include <list>
#include <memory>
#include <optional>
#include <unordered_map>

class SkCanvas;
class SkImage;
class SkSurface;

namespace vecto::renderer {

struct ArtworkTileView final {
  core::CanvasCamera camera;
  double logical_width{};
  double logical_height{};
  double device_scale{1.0};
  std::uint32_t pixel_width{};
  std::uint32_t pixel_height{};
  int sample_count{};  // of the working surface; tiles match it
};

// Viewport tile cache for a presenter's working surface. Tiles are 512 device
// pixels on a grid anchored at the document origin, keyed by device scale and
// evaluation quality, and hold exactly the pixels a direct draw produces there
// (gutter, boards, decoration, artwork; never overlays). The canvas projection
// snaps its offset to whole device pixels, so panning blits tiles 1:1.
//
// Tiles follow scene changes like SceneDamagePlanner: a scene whose damage is
// known (generation + 1) marks that damage pending on the tiles it touches,
// and they redraw only it; any other scene drops every tile. A frame whose
// scale differs from the previous frame (zooming), or an edit whose tile redraws
// would draw more items than one direct draw, draws directly instead. Timeline
// playback should not use tiles.
class ArtworkTileCache final {
 public:
  static constexpr int kTileSize = 512;

  // Tiles are unbudgeted GPU surfaces, so they never evict Ganesh's own
  // resources; this budget bounds them instead, except tiles on screen.
  explicit ArtworkTileCache(std::size_t byte_budget = std::size_t{128} << 20U);
  ArtworkTileCache(const ArtworkTileCache&) = delete;
  ArtworkTileCache& operator=(const ArtworkTileCache&) = delete;
  ~ArtworkTileCache();

  void clear() noexcept;
  // The GPU dropped the frame that was just drawn (out of memory), so no tile it
  // rendered holds what it is marked to hold. Drops every tile and draws this view
  // scale directly until the scale changes: its tiles may be what did not fit.
  void drop_failed_frame() noexcept;
  // Follow every scene the presenter draws or presents, including frames
  // served from elsewhere, or the next scene drops all tiles.
  void observe(const core::EvaluatedScene& scene,const Layer3DDrawProvider* = nullptr);
  // Composite the working damage from tiles, rendering missing or damaged
  // tiles first. Nullopt: the frame is not eligible; draw directly instead.
  [[nodiscard]] std::optional<SceneDrawMetrics> draw(
      SkCanvas& working, const core::EvaluatedScene& scene, const ArtworkTileView& view,
      const CanvasOverlay* overlay, const SceneDamage& damage,
      TextRasterCache* text_raster_cache, RetainedAppearanceCache* retained_appearance_cache,
      const RetainedScopeIdentities* scopes = nullptr,const Layer3DDrawProvider* = nullptr);

  [[nodiscard]] std::uint64_t renders() const noexcept { return renders_; }
  [[nodiscard]] std::uint64_t reuses() const noexcept { return reuses_; }
  [[nodiscard]] std::size_t bytes() const noexcept { return bytes_; }

 private:
   std::uint64_t layer_identity_{};
   std::vector<Layer3DPresentationStamp> layer_stamps_;
  struct Key final {
    std::uint64_t scale{};         // bits of the device scale of world units
    std::uint64_t device_scale{};  // bits of the display scale
    core::EvaluationQuality quality{};
    std::int64_t x{}, y{};
    bool operator==(const Key&) const = default;
  };
  struct KeyHash final { std::size_t operator()(const Key& key) const noexcept; };
  struct Tile final {
    sk_sp<SkSurface> surface;
    std::size_t bytes{};
    sk_sp<SkImage> image;  // snapshot for blits; dropped before redrawing
    core::Rect world{};    // the tile's area in world units
    std::optional<core::Rect> pending;  // world damage not yet redrawn
    bool rendered{};
    bool provisional{};    // drawn with provisional stages; redraw fully
    std::uint64_t used_frame{};
    std::list<Key>::iterator recency;
  };
  [[nodiscard]] bool eligible(const core::EvaluatedScene& scene);
  void evict(std::uint64_t frame);

  std::unordered_map<Key, Tile, KeyHash> tiles_;
  std::list<Key> recency_;  // most recent first
  std::size_t byte_budget_;
  std::size_t bytes_{};
  std::optional<std::uint64_t> generation_;
  // Its paint identity: scenes served from the playback cache can repeat a generation.
  std::shared_ptr<const std::uint8_t> identity_;
  RetainedOverlayState overlay_;
  std::optional<Key> last_view_;  // scale of the previous frame, x = y = 0
  std::optional<std::uint64_t> failed_scale_;  // Key::scale of a frame the GPU dropped
  std::optional<std::uint64_t> previous_generation_;  // scene of the previous draw()
  std::optional<std::uint64_t> eligible_generation_;
  std::shared_ptr<const std::uint8_t> eligible_identity_;
  bool eligible_{};
  std::uint64_t frame_{};
  std::uint64_t renders_{}, reuses_{};
};

}  // namespace vecto::renderer
