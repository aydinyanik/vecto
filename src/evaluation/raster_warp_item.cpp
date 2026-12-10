#include "raster_warp_item.hpp"

#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/paint_layer.hpp"
#include "vecto/core/puppet_order.hpp"  // GAME-012
#include "vecto/core/rect_geometry.hpp"
#include "../geometry/point_math.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <vector>

namespace vecto::core {
namespace {
// Image roots stay near one paint tile, so patches keep 16-bit indices.
constexpr double kImageRoot = 256;

// The warp redrawn lowest depth first. An image's patches all sample one texture, so
// its triangles draw in one exact order, chunked only by 16-bit indices. A paint cel's
// patch samples its own tile: its triangles go into fine depth layers, each layer
// drawing every tile's share sorted, and the renderer draws patches in this order.
std::shared_ptr<const RasterWarpMesh> stacked_by_depth(const std::shared_ptr<const RasterWarpMesh>& warp,
                                                       AffineTransform source_to_deformer,
                                                       const std::function<double(Point)>& depth, bool one_texture) {
  // GAME-012: the order math is runtime/solver's (puppet_order.hpp), shared with the game runtime.
  std::vector<PuppetStackTriangle> triangles;
  PuppetStackRange range;
  std::vector<float> at;  // per vertex of the current patch: one lookup each
  for (std::size_t p = 0; p < warp->patches.size(); ++p) {
    const auto& patch = warp->patches[p];
    at.resize(patch.rest_positions.size());
    for (std::size_t v = 0; v < at.size(); ++v) at[v] = float(depth(transform_point(source_to_deformer, patch.rest_positions[v])));
    for (std::size_t t = 0; t < patch.indices.size() / 3; ++t)
      triangles.push_back(puppet_stack_triangle(at[patch.indices[3 * t]], at[patch.indices[3 * t + 1]],
                                                at[patch.indices[3 * t + 2]], std::uint32_t(p), std::uint32_t(t), range));
  }
  if (!puppet_stack_varies(range)) return warp;
  std::vector<PuppetStackTriangle> scratch;
  puppet_stack_sort(triangles, range, one_texture, scratch);
  auto result = std::make_shared<RasterWarpMesh>();
  result->rest_domain = warp->rest_domain;
  result->target_bounds = warp->target_bounds;
  result->folded = warp->folded;
  // Per source vertex: the output patch that last took it and its index there.
  std::vector<std::vector<std::pair<std::uint32_t, std::uint16_t>>> taken(warp->patches.size());
  for (std::size_t p = 0; p < taken.size(); ++p) taken[p].assign(warp->patches[p].positions.size(), {0, 0});
  RasterWarpPatch* out = nullptr;
  bool empty = true;
  double last_layer = -1;
  std::uint32_t last_patch = 0;
  const auto close = [&] {
    if (out) {
      empty = true;
      for (const auto& point : out->positions) geometry::point_math::include_point(out->target_bounds, empty, point);
    }
  };
  for (const auto& triangle : triangles) {
    const auto& source = warp->patches[triangle.patch];
    const double layer = one_texture ? 0 : puppet_stack_layer(triangle.depth, range);
    if (!out || out->positions.size() + 3 > 65535 ||
        (!one_texture && (layer != last_layer || triangle.patch != last_patch))) {
      close();
      out = &result->patches.emplace_back();
      out->tile_x = source.tile_x, out->tile_y = source.tile_y;
      out->rest = one_texture ? warp->rest_domain : source.rest;
      last_layer = layer, last_patch = triangle.patch;
    }
    const auto stamp = std::uint32_t(result->patches.size());
    for (std::size_t k = 0; k < 3; ++k) {
      const auto v = source.indices[3 * triangle.index + k];
      auto& [owner, index] = taken[triangle.patch][v];
      if (owner != stamp) {
        owner = stamp, index = std::uint16_t(out->positions.size());
        out->positions.push_back(source.positions[v]);
        out->rest_positions.push_back(source.rest_positions[v]);
      }
      out->indices.push_back(index);
    }
  }
  close();
  return result;
}
}  // namespace

bool warp_raster_item(DrawItem& item, Rect rest_bounds, AffineTransform source_to_deformer,
                      const std::function<std::optional<Point>(Point)>& map, EvaluationQuality quality,
                      AffineTransform deformer_to_view, bool parallel, const std::function<double(Point)>& depth,
                      const std::function<bool(Rect)>& loose) {
  const bool image = !item.image_key.empty() && !item.perspective_source_item;
  if (!item.paint_raster && !image) return true;
  const std::function<std::optional<Point>(Point)> deform = [&](Point p) { return map(transform_point(source_to_deformer, p)); };
  std::shared_ptr<const RasterWarpMesh> warp;
  if (item.raster_warp) {
    warp = transport_raster_warp_mesh(*item.raster_warp, deform);
  } else {
    // Allowed deviation, in view pixels, converted to deformer units.
    const double pixels = quality == EvaluationQuality::final ? 0.1
        : quality == EvaluationQuality::interactive ? 1.0 : 0.25;
    RasterWarpOptions options;
    options.parallel = parallel;
    if (loose) options.loose = [&](Rect r) { return loose(transformed_bounds(r, source_to_deformer)); };
    options.tolerance = pixels / std::max(1e-12, geometry::point_math::maximum_scale(deformer_to_view));
    std::vector<RasterWarpCell> cells;
    if (item.paint_raster) {
      const auto& raster = *item.paint_raster;
      const double size = kPaintTileSize / raster.density;
      options.minimum_cell = 4 / raster.density;
      cells.reserve(raster.tiles.size());
      for (const auto& [key, tile] : raster.tiles)
        cells.push_back({{key.x * size, key.y * size, size, size}, key.x, key.y});
    } else {
      // One transparent texel around the image filters its warped edge.
      const double texel = item.image_pixels && item.image_pixels->width > 0
          ? rest_bounds.width / double(item.image_pixels->width) : 1;
      const Rect domain = padded(rest_bounds, texel);
      const double longest = std::max(domain.width, domain.height);
      const double root = longest / std::ceil(longest / kImageRoot);
      options.minimum_cell = std::max(texel * 2, root / 128);
      for (double y = domain.y; y < domain.y + domain.height - 1e-9; y += root)
        for (double x = domain.x; x < domain.x + domain.width - 1e-9; x += root) cells.push_back({{x, y, root, root}});
    }
    if (cells.empty()) return true;
    auto made = make_raster_warp_mesh(cells, deform, options);
    if (made && image) made->rest_domain = rest_bounds;  // the texture frame
    warp = std::move(made);
  }
  if (!warp) return false;
  if (depth) warp = stacked_by_depth(warp, source_to_deformer, depth, image);
  item.local_bounds = united(item.local_bounds, warp->target_bounds);
  item.raster_warp = std::move(warp);
  return true;
}
}  // namespace vecto::core
