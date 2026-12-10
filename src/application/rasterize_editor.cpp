#include "rasterize_tiles.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/evaluation_commands.hpp"
#include "vecto/core/motion_commands.hpp"
#include "vecto/core/paint_layer_commands.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/frame_document.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/rect_geometry.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <iterator>
#include <limits>
#include <map>
#include <unordered_set>

namespace vecto::core {
using namespace rasterize_detail;
namespace {
ActionResult failure(std::string message) { return {false, "Rasterize: " + std::move(message)}; }

std::unordered_set<Uuid> branch_of(const Document& document, const Uuid& root) {
  std::unordered_set<Uuid> branch;
  std::vector<Uuid> pending{root};
  while (!pending.empty()) {
    const auto id = pending.back(); pending.pop_back();
    if (!branch.insert(id).second) continue;
    if (const auto* children = document.children_of(id)) pending.insert(pending.end(), children->begin(), children->end());
  }
  return branch;
}

// Output of the branch itself. Occurrences of a generator outside the branch
// (an explicit reference to a branch object) belong to that generator.
bool branch_item(const DrawItem& item, const std::unordered_set<Uuid>& branch) {
  if (!item.paint_visible) return false;
  if (std::ranges::any_of(item.clone_occurrences, [&](const auto& occurrence) { return !branch.contains(occurrence.cloner); }))
    return false;
  return branch.contains(item.owner) || !item.clone_occurrences.empty() ||
      (item.knife_piece_owner && branch.contains(*item.knife_piece_owner)) ||
      (item.continuous_blend_owner && branch.contains(*item.continuous_blend_owner));
}

// The branch's items as their own scene: ancestor compositing is dropped (it
// stays live above the new layer) and the root's opacity and blend mode move
// to the layer. Effects, clips and scopes inside the branch are kept and baked.
EvaluatedScene isolated_scene(const EvaluatedScene& frame, std::vector<DrawItem> items,
                              std::span<const std::size_t> selected, const std::unordered_set<Uuid>& branch,
                              const Uuid& root) {
  EvaluatedScene result;
  result.paint_identity = std::make_shared<const std::uint8_t>(0);
  result.cmyk_converter = frame.cmyk_converter;
  result.ink_table = frame.ink_table;
  result.blend_mode_space = frame.blend_mode_space;
  result.compositing_precision = frame.compositing_precision;
  result.object_precision = frame.object_precision;
  result.point_sources = frame.point_sources;
  result.slice_cutter_paths = frame.slice_cutter_paths;
  result.rig_mesh_plans = frame.rig_mesh_plans;
  result.generation = frame.generation;
  result.document_generation = frame.document_generation;
  result.quality = EvaluationQuality::final;
  result.artboard_bounds = frame.artboard_bounds;
  result.artboard_width = frame.artboard_width;
  result.artboard_height = frame.artboard_height;
  result.artboard_transform = frame.artboard_transform;
  result.artboard_color = frame.artboard_color;
  result.artboards = frame.artboards;
  result.perspective_planes = frame.perspective_planes;
  for (auto& item : items) {
    std::erase_if(item.composite_scopes, [&](const auto& scope) { return !branch.contains(scope.object); });
    for (auto& scope : item.composite_scopes)
      if (scope.object == root) { scope.opacity = 1.0; scope.blend_mode = BlendMode::pass_through; }
    item.instance_viewport_display = ClonerViewportDisplay::full;
    item.instance_show_index = false;
  }
  for (const auto& paint : frame.paint_scopes) {
    if (!branch.contains(paint.owner)) continue;
    const auto begin = std::ranges::lower_bound(selected, paint.begin);
    const auto end = std::ranges::lower_bound(selected, paint.end);
    if (begin == end) continue;
    auto scope = paint;
    scope.begin = std::size_t(begin - selected.begin());
    scope.end = std::size_t(end - selected.begin());
    if (scope.owner == root && !scope.filter_layer && !scope.pattern) {
      scope.opacity = 1.0;
      scope.blend_mode = BlendMode::pass_through;
    }
    result.paint_scopes.push_back(std::move(scope));
  }
  result.items = std::move(items);
  result.full_redraw = true;
  return result;
}

// The renderer cuts artwork at its board, so a raster that keeps everything draws on
// a board covering its whole grid. World matrices are untouched: the artwork stays put.
void draw_on_board_covering(EvaluatedScene& scene, EvaluatedArtboard board, Rect page) {
  board.transform = {};
  // The raster keeps the objects themselves, not a seamless board's wrapped copies.
  board.seamless = ArtboardSeamless::off;
  board.transform.position = {page.x, page.y};
  board.width = page.width;
  board.height = page.height;
  board.world_bounds = page;
  board.world_quad = {Point{page.x, page.y}, Point{page.x + page.width, page.y},
                      Point{page.x + page.width, page.y + page.height}, Point{page.x, page.y + page.height}};
  scene.artboard_bounds = page;
  scene.artboard_width = page.width;
  scene.artboard_height = page.height;
  scene.artboard_transform = board.transform;
  scene.artboards = {std::move(board)};
}

}  // namespace

namespace rasterize_detail {
std::optional<PixelGrid> fit_grid(Rect visual, Point anchor, double density) {
  for (;; density *= 0.5) {
    density = std::max(density, kMinimumPaintDensity);
    PixelGrid grid{density,
        std::int64_t(std::floor((visual.x - anchor.x) * density)) - 1,
        std::int64_t(std::floor((visual.y - anchor.y) * density)) - 1,
        std::int64_t(std::ceil((visual.x + visual.width - anchor.x) * density)) + 1,
        std::int64_t(std::ceil((visual.y + visual.height - anchor.y) * density)) + 1};
    const auto width = grid.x1 - grid.x0, height = grid.y1 - grid.y0;
    const auto tiles = (tile_of(grid.x1 - 1) - tile_of(grid.x0) + 1) * (tile_of(grid.y1 - 1) - tile_of(grid.y0) + 1);
    if (width <= 16384 && height <= 16384 && width * height <= 32LL * 1024 * 1024 &&
        tiles <= std::int64_t(kMaximumPaintTiles) && tile_of(grid.x0) > -kPaintTileCoordinateLimit &&
        tile_of(grid.x1) < kPaintTileCoordinateLimit && tile_of(grid.y0) > -kPaintTileCoordinateLimit &&
        tile_of(grid.y1) < kPaintTileCoordinateLimit)
      return grid;
    if (density <= kMinimumPaintDensity) return std::nullopt;
  }
}

ActionResult render_tiles(const BranchRasterizer& rasterizer, const EvaluatedScene& scene, const PixelGrid& grid,
                          Point anchor, PaintPixelFormat format, PaintTileMap& tiles, int repeat,
                          std::array<std::int64_t, 2> offset) {
  const auto width = std::uint32_t(grid.x1 - grid.x0), height = std::uint32_t(grid.y1 - grid.y0);
  std::map<PaintTileKey, std::shared_ptr<PaintTile>> building;
  const auto consume = [&](std::uint32_t row, std::span<const PaintPixel> pixels) {
    for (int dy = 0; dy < repeat; ++dy) {
      const auto y = (grid.y0 + row) * repeat + offset[1] + dy;
      const auto tile_y = tile_of(y);
      const auto offset_y = std::size_t(y - tile_y * kPaintTileSize) * kPaintTileSize;
      PaintTile* tile{};
      std::int64_t current = std::numeric_limits<std::int64_t>::min();
      for (std::size_t column = 0; column < pixels.size() && column < width; ++column) {
        if (!(pixels[column][3] > 0.F)) continue;
        for (int dx = 0; dx < repeat; ++dx) {
          const auto x = (grid.x0 + std::int64_t(column)) * repeat + offset[0] + dx;
          const auto tile_x = tile_of(x);
          if (tile_x != current) {
            current = tile_x;
            auto& slot = building[{std::int32_t(tile_x), std::int32_t(tile_y)}];
            if (!slot) slot = std::make_shared<PaintTile>(format);
            tile = slot.get();
          }
          tile->set_pixel(offset_y + std::size_t(x - tile_x * kPaintTileSize), pixels[column]);
        }
      }
    }
  };
  const Point origin{anchor.x + double(grid.x0) / grid.density, anchor.y + double(grid.y0) / grid.density};
  if (const auto rendered = rasterizer(scene, origin, grid.density, width, height, consume); !rendered.ok) return rendered;
  for (auto& [key, tile] : building)
    if (!tile->empty()) tiles.emplace(key, std::move(tile));
  return {true, {}};
}

EvaluatedScene local_item_scene(const EvaluatedScene& frame, const EvaluatedArtboard& artboard,
                                DrawItem item, Rect page, Rect bounds, AffineTransform local) {
  const auto id = item.owner;
  // An identity world matrix makes the renderer fall back to artboard_transform x
  // transform, so both must be identity too or the pixels shift and get cropped.
  item.world_matrix = local;
  item.transform = {};
  item.artboard_transform = {};
  item.transformed_bounds = item.visual_bounds = bounds;
  item.composite_scopes.clear();
  item.local_clip.reset(); item.local_clip_path.reset();
  item.ignore_parent_clip.reset(); item.ignore_ancestor_clips = false;
  item.appearance_layers = {}; item.appearance_program = {}; item.style_program = {};
  item.appearance_resolved = false;
  item.raster_warp.reset();
  item.paint_visible = true;
  auto scene = isolated_scene(frame, {std::move(item)}, {}, {id}, id);
  draw_on_board_covering(scene, artboard, page);
  return scene;
}

double image_layer_density(const DrawItem& item) {
  const auto bounds = item.local_bounds;
  const auto& pixels = *item.image_pixels;
  return std::clamp(std::max(pixels.width / bounds.width, pixels.height / bounds.height),
                    kMinimumPaintDensity, kMaximumPaintDensity);
}

ActionResult render_image_layer(const BranchRasterizer& rasterizer, const EvaluatedScene& frame,
                                const EvaluatedArtboard& artboard, DrawItem item, Rect area, PaintLayerIntent& layer) {
  const auto bounds = item.local_bounds;
  // The layer keeps the image's local space, so children stay where they are;
  // the pixel grid is the image's own resolution in that space. Layer pixels
  // start at the local origin, so an odd pixel count puts the image's edges
  // half a pixel off them. The image is then rendered on its own pixel grid and
  // each pixel is stored as an exact 2x2 block of a twice as dense layer.
  const auto density = image_layer_density(item);
  const auto aligned = [&](double scale) {
    const double x = bounds.x * scale, y = bounds.y * scale;
    return std::abs(x - std::round(x)) < 1e-6 && std::abs(y - std::round(y)) < 1e-6;
  };
  Point anchor{};
  auto grid = fit_grid(area, anchor, density);
  if (!grid) return {false, layer.name + " is too large to rasterize"};
  int repeat = 1;
  if (!aligned(grid->density) && aligned(2 * grid->density))
    if (const auto doubled = fit_grid(area, {}, 2 * grid->density); doubled && doubled->density == 2 * grid->density) {
      anchor = {bounds.x, bounds.y};
      grid = fit_grid(area, anchor, grid->density);
      repeat = 2;
    }
  const std::array<std::int64_t, 2> offset{std::llround(anchor.x * repeat * grid->density),
                                           std::llround(anchor.y * repeat * grid->density)};
  const Rect page{anchor.x + double(grid->x0) / grid->density, anchor.y + double(grid->y0) / grid->density,
                  double(grid->x1 - grid->x0) / grid->density, double(grid->y1 - grid->y0) / grid->density};
  // Drawn alone in its local space on a board that covers the grid.
  const auto scene = local_item_scene(frame, artboard, std::move(item), page, bounds, {});
  layer.density = repeat * grid->density;
  layer.format = PaintPixelFormat::rgba16f;
  return render_tiles(rasterizer, scene, *grid, anchor, layer.format, layer.tiles, repeat, offset);
}
}  // namespace rasterize_detail

ActionResult PaintLayerCommands::isolate_branch(const Document& sampled, const EvaluatedScene& frame, const Uuid& root,
                                                EvaluatedScene& out) {
  return isolate_branches(sampled, frame, std::span(&root, 1), root, out);
}

ActionResult PaintLayerCommands::isolate_branches(const Document& sampled, const EvaluatedScene& frame,
                                                  std::span<const Uuid> roots, const Uuid& live, EvaluatedScene& out) {
  const auto name = std::string(sampled.name_of(roots.back()));
  std::unordered_set<Uuid> branch;
  for (const auto& root : roots) branch.merge(branch_of(sampled, root));
  // Under plain Groups the published frame is the branch's own output. A
  // deformer or generator above it reprocesses that output, and keeps doing so
  // for the new layer, so capture the branch before its ancestors instead.
  // The roots share one parent, so the first one answers for all.
  bool processed_by_ancestor = false;
  for (auto parent = sampled.parent_of(roots.front()); parent; parent = sampled.parent_of(*parent))
    if (!sampled.find_group(*parent)) processed_by_ancestor = true;
  std::vector<DrawItem> items;
  std::vector<std::size_t> selected;
  if (!processed_by_ancestor)
    for (std::size_t index = 0; index < frame.items.size(); ++index)
      if (branch_item(frame.items[index], branch)) { items.push_back(frame.items[index]); selected.push_back(index); }
  if (items.empty()) {
    // Captured bottom root first, so later roots paint on top.
    for (const auto& root : roots) {
      std::vector<DrawItem> captured;
      if (const auto result = editor_.evaluation_.evaluator().capture_collapse_branch(sampled, root, captured); !result.ok)
        return {false, std::string(sampled.name_of(root)) + " has no visible result"};
      std::erase_if(captured, [](const auto& item) { return !item.paint_visible; });
      std::ranges::move(captured, std::back_inserter(items));
    }
    selected.clear();
  }
  if (items.empty()) return {false, name + " has no visible result"};
  if (std::ranges::any_of(items, [](const auto& item) { return item.stale || item.image_pending; }))
    return {false, name + " is still loading; try again when its media is ready"};
  if (std::ranges::any_of(items, [](const auto& item) { return item.spatial_card != nullptr; }))
    return {false, name + " is 3D Layer content; use it outside its 3D Layer"};
  out = isolated_scene(frame, std::move(items), selected, branch, live);
  return {true, {}};
}

ActionResult PaintLayerCommands::render_roots_layer(const BranchRasterizer& rasterizer, const Document& sampled,
                                                    const EvaluatedScene& frame, std::span<const Uuid> roots,
                                                    bool merge, PaintLayerIntent& layer) {
  const auto& top = roots.back();
  const auto* object = sampled.object_of(top);
  const auto* board = sampled.owning_artboard(top);
  if (!object || !board) return {false, "a selected object is unavailable"};
  const auto name = std::string(sampled.name_of(top));
  EvaluatedScene scene;
  if (const auto isolated = isolate_branches(sampled, frame, roots, merge ? Uuid{} : top, scene); !isolated.ok)
    return isolated;
  const auto board_found = std::ranges::find(scene.artboards, board->id, &EvaluatedArtboard::id);
  if (board_found == scene.artboards.end()) return {false, "activate " + name + "'s artboard first"};

  // Rasters keep their own pixel density; vectors default to the Paint Layer density.
  double raster_density{}, vector_density{};
  bool any_16f{};
  std::optional<Rect> content, visual;
  for (const auto& item : scene.items) {
    const double scale = std::hypot(item.world_matrix.a, item.world_matrix.b);
    if (item.image_pixels && item.local_bounds.width > 0 && scale > 0) {
      raster_density = std::max(raster_density, item.image_pixels->width / (item.local_bounds.width * scale));
      any_16f = true;
    } else if (item.paint_raster && scale > 0) {
      raster_density = std::max(raster_density, item.paint_raster->density / scale);
      any_16f = any_16f || item.paint_raster->format == PaintPixelFormat::rgba16f;
    } else {
      vector_density = PaintLayerIntent{}.density;
    }
    content = content ? united(*content, item.transformed_bounds) : item.transformed_bounds;
    visual = visual ? united(*visual, item.visual_bounds) : item.visual_bounds;
  }
  for (const auto& scope : scene.paint_scopes) visual = united(*visual, scope.visual_bounds);
  if (visual->empty() || !std::isfinite(visual->width) || !std::isfinite(visual->height))
    return {false, name + " has no visible pixels"};
  // Anchoring the grid at the content corner keeps an unrotated image or Paint
  // Layer pixel-aligned, so its pixels copy without resampling.
  const Point anchor{content->x, content->y};
  const auto density = std::clamp(std::max(raster_density, vector_density), kMinimumPaintDensity, kMaximumPaintDensity);
  const auto grid = fit_grid(*visual, anchor, density);
  if (!grid) return {false, name + " is too large to rasterize"};
  // Everything is kept, also past the artboard: the canvas still shows only what is
  // on it, and Edit › Trim removes the rest when wanted.
  draw_on_board_covering(scene, *board_found,
      Rect{anchor.x + double(grid->x0) / grid->density, anchor.y + double(grid->y0) / grid->density,
           double(grid->x1 - grid->x0) / grid->density, double(grid->y1 - grid->y0) / grid->density});

  const auto format = any_16f ? PaintPixelFormat::rgba16f : PaintPixelFormat::rgba8;
  if (const auto rendered = render_tiles(rasterizer, scene, *grid, anchor, format, layer.tiles); !rendered.ok)
    return rendered;
  if (layer.tiles.empty()) return {false, name + " has no visible pixels"};
  layer.name = name;
  // A merge bakes every layer's compositing; a single root keeps its own live.
  if (!merge) {
    layer.visibility = object->visibility;
    layer.opacity = object->opacity;
    layer.blend_mode = object->blend_mode;
    layer.ignore_clip = object->ignore_clip;
  }
  layer.density = grid->density;
  layer.format = format;
  if (const auto* source = sampled.raster.find_paint_layer(top)) layer.resampling = source->resampling;
  // Layer-local units are world units, offset to the grid anchor.
  const auto parent = sampled.parent_of(top);
  const auto parent_world = parent ? sampled.world_matrix(*parent) : std::optional{affine_from(board->transform)};
  const auto parent_inverse = parent_world ? inverse(*parent_world) : std::nullopt;
  const auto transform = parent_inverse ? decompose(compose(*parent_inverse, AffineTransform{1, 0, 0, 1, anchor.x, anchor.y}),
      Point{content->width * 0.5, content->height * 0.5}) : std::nullopt;
  if (!transform) return {false, name + "'s parent transform is singular"};
  layer.transform = *transform;
  return {true, {}};
}

ActionResult PaintLayerCommands::rasterize_selection(const BranchRasterizer& rasterizer, bool keep_source) {
  if (!rasterizer) return failure("the output renderer is unavailable");
  if (!editor_.session_.document_open || editor_.session_.transaction || editor_.session_.text_edit)
    return failure("open a document and finish the active edit first");
  auto roots = editor_.session_.document.hierarchy_roots(editor_.session_.selection.ordered);
  std::erase_if(roots, [&](const auto& id) {
    const auto* image = editor_.session_.document.raster.find_image(id);
    return image && is_editorial_audio(*image);
  });
  if (roots.empty()) return failure("select the objects to rasterize");
  editor_.motion.end_motion_audition();
  const auto frame_number = editor_.timeline_.current_frame;
  const auto sampled = sampled_document_at_frame(editor_.session_.document, frame_number,
                                                 editor_.session_.document.mutation_revision(), {});
  // Final quality waits for exact video frames and full-quality effects.
  const auto evaluated = editor_.evaluation.evaluate_final_for_export(editor_.session_.document.mutation_revision());
  const auto restore_preview = [&] { editor_.evaluation_.set_quality(EvaluationQuality::preview); editor_.evaluate(); };
  if (!evaluated.scene || evaluated.scene->quality != EvaluationQuality::final) {
    restore_preview();
    return failure("Final evaluation of the current frame failed");
  }
  const EvaluatedScene frame = *evaluated.scene;

  struct Raster final { Uuid root; PaintLayerIntent layer; };
  std::vector<Raster> rasters;
  for (const auto& root : roots) {
    PaintLayerIntent layer;
    if (const auto rendered = render_roots_layer(rasterizer, *sampled, frame, std::span(&root, 1), false, layer);
        !rendered.ok) {
      restore_preview();
      return failure(rendered.message);
    }
    rasters.push_back({root, std::move(layer)});
  }

  Document candidate = editor_.session_.document;
  std::vector<Uuid> created;
  for (auto& raster : rasters) {
    const auto* board = candidate.owning_artboard(raster.root);
    const auto parent = candidate.parent_of(raster.root);
    const auto* siblings = parent ? candidate.children_of(*parent) : board ? &board->children : nullptr;
    if (!board || !siblings || std::ranges::find(*siblings, raster.root) == siblings->end()) {
      restore_preview();
      return failure("the hierarchy changed");
    }
    // Later siblings paint on top: a kept source stays below its copy.
    const auto index = std::size_t(std::ranges::find(*siblings, raster.root) - siblings->begin()) + (keep_source ? 1 : 0);
    const auto id = candidate.raster.create_paint_layer(HierarchyTarget{board->id, parent, index}, std::move(raster.layer));
    if (id.empty()) { restore_preview(); return failure("a Paint Layer cannot be added to a locked parent"); }
    created.push_back(id);
  }
  if (!keep_source && !candidate.erase_nodes(roots)) {
    restore_preview();
    return failure("locked objects cannot be replaced; hold Alt to keep the sources");
  }
  if (!candidate.finite()) { restore_preview(); return failure("the result was rejected without mutation"); }
  editor_.evaluation_.set_quality(EvaluationQuality::preview);
  const auto result = editor_.structural_action(keep_source ? "Rasterize Copy" : "Rasterize", [&] {
    editor_.session_.document = std::move(candidate);
    editor_.session_.selection.ordered = created;
    editor_.session_.selection.primary = created.back();
    return true;
  });
  if (!result.ok) { restore_preview(); return result; }
  if (!keep_source) editor_.evaluation_.evaluator().prune_to(editor_.session_.document);
  return result;
}

std::vector<Uuid> PaintLayerCommands::mergeable_paint_layers() const {
  const auto& document = editor_.session_.document;
  auto layers = document.hierarchy_roots(editor_.session_.selection.ordered);
  if (layers.size() < 2) return {};
  const auto parent = document.parent_of(layers.front());
  const auto* board = document.owning_artboard(layers.front());
  const auto* siblings = parent ? document.children_of(*parent) : board ? &board->children : nullptr;
  if (!siblings) return {};
  for (const auto& id : layers)
    if (!document.raster.find_paint_layer(id) || document.parent_of(id) != parent ||
        document.owning_artboard(id) != board || std::ranges::find(*siblings, id) == siblings->end())
      return {};
  // Bottom to top: later siblings paint on top.
  const auto index_of = [&](const Uuid& id) { return std::ranges::find(*siblings, id) - siblings->begin(); };
  std::ranges::sort(layers, {}, index_of);
  return layers;
}

ActionResult PaintLayerCommands::merge_paint_layers(const BranchRasterizer& rasterizer) {
  const auto merge_failure = [](std::string message) {
    return ActionResult{false, "Merge Paint Layers: " + std::move(message)};
  };
  if (!rasterizer) return merge_failure("the output renderer is unavailable");
  if (!editor_.session_.document_open || editor_.session_.transaction || editor_.session_.text_edit)
    return merge_failure("open a document and finish the active edit first");
  const auto layers = mergeable_paint_layers();
  if (layers.empty()) return merge_failure("select two or more Paint Layers under the same parent");
  editor_.motion.end_motion_audition();
  const auto sampled = sampled_document_at_frame(editor_.session_.document, editor_.timeline_.current_frame,
                                                 editor_.session_.document.mutation_revision(), {});
  // Final quality waits for exact video frames and full-quality effects.
  const auto evaluated = editor_.evaluation.evaluate_final_for_export(editor_.session_.document.mutation_revision());
  const auto restore_preview = [&] { editor_.evaluation_.set_quality(EvaluationQuality::preview); editor_.evaluate(); };
  if (!evaluated.scene || evaluated.scene->quality != EvaluationQuality::final) {
    restore_preview();
    return merge_failure("Final evaluation of the current frame failed");
  }
  PaintLayerIntent layer;
  if (const auto rendered = render_roots_layer(rasterizer, *sampled, *evaluated.scene, layers, true, layer);
      !rendered.ok) {
    restore_preview();
    return merge_failure(rendered.message);
  }

  Document candidate = editor_.session_.document;
  const auto* board = candidate.owning_artboard(layers.back());
  const auto parent = candidate.parent_of(layers.back());
  const auto* siblings = parent ? candidate.children_of(*parent) : board ? &board->children : nullptr;
  if (!board || !siblings || std::ranges::find(*siblings, layers.back()) == siblings->end()) {
    restore_preview();
    return merge_failure("the hierarchy changed");
  }
  const auto top = std::ranges::find(*siblings, layers.back());
  // Directly above the top layer, which takes its slot once the sources are removed.
  const auto index = std::size_t(top - siblings->begin()) + 1;
  const auto id = candidate.raster.create_paint_layer(HierarchyTarget{board->id, parent, index}, std::move(layer));
  if (id.empty()) { restore_preview(); return merge_failure("a Paint Layer cannot be added to a locked parent"); }
  if (!candidate.erase_nodes(layers)) { restore_preview(); return merge_failure("locked layers cannot be merged"); }
  if (!candidate.finite()) { restore_preview(); return merge_failure("the result was rejected without mutation"); }
  editor_.evaluation_.set_quality(EvaluationQuality::preview);
  const auto result = editor_.structural_action("Merge Paint Layers", [&] {
    editor_.session_.document = std::move(candidate);
    editor_.session_.selection.ordered = {id};
    editor_.session_.selection.primary = id;
    return true;
  });
  if (!result.ok) { restore_preview(); return result; }
  editor_.evaluation_.evaluator().prune_to(editor_.session_.document);
  return result;
}

ActionResult PaintLayerCommands::capture_own_pixels(const Document& sampled, const Uuid& id, DrawItem& out) {
  const auto* object = sampled.object_of(id);
  const std::string name = object ? object->name : std::string("The object");
  // Only the object's own pixels: its children and Styles stay live on the layer,
  // so they are turned off for the capture rather than baked.
  Document isolated = sampled;
  if (const auto* children = isolated.children_of(id))
    for (const auto& child : std::vector<Uuid>(*children)) (void)isolated.set_node_enabled({child}, false);
  std::vector<DrawItem> captured;
  (void)editor_.evaluation_.evaluator().capture_collapse_branch(isolated, id, captured);
  std::erase_if(captured, [&](const auto& item) {
    return item.owner != id || (!item.image_pixels && !item.paint_raster);
  });
  if (captured.size() != 1) return {false, name + " has no pixels at this frame"};
  auto item = std::move(captured.front());
  if (item.stale || item.image_pending) return {false, name + " is still loading; try again when its media is ready"};
  if (item.spatial_card || item.perspective_source_item)
    return {false, name + " is drawn in 3D or perspective; use it outside its 3D Layer or plane"};
  out = std::move(item);
  return {true, {}};
}

ActionResult PaintLayerCommands::rasterize_images(const BranchRasterizer& rasterizer) {
  const auto image_failure = [](std::string message) { return ActionResult{false, "Rasterize Image: " + std::move(message)}; };
  if (!rasterizer) return image_failure("the output renderer is unavailable");
  if (!editor_.session_.document_open || editor_.session_.transaction || editor_.session_.text_edit)
    return image_failure("open a document and finish the active edit first");
  std::vector<Uuid> images;
  for (const auto& id : editor_.session_.selection.ordered)
    if (const auto* image = editor_.session_.document.raster.find_image(id); image && !is_editorial_audio(*image)) images.push_back(id);
  if (images.empty()) return image_failure("select the images to rasterize");
  editor_.motion.end_motion_audition();
  const auto sampled = sampled_document_at_frame(editor_.session_.document, editor_.timeline_.current_frame,
                                                 editor_.session_.document.mutation_revision(), {});
  // Final quality waits for exact video frames.
  const auto evaluated = editor_.evaluation.evaluate_final_for_export(editor_.session_.document.mutation_revision());
  const auto restore_preview = [&] { editor_.evaluation_.set_quality(EvaluationQuality::preview); editor_.evaluate(); };
  if (!evaluated.scene || evaluated.scene->quality != EvaluationQuality::final) {
    restore_preview();
    return image_failure("Final evaluation of the current frame failed");
  }
  Document candidate = editor_.session_.document;
  for (const auto& id : images) {
    const auto* image = candidate.raster.find_image(id);
    const auto name = image->name;
    if (is_editorial_audio(*image)) { restore_preview(); return image_failure(name + " has no picture"); }
    DrawItem item;
    if (const auto captured = capture_own_pixels(*sampled, id, item); !captured.ok) {
      restore_preview();
      return image_failure(captured.message);
    }
    if (!item.image_pixels) { restore_preview(); return image_failure(name + " has no pixels at this frame"); }
    const auto bounds = item.local_bounds;
    if (!(bounds.width > 0 && bounds.height > 0)) { restore_preview(); return image_failure(name + " has no area"); }
    const auto found = std::ranges::find(evaluated.scene->artboards, item.artboard_owner, &EvaluatedArtboard::id);
    if (found == evaluated.scene->artboards.end()) { restore_preview(); return image_failure("activate " + name + "'s artboard first"); }
    PaintLayerIntent layer;
    static_cast<VectoObjectIntent&>(layer) = *image;  // identity, hierarchy, transform and compositing stay
    if (const auto rendered = render_image_layer(rasterizer, *evaluated.scene, *found, std::move(item), bounds, layer);
        !rendered.ok) {
      restore_preview();
      return image_failure(rendered.message);
    }
    if (layer.tiles.empty()) { restore_preview(); return image_failure(name + " has no visible pixels"); }
    if (!candidate.raster.replace_image_with_paint_layer(id, std::move(layer))) {
      restore_preview();
      return image_failure(name + " must stay an image for an object that uses it");
    }
  }
  editor_.evaluation_.set_quality(EvaluationQuality::preview);
  const auto result = editor_.structural_action("Rasterize Image", [&] {
    editor_.session_.document = std::move(candidate);
    return true;
  });
  if (!result.ok) { restore_preview(); return result; }
  editor_.evaluation_.evaluator().prune_to(editor_.session_.document);
  return result;
}
}  // namespace vecto::core
