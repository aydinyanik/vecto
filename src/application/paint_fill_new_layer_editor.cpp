#include "rasterize_tiles.hpp"
#include "vecto/core/color.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/drawing_layer_commands.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/evaluation_commands.hpp"
#include "vecto/core/live_paint.hpp"
#include "vecto/core/paint_fill.hpp"
#include "vecto/core/paint_layer_commands.hpp"
#include "vecto/core/rect_geometry.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/geometry/soft_body_mesh.hpp"

#include <algorithm>
#include <cmath>
#include <exception>
#include <memory>
#include <vector>

// Fill with no Paint Layer selected (docs/features/fill.md section 5): a click on a
// vector object makes a Paint Layer in the region under the click that the
// object's own lines enclose, and a click on the
// background makes one that fills the artboard. Clicks inside an existing Live Fill
// group still fill its areas.
namespace vecto::core {
using namespace rasterize_detail;
namespace {
ActionResult failure(std::string message) { return {false, std::move(message)}; }

enum class FillHitKind : std::uint8_t { background, shape, blocked };

struct FillHit final {
  FillHitKind kind{FillHitKind::background};
  const DrawItem* item{};
};

// Whether a raster's frame shows pixels at `world`. A Paint Layer's transparent
// pixels do not block what is below them; images and Indexed Color layers block
// by their whole frame.
bool raster_shows(const Document& document, const DrawItem& item, Point world) {
  const auto* layer = document.raster.find_paint_layer(item.owner);
  const auto local = inverse(item.world_matrix);
  if (!layer || layer->indexed || !local) return true;
  const auto point = transform_point(*local, world);
  const auto x = static_cast<std::int64_t>(std::floor(point.x * layer->density));
  const auto y = static_cast<std::int64_t>(std::floor(point.y * layer->density));
  const PaintTileKey key{static_cast<int>(tile_of(x)), static_cast<int>(tile_of(y))};
  const auto found = layer->tiles.find(key);
  if (found == layer->tiles.end()) return false;
  const auto& tile = *found->second;
  const auto index = std::size_t(y - key.y * kPaintTileSize) * kPaintTileSize + std::size_t(x - key.x * kPaintTileSize);
  return tile.format() == PaintPixelFormat::rgba8 ? tile.bytes()[index * 4 + 3] > 0 : tile.pixel(index)[3] > 0.F;
}

// The topmost object at `world`. A curve counts by the area its outline encloses, also
// when it has no fill of its own or is open, and locked objects are clicked through.
FillHit fill_hit(const Document& document, const EvaluatedScene& scene, Point world) {
  for (const auto* item : hit_order(scene, world)) {
    if (!item->paint_visible || item->particle_batch || !document.object_of(item->owner) ||
        document.effective_lock(item->owner, LockScope::full_branch))
      continue;
    if (!item->image_key.empty() || item->paint_raster || item->composition_input || item->spatial_card) {
      if (hit_test_draw_item(*item, world) && raster_shows(document, *item, world)) return {FillHitKind::blocked, item};
      continue;
    }
    if (!item->path) continue;
    const auto local = inverse(item->world_matrix);
    if (!local) continue;
    const auto point = transform_point(*local, world);
    if (item->local_clip_path && !point_in_path(*item->local_clip_path, point)) continue;
    if (point_in_path(*item->path, point, true) || hit_test_draw_item(*item, world)) return {FillHitKind::shape, item};
  }
  return {};
}

// A generator would consume a layer placed among its children, so the layer goes
// beside the outermost node that is not inside plain Groups.
Uuid insertion_anchor(const Document& document, const Uuid& owner) {
  auto anchor = owner;
  for (auto parent = document.parent_of(owner); parent; parent = document.parent_of(*parent)) {
    const auto* group = document.find_group(*parent);
    if (!group || group->live_paint || group->drawing_sheet) anchor = *parent;
  }
  return anchor;
}

// Line art keeps its lines on top of the fill. An object with its own visible fill
// would hide a layer below it, so the layer goes above.
bool has_visible_fill(const EvaluatedScene& scene, const Uuid& owner) {
  for (const auto& item : scene.items.view()) {
    if (item.owner != owner || !item.paint_visible) continue;
    if (!item.appearance_resolved) {
      if (item.role == DrawRole::fill) return true;
      continue;
    }
    for (const auto& entry : item.appearance_program)
      if (entry.kind == AppearanceEntryKind::fill && entry.opacity > 0 && entry.color.alpha > 0) return true;
    // A generator over Booleans or other sources draws their fills as replayed layers.
    for (const auto& layer : item.appearance_layers)
      if (layer.kind == AppearanceEntryKind::fill && layer.opacity > 0 && layer.color.alpha > 0) return true;
  }
  return false;
}

// The artboard at `world`, and its size and world matrix.
struct BoardAt final {
  Uuid id;
  double width{}, height{};
  AffineTransform to_world;
};

std::optional<BoardAt> board_at(const Document& evaluated, Point world) {
  for (const auto& board : evaluated.artboards()) {
    const auto to_world = affine_from(board.transform);
    const auto to_board = inverse(to_world);
    if (!to_board) continue;
    const auto point = transform_point(*to_board, world);
    if (point.x >= 0 && point.y >= 0 && point.x < board.width && point.y < board.height)
      return BoardAt{board.id, board.width, board.height, to_world};
  }
  return std::nullopt;
}

std::shared_ptr<const PixelSelectionContours> path_outline(const CanonicalPath& path, double tolerance) {
  auto rings = std::make_shared<PixelSelectionContours>();
  const auto close_ring = [&] {
    if (!rings->paths.empty() && rings->paths.back().size() > 1 && rings->paths.back().back() != rings->paths.back().front())
      rings->paths.back().push_back(rings->paths.back().front());
  };
  for (const auto& element : geometry::flatten_soft_body_path(path, tolerance).elements) {
    if (element.verb == PathVerb::move) {
      close_ring();
      rings->paths.push_back({element.points[0]});
    } else if (element.verb == PathVerb::line && !rings->paths.empty()) {
      rings->paths.back().push_back(element.points[0]);
    }
  }
  close_ring();
  return rings;
}
}  // namespace

std::string PaintLayerCommands::selected_paint_refusal() const {
  const auto& document = editor_.session_.document;
  const auto& selected = editor_.session_.selection.ordered;
  for (const auto& id : selected) {
    const auto* group = document.find_group(id);
    if (!document.raster.find_paint_layer(id) && !(group && group->drawing_sheet) && !editor_.drawing_layers.exposed_paint_target(id))
      continue;
    return selected.size() > 1 ? "Select one Paint Layer to fill it" : "The selected Paint Layer or drawing is locked, hidden or empty here";
  }
  return {};
}

std::optional<Uuid> PaintLayerCommands::live_fill_face_under(Point world) const {
  const auto& document = editor_.session_.document;
  std::vector<Uuid> tried;
  for (const auto& item : editor_.evaluation_.evaluator().scene().items.view()) {
    const auto& b = item.transformed_bounds;
    if (!item.path || !item.paint_visible || world.x < b.x || world.y < b.y || world.x > b.x + b.width || world.y > b.y + b.height)
      continue;
    for (auto cursor = document.parent_of(item.owner); cursor; cursor = document.parent_of(*cursor)) {
      const auto* group = document.find_group(*cursor);
      if (!group || !group->live_paint) continue;
      if (std::ranges::find(tried, *cursor) != tried.end()) break;
      tried.push_back(*cursor);
      const auto view = live_paint_view(*cursor);
      const auto to_group = view ? inverse(view->to_world) : std::nullopt;
      if (to_group && live_paint_face_at(*view->faces, transform_point(*to_group, world))) return cursor;
      break;
    }
  }
  return std::nullopt;
}

std::shared_ptr<const LivePaintFaces> PaintLayerCommands::object_faces(const DrawItem& item) const {
  constexpr std::size_t kCachedObjects = 8;
  const auto to_local = inverse(item.world_matrix);
  if (!to_local) return nullptr;
  // Every visible outline the object draws, so wire it strokes but never fills
  // still divides its regions.
  std::vector<LivePaintSource> sources;
  for (const auto& drawn : editor_.evaluation_.evaluator().scene().items.view()) {
    if (drawn.owner != item.owner || !drawn.path || !drawn.paint_visible || drawn.paint_raster || drawn.image_pixels)
      continue;
    LivePaintSource source{drawn.owner, drawn.path, compose(*to_local, drawn.world_matrix)};
    if (std::ranges::find(sources, source) == sources.end()) sources.push_back(std::move(source));
  }
  const auto scale = std::max(std::hypot(item.world_matrix.a, item.world_matrix.b), 1e-6);
  const auto tolerance = 0.25 / scale;
  const auto cached = std::ranges::find_if(object_regions_, [&](const ObjectRegions& entry) {
    return entry.tolerance == tolerance && entry.sources == sources;
  });
  if (cached != object_regions_.end()) {
    std::rotate(object_regions_.begin(), cached, cached + 1);
    return object_regions_.front().faces;
  }
  auto faces = std::make_shared<const LivePaintFaces>(live_paint_faces(sources, 0, tolerance));
  object_regions_.insert(object_regions_.begin(), ObjectRegions{std::move(sources), tolerance, faces});
  if (object_regions_.size() > kCachedObjects) object_regions_.pop_back();
  return faces;
}

PaintLayerCommands::FillRegion PaintLayerCommands::fill_region_at(Point world) const {
  const auto& document = editor_.session_.document;
  const auto& scene = editor_.evaluation_.evaluator().scene();
  const auto hit = fill_hit(document, scene, world);
  if (hit.kind == FillHitKind::blocked) return {hit.item, nullptr, true};
  const auto face_at = [&](const DrawItem& item, const LivePaintFaces& faces) -> std::shared_ptr<const CanonicalPath> {
    const auto to_local = inverse(item.world_matrix);
    const auto face = to_local ? live_paint_face_at(faces, transform_point(*to_local, world)) : std::nullopt;
    return face ? faces.faces[*face].path : nullptr;
  };
  if (hit.kind == FillHitKind::shape) {
    // A shape whose lines enclose a single region keeps its own curves.
    const auto faces = object_faces(*hit.item);
    auto face = faces && faces->faces.size() > 1 ? face_at(*hit.item, *faces) : nullptr;
    return {hit.item, face ? std::move(face) : hit.item->path};
  }
  // Off every shape, a region an object's lines enclose still fills, such as the
  // hole of a ring. The topmost such object wins.
  std::vector<Uuid> tried;
  for (const auto* item : hit_order(scene, world)) {
    const auto& b = item->transformed_bounds;
    if (!item->path || !item->paint_visible || item->particle_batch || !item->image_key.empty() || item->paint_raster ||
        item->composition_input || item->spatial_card || world.x < b.x || world.y < b.y || world.x > b.x + b.width ||
        world.y > b.y + b.height)
      continue;
    if (std::ranges::find(tried, item->owner) != tried.end() || !document.object_of(item->owner) ||
        document.effective_lock(item->owner, LockScope::full_branch))
      continue;
    tried.push_back(item->owner);
    const auto faces = object_faces(*item);
    if (auto face = faces ? face_at(*item, *faces) : nullptr) return {item, std::move(face)};
  }
  return {};
}

ActionResult PaintLayerCommands::commit_filled_layer(PaintLayerIntent layer, const AffineTransform& layer_world, Point pivot,
                                                     const Uuid& board, std::optional<Uuid> parent, std::size_t index) {
  const auto& evaluated = editor_.session.evaluated_document();
  const auto* board_intent = evaluated.find_artboard(board);
  const auto parent_world = parent ? evaluated.world_matrix(*parent) : board_intent ? std::optional{affine_from(board_intent->transform)} : std::nullopt;
  const auto parent_inverse = parent_world ? inverse(*parent_world) : std::nullopt;
  const auto transform = parent_inverse ? decompose(compose(*parent_inverse, layer_world), pivot) : std::nullopt;
  if (!transform) return failure("The new Paint Layer has no valid placement here");
  layer.transform = *transform;
  Document candidate = editor_.session_.document;
  const auto id = candidate.raster.create_paint_layer(HierarchyTarget{board, parent, index}, std::move(layer));
  if (id.text().empty()) return failure("The new Paint Layer was refused: its parent or artboard is locked");
  const auto before = editor_.snapshot();
  editor_.session_.document = std::move(candidate);
  editor_.session_.selection = {{id}, id, id};
  editor_.evaluate();
  editor_.push_history("Fill", before);
  return {true, std::string(editor_.session_.document.name_of(id))};
}

ActionResult PaintLayerCommands::fill_without_layer(Point world, const Color& color, double opacity, double gap, bool clear,
                                                    const Uuid& swatch, const BranchRasterizer& rasterizer) {
  if (!editor_.session_.document_open || editor_.session_.transaction || editor_.session_.text_edit)
    return failure("Filling requires an idle document");
  if (auto refusal = selected_paint_refusal(); !refusal.empty()) return failure(std::move(refusal));
  if (live_paint_target()) return fill_vector_at(world, color, gap, clear, swatch);
  if (const auto group = live_fill_face_under(world)) return paint_live_face(*group, world, color, clear, swatch);
  if (clear) return {true, {}};

  const auto& document = editor_.session_.document;
  const auto& scene = editor_.evaluation_.evaluator().scene();
  FillRegion target;
  try {
    target = fill_region_at(world);
  } catch (const std::exception& error) {
    return failure(error.what());
  }
  if (target.blocked)
    return failure(std::string(document.name_of(target.item->owner)) + " covers this spot; select it to fill it");

  PaintLayerIntent layer;
  if (!target.item) {
    const auto board = board_at(editor_.session.evaluated_document(), world);
    if (!board) return failure("Click inside an artboard or on a shape to fill it");
    const auto density = layer.density;
    const PixelRect rect{0, 0, static_cast<int>(std::ceil(board->width * density)), static_cast<int>(std::ceil(board->height * density))};
    const auto linear = color_in_space(color, ColorSpace::linear_srgb);
    const auto alpha = static_cast<float>(linear.alpha * opacity);
    const PaintPixel pixel{static_cast<float>(linear.red) * alpha, static_cast<float>(linear.green) * alpha,
                           static_cast<float>(linear.blue) * alpha, alpha};
    try {
      check_pixel_selection_work(rect);
      PaintFillRegion region;
      region.bounds = rect;
      region.parts.assign(std::size_t(rect.width) * std::size_t(rect.height), PaintFillRegion::kCovered | PaintFillRegion::kFlood);
      layer.tiles = fill_paint_pixels(layer, region, pixel, false, nullptr);
    } catch (const std::exception& error) {
      return failure(error.what());
    }
    layer.name = "Background Fill";
    // At the bottom of the artboard, so existing artwork stays visible.
    return commit_filled_layer(std::move(layer), board->to_world, {board->width * 0.5, board->height * 0.5}, board->id, std::nullopt, 0);
  }

  if (!rasterizer) return failure("The output renderer is unavailable");
  const auto& source = *target.item;
  const auto owner = source.owner;
  const auto region = target.path;
  const auto& region_bounds = region == source.path ? source.local_bounds : region->bounds;
  const auto bounds = transformed_bounds(region_bounds, source.world_matrix);
  if (!(bounds.width > 0) || !(bounds.height > 0)) return failure("This curve encloses no area to fill");
  const Point anchor{bounds.x, bounds.y};
  const auto grid = fit_grid(bounds, anchor, layer.density);
  if (!grid) return failure(std::string(document.name_of(owner)) + " is too large to fill");
  const auto found_board = std::ranges::find(scene.artboards, source.artboard_owner, &EvaluatedArtboard::id);
  if (found_board == scene.artboards.end()) return failure("The object has no artboard");

  // Only the geometry: the object's own paint, stroke and effects stay on the object.
  DrawItem solid;
  solid.owner = owner;
  solid.path = region;
  solid.color = color;
  solid.color.alpha *= opacity;
  solid.local_bounds = region_bounds;
  solid.artboard_owner = source.artboard_owner;
  const Rect page{anchor.x + double(grid->x0) / grid->density, anchor.y + double(grid->y0) / grid->density,
                  double(grid->x1 - grid->x0) / grid->density, double(grid->y1 - grid->y0) / grid->density};
  const auto solid_scene = local_item_scene(scene, *found_board, std::move(solid), page, bounds, source.world_matrix);
  if (const auto rendered = render_tiles(rasterizer, solid_scene, *grid, anchor, layer.format, layer.tiles); !rendered.ok) return rendered;
  if (layer.tiles.empty()) return failure("This curve encloses no area to fill");
  layer.density = grid->density;
  layer.name = std::string(document.name_of(owner)) + " Fill";

  const auto slot = insertion_anchor(document, owner);
  const auto* board = document.owning_artboard(slot);
  if (!board) return failure("The object has no artboard");
  const auto parent = document.parent_of(slot);
  const auto* siblings = parent ? document.children_of(*parent) : &board->children;
  if (!siblings) return failure("The object has no place in the hierarchy");
  const auto position = std::size_t(std::ranges::find(*siblings, slot) - siblings->begin());
  const auto index = position + (has_visible_fill(scene, owner) ? 1 : 0);
  return commit_filled_layer(std::move(layer), AffineTransform{1, 0, 0, 1, anchor.x, anchor.y},
                             {bounds.width * 0.5, bounds.height * 0.5}, board->id, parent, index);
}

std::optional<PaintLayerCommands::FillLayerPreview> PaintLayerCommands::fill_layer_preview(Point world) const {
  if (!editor_.session_.document_open || editor_.session_.transaction || editor_.session_.text_edit) return std::nullopt;
  if (!selected_paint_refusal().empty() || live_paint_target()) return std::nullopt;
  const auto& document = editor_.session_.document;
  const auto& scene = editor_.evaluation_.evaluator().scene();
  // Inside a Live Fill's line art a click fills its area, which the hover does not trace.
  for (const auto& item : scene.items.view()) {
    const auto& b = item.transformed_bounds;
    if (!item.path || world.x < b.x || world.y < b.y || world.x > b.x + b.width || world.y > b.y + b.height) continue;
    for (auto cursor = document.parent_of(item.owner); cursor; cursor = document.parent_of(*cursor))
      if (const auto* group = document.find_group(*cursor); group && group->live_paint) return std::nullopt;
  }
  try {
    const auto target = fill_region_at(world);
    if (target.blocked) return std::nullopt;
    if (target.item) {
      const auto scale = std::max(std::hypot(target.item->world_matrix.a, target.item->world_matrix.b), 1e-6);
      return FillLayerPreview{path_outline(*target.path, 0.25 / scale), target.item->world_matrix};
    }
  } catch (const std::exception&) {
    return std::nullopt;  // too complex to trace; a click still works
  }
  const auto board = board_at(editor_.session.evaluated_document(), world);
  if (!board) return std::nullopt;
  auto outline = std::make_shared<PixelSelectionContours>();
  outline->paths.push_back({{0, 0}, {board->width, 0}, {board->width, board->height}, {0, board->height}, {0, 0}});
  return FillLayerPreview{std::move(outline), board->to_world};
}

}  // namespace vecto::core
