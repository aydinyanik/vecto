#pragma once
#include "vecto/core/document_value_types.hpp"

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <vector>

namespace vecto::core {

// Disposable warp of a raster item (linked image or Paint Layer cel) by a
// deformer. Each patch covers one rest rectangle: a paint tile, or the whole
// image. Vertices carry the deformed position in the item's evaluated local
// space and the rest position in its source local space (the texture frame).
// Shared patch edges use identical vertices, so the warp has no cracks.
struct RasterWarpPatch final {
  std::int32_t tile_x{}, tile_y{};  // paint tile key; zero for an image
  Rect rest{};                      // rest rectangle the patch covers
  Rect target_bounds{};             // deformed bounds, for culling
  std::vector<Point> positions, rest_positions;
  std::vector<std::uint16_t> indices;
  friend bool operator==(const RasterWarpPatch&, const RasterWarpPatch&) = default;
};

struct RasterWarpMesh final {
  std::vector<RasterWarpPatch> patches;
  Rect rest_domain{};    // source local rectangle (an image's frame)
  Rect target_bounds{};  // union of the patches' deformed bounds
  bool folded{};
  friend bool operator==(const RasterWarpMesh&, const RasterWarpMesh&) = default;
};

[[nodiscard]] inline bool same_raster_warp(const std::shared_ptr<const RasterWarpMesh>& a,
                                           const std::shared_ptr<const RasterWarpMesh>& b) noexcept {
  return a == b || (a && b && *a == *b);
}

struct RasterWarpOptions final {
  double tolerance{0.25};       // allowed deviation in deformed local units
  double minimum_cell{4};       // smallest cell edge in rest local units
  std::size_t maximum_vertices{262144};
  bool parallel{};  // cells build on the shared pool; the map must be thread-safe
  // Rest rectangles where precision matters little (nearly transparent pixels): there
  // the tolerance is 16 times looser. Must be thread-safe like the map.
  std::function<bool(Rect)> loose;
};

// One rest rectangle to cover; `tile_x/y` are copied to its patch.
struct RasterWarpCell final {
  Rect rest{};
  std::int32_t tile_x{}, tile_y{};
};

// Adaptive quadtree warp over `cells` (all the same size, laid out on one grid,
// as paint tiles are). A cell subdivides while the map bends it beyond the
// tolerance; coarser neighbours stitch to finer edges with centre fans. Returns
// null when the map fails for a sampled point.
[[nodiscard]] std::shared_ptr<RasterWarpMesh> make_raster_warp_mesh(
    std::span<const RasterWarpCell> cells, const std::function<std::optional<Point>(Point)>& map,
    const RasterWarpOptions& options = {});

// Maps an existing warp's deformed positions through a further deformer,
// keeping its rest positions; null when the map fails.
[[nodiscard]] std::shared_ptr<const RasterWarpMesh> transport_raster_warp_mesh(
    const RasterWarpMesh& input, const std::function<std::optional<Point>(Point)>& map);
}  // namespace vecto::core
