#include "vecto/core/editor_core.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/evaluation_commands.hpp"
#include "vecto/core/frame_document.hpp"
#include "vecto/core/motion_commands.hpp"
#include "vecto/core/paint_indexed.hpp"
#include "vecto/core/paint_layer_commands.hpp"
#include "vecto/core/rect_geometry.hpp"
#include "vecto/core/session_commands.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <exception>
#include <limits>

namespace vecto::core {
namespace {
ActionResult failure(std::string message) { return {false, "Load Selection: " + std::move(message)}; }

// Pixel (i, j) covers local [i/d, (i+1)/d) x [j/d, (j+1)/d).
AffineTransform pixels_to_world(const AffineTransform& world, double density) {
  return compose(world, {1 / density, 0, 0, 1 / density, 0, 0});
}

int tile_of(int pixel) noexcept { return pixel >= 0 ? pixel / kPaintTileSize : (pixel + 1) / kPaintTileSize - 1; }

PixelRect intersected(PixelRect a, PixelRect b) {
  const int x = std::max(a.x, b.x), y = std::max(a.y, b.y);
  const int right = std::min(a.x + a.width, b.x + b.width), bottom = std::min(a.y + a.height, b.y + b.height);
  return right > x && bottom > y ? PixelRect{x, y, right - x, bottom - y} : PixelRect{};
}

PixelRect expanded(PixelRect r, int n) { return {r.x - n, r.y - n, r.width + 2 * n, r.height + 2 * n}; }

// The bounds of `rect` mapped through `matrix`.
Rect mapped_rect(Rect rect, const AffineTransform& matrix) {
  double x0 = std::numeric_limits<double>::infinity(), y0 = x0, x1 = -x0, y1 = -x0;
  for (const auto [x, y] : std::array<std::array<double, 2>, 4>{{{rect.x, rect.y}, {rect.x + rect.width, rect.y},
           {rect.x, rect.y + rect.height}, {rect.x + rect.width, rect.y + rect.height}}}) {
    const auto p = transform_point(matrix, {x, y});
    x0 = std::min(x0, p.x); y0 = std::min(y0, p.y); x1 = std::max(x1, p.x); y1 = std::max(y1, p.y);
  }
  return {x0, y0, x1 - x0, y1 - y0};
}

template <class F> struct ScopeExit final {
  F done;
  ~ScopeExit() { done(); }
};

// Straight alpha of native tiles, read through a one-tile cache.
class TileAlpha final {
 public:
  explicit TileAlpha(const PaintTileMap& tiles) : tiles_(tiles) {}
  float at(int x, int y) {
    const PaintTileKey key{tile_of(x), tile_of(y)};
    if (!cached_ || key_ != key) {
      const auto found = tiles_.find(key);
      tile_ = found == tiles_.end() ? nullptr : found->second.get();
      key_ = key; cached_ = true;
    }
    if (!tile_) return 0;
    const auto i = std::size_t(y - key.y * kPaintTileSize) * kPaintTileSize + std::size_t(x - key.x * kPaintTileSize);
    return tile_->format() == PaintPixelFormat::rgba8 ? tile_->bytes()[i * 4 + 3] / 255.F : tile_->pixel(i)[3];
  }
 private:
  const PaintTileMap& tiles_;
  const PaintTile* tile_{};
  PaintTileKey key_{};
  bool cached_{};
};

std::uint8_t coverage_byte(float alpha) { return std::uint8_t(std::lround(std::clamp(alpha, 0.F, 1.F) * 255)); }

// A Paint Layer's own alpha on the target grid: an exact copy when the grids
// differ by whole pixels, bilinear otherwise.
PixelMask paint_alpha_mask(const PaintTileMap& tiles, const AffineTransform& target_to_source, PixelRect domain) {
  if (tiles.empty()) return {};
  PixelRect source{};
  for (const auto& [key, tile] : tiles)
    source = unite_pixel_rects(source, {key.x * kPaintTileSize, key.y * kPaintTileSize, kPaintTileSize, kPaintTileSize});
  const auto back = inverse(target_to_source);
  if (!back) return {};
  const auto region = intersected(expanded(transformed_pixel_rect(source, *back), 1), domain);
  if (region.empty()) return {};
  check_pixel_selection_work(region);
  std::vector<std::uint8_t> coverage(std::size_t(region.width) * std::size_t(region.height));
  TileAlpha alpha(tiles);
  const auto& m = target_to_source;
  const double dx = std::round(m.tx), dy = std::round(m.ty);
  const bool aligned = std::abs(m.a - 1) < 1e-9 && std::abs(m.b) < 1e-9 && std::abs(m.c) < 1e-9 &&
      std::abs(m.d - 1) < 1e-9 && std::abs(m.tx - dx) < 1e-6 && std::abs(m.ty - dy) < 1e-6;
  for (int y = 0; y < region.height; ++y)
    for (int x = 0; x < region.width; ++x) {
      float value{};
      if (aligned) value = alpha.at(region.x + x + int(dx), region.y + y + int(dy));
      else {
        const auto p = transform_point(m, {region.x + x + .5, region.y + y + .5});
        const double u = p.x - .5, v = p.y - .5;
        const int i = int(std::floor(u)), j = int(std::floor(v));
        const auto fu = float(u - i), fv = float(v - j);
        value = (alpha.at(i, j) * (1 - fu) + alpha.at(i + 1, j) * fu) * (1 - fv) +
                (alpha.at(i, j + 1) * (1 - fu) + alpha.at(i + 1, j + 1) * fu) * fv;
      }
      coverage[std::size_t(y) * std::size_t(region.width) + std::size_t(x)] = coverage_byte(value);
    }
  return {region, std::move(coverage)};
}
}  // namespace

ActionResult PaintLayerCommands::load_pixel_selection(const Uuid& source, PixelSelectionCombine combine, bool invert,
                                                      const BranchRasterizer& rasterizer) {
  if (!editor_.session_.document_open || editor_.session_.transaction || editor_.session_.text_edit)
    return failure("finish the active edit first");
  const auto target = pixel_selection_target();
  if (!target) return failure("select one unlocked, visible Paint Layer to hold the selection");
  const auto& document = editor_.session_.document;
  const auto* target_layer = document.raster.find_paint_layer(*target);
  const auto target_world = editor_.session.evaluated_document().world_matrix(*target);
  if (!target_layer || !target_world) return failure("the Paint Layer is unavailable");
  const auto target_to_world = pixels_to_world(*target_world, target_layer->density);
  const auto world_to_target = inverse(target_to_world);
  if (!world_to_target) return failure("the Paint Layer's transform is singular");
  const auto domain = pixel_selection_domain(*target);

  PixelMask loaded;
  try {
    if (const auto* layer = document.raster.find_paint_layer(source)) {
      const auto world = editor_.session.evaluated_document().world_matrix(source);
      const auto to_source = world ? inverse(pixels_to_world(*world, layer->density)) : std::nullopt;
      if (!to_source) return failure("the source layer's transform is singular");
      const auto tiles = layer->indexed ? resolve_indexed_paint(*layer->indexed, layer->format) : layer->tiles;
      loaded = paint_alpha_mask(tiles, compose(*to_source, target_to_world), domain);
    } else {
      if (!rasterizer) return failure("the output renderer is unavailable");
      if (!document.object_of(source)) return failure("choose an object's thumbnail");
      editor_.motion.end_motion_audition();
      const auto sampled = sampled_document_at_frame(document, editor_.timeline_.current_frame, document.mutation_revision(), {});
      // Final quality waits for exact video frames and full-quality effects.
      const auto evaluated = editor_.evaluation.evaluate_final_for_export(document.mutation_revision());
      const ScopeExit restore_preview{[&] { editor_.evaluation_.set_quality(EvaluationQuality::preview); editor_.evaluate(); }};
      if (!evaluated.scene || evaluated.scene->quality != EvaluationQuality::final)
        return failure("Final evaluation of the current frame failed");
      EvaluatedScene scene;
      if (const auto isolated = isolate_branch(*sampled, *evaluated.scene, source, scene); !isolated.ok)
        return failure(isolated.message);
      std::optional<Rect> visual;
      for (const auto& item : scene.items) visual = visual ? united(*visual, item.visual_bounds) : item.visual_bounds;
      for (const auto& scope : scene.paint_scopes) visual = united(*visual, scope.visual_bounds);
      const auto region = intersected(expanded(pixel_rect(mapped_rect(*visual, *world_to_target)), 1), domain);
      if (!region.empty()) {
        check_pixel_selection_work(region);
        // A world-aligned render at the layer's resolution; an unrotated layer
        // lands exactly on its own pixel centres.
        const double area = std::abs(target_to_world.a * target_to_world.d - target_to_world.b * target_to_world.c);
        const double scale = 1 / std::sqrt(area);
        const Rect pixels{double(region.x), double(region.y), double(region.width), double(region.height)};
        const auto world = mapped_rect(pixels, target_to_world);
        const Point origin{world.x, world.y};
        const auto width = std::uint32_t(std::ceil(world.width * scale)) + 1;
        const auto height = std::uint32_t(std::ceil(world.height * scale)) + 1;
        if (std::size_t(width) * height > 2 * kMaximumSelectionPixels)
          return failure("the object is too large to load at this layer's resolution");
        std::vector<float> rendered(std::size_t(width) * height);
        const auto ok = rasterizer(scene, origin, scale, width, height, [&](std::uint32_t row, std::span<const PaintPixel> line) {
          if (row >= height) return;
          for (std::size_t x = 0; x < line.size() && x < width; ++x) rendered[std::size_t(row) * width + x] = line[x][3];
        });
        if (!ok.ok) return failure(ok.message);
        const auto at = [&](std::int64_t i, std::int64_t j) {
          return i < 0 || j < 0 || i >= std::int64_t(width) || j >= std::int64_t(height) ? 0.F : rendered[std::size_t(j) * width + std::size_t(i)];
        };
        std::vector<std::uint8_t> coverage(std::size_t(region.width) * std::size_t(region.height));
        for (int y = 0; y < region.height; ++y)
          for (int x = 0; x < region.width; ++x) {
            const auto p = transform_point(target_to_world, {region.x + x + .5, region.y + y + .5});
            const double u = (p.x - origin.x) * scale - .5, v = (p.y - origin.y) * scale - .5;
            const auto i = std::int64_t(std::floor(u)), j = std::int64_t(std::floor(v));
            const auto fu = float(u - double(i)), fv = float(v - double(j));
            const float value = (at(i, j) * (1 - fu) + at(i + 1, j) * fu) * (1 - fv) +
                                (at(i, j + 1) * (1 - fu) + at(i + 1, j + 1) * fu) * fv;
            coverage[std::size_t(y) * std::size_t(region.width) + std::size_t(x)] = coverage_byte(value);
          }
        loaded = {region, std::move(coverage)};
      }
    }
    if (invert) loaded = refine_pixel_selection(loaded, PixelSelectionRefine::invert, 0, domain);
    const auto* active = pixel_selection_for(*target);
    const PixelMask current = active ? *active : PixelMask{};
    loaded = combine_pixel_selection(current, loaded, combine);
  } catch (const std::exception& error) {
    return failure(error.what());
  }
  return set_pixel_selection(*target, std::move(loaded), "Load Selection");
}

}  // namespace vecto::core
