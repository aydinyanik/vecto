// Edit › Trim: clears the pixels of images and Paint Layers past their artboard or
// bleed edge at the current frame. See docs/features/painting-and-animation.md.
#include "rasterize_tiles.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/evaluation_commands.hpp"
#include "vecto/core/frame_document.hpp"
#include "vecto/core/group_intent.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/motion_commands.hpp"
#include "vecto/core/paint_layer_commands.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <unordered_set>

namespace vecto::core {
using namespace rasterize_detail;
namespace {

// The rectangle in the artboard's own space that a trim keeps.
Rect kept_rect(const ArtboardIntent& board, TrimBounds bounds) {
  if (bounds == TrimBounds::artboard) return {0.0, 0.0, board.width, board.height};
  const auto& bleed = board.settings.bleed;
  return {-bleed.left, -bleed.top, board.width + bleed.left + bleed.right, board.height + bleed.top + bleed.bottom};
}

bool contains(const Rect& rect, Point point) {
  return point.x >= rect.x && point.x <= rect.x + rect.width && point.y >= rect.y && point.y <= rect.y + rect.height;
}

std::array<Point, 4> corners(const Rect& rect) {
  return {Point{rect.x, rect.y}, Point{rect.x + rect.width, rect.y},
          Point{rect.x + rect.width, rect.y + rect.height}, Point{rect.x, rect.y + rect.height}};
}

// The smallest rectangle holding `rect` after `transform`.
Rect mapped_bounds(const Rect& rect, const AffineTransform& transform) {
  const auto points = corners(rect);
  const auto first = transform_point(transform, points[0]);
  double left = first.x, right = first.x, top = first.y, bottom = first.y;
  for (const auto& point : points) {
    const auto mapped = transform_point(transform, point);
    left = std::min(left, mapped.x);
    right = std::max(right, mapped.x);
    top = std::min(top, mapped.y);
    bottom = std::max(bottom, mapped.y);
  }
  return {left, top, right - left, bottom - top};
}

// Bilinear display reads a pixel's neighbors, so the pixels one step past the edge
// stay: everything inside the kept rectangle looks exactly as it did before the trim.
Rect with_pixel_margin(const Rect& kept, const AffineTransform& to_board, double density) {
  const double x = (std::abs(to_board.a) + std::abs(to_board.c)) / density;
  const double y = (std::abs(to_board.b) + std::abs(to_board.d)) / density;
  return {kept.x - x, kept.y - y, kept.width + 2.0 * x, kept.height + 2.0 * y};
}

// Clears every stored pixel whose center lies outside `keep` (artboard space), for
// either tile kind. Untouched tiles stay shared with history. True when any pixel changed.
template <class Tile, class Rebuild>
bool clear_outside(std::map<PaintTileKey, std::shared_ptr<const Tile>>& tiles, double density,
                   const AffineTransform& to_board, const Rect& keep, std::size_t pixel_bytes, const Rebuild& rebuild) {
  bool changed = false;
  for (auto entry = tiles.begin(); entry != tiles.end();) {
    const double left = double(entry->first.x) * kPaintTileSize;
    const double top = double(entry->first.y) * kPaintTileSize;
    const auto center = [&](int column, int row) {
      return transform_point(to_board, Point{(left + column + 0.5) / density, (top + row + 0.5) / density});
    };
    const Rect centers{(left + 0.5) / density, (top + 0.5) / density,
                       (kPaintTileSize - 1.0) / density, (kPaintTileSize - 1.0) / density};
    const auto reach = mapped_bounds(centers, to_board);
    if (reach.x > keep.x + keep.width || reach.x + reach.width < keep.x ||
        reach.y > keep.y + keep.height || reach.y + reach.height < keep.y) {
      entry = tiles.erase(entry);
      changed = true;
      continue;
    }
    if (std::ranges::all_of(corners(reach), [&](const Point& point) { return contains(keep, point); })) {
      ++entry;
      continue;
    }
    auto bytes = entry->second->bytes();
    bool tile_changed = false;
    for (int row = 0; row < kPaintTileSize; ++row)
      for (int column = 0; column < kPaintTileSize; ++column) {
        if (contains(keep, center(column, row))) continue;
        const auto first = bytes.begin() + std::ptrdiff_t((std::size_t(row) * kPaintTileSize + std::size_t(column)) * pixel_bytes);
        const auto last = first + std::ptrdiff_t(pixel_bytes);
        if (std::all_of(first, last, [](std::uint8_t value) { return value == 0; })) continue;
        std::fill(first, last, std::uint8_t{});
        tile_changed = true;
      }
    if (!tile_changed) {
      ++entry;
      continue;
    }
    changed = true;
    auto replacement = rebuild(std::move(bytes));
    if (!replacement || replacement->empty()) {
      entry = tiles.erase(entry);
      continue;
    }
    entry->second = std::make_shared<const Tile>(std::move(*replacement));
    ++entry;
  }
  return changed;
}

// Whether an ancestor or child reshapes or replaces the object's pixels, so that where
// they land is not the object's transform alone. Trimming by that transform would cut
// pixels that do show.
bool pixels_land_elsewhere(const Document& document, const Uuid& id) {
  for (auto parent = document.parent_of(id); parent; parent = document.parent_of(*parent)) {
    const auto kind = document.node_kind(*parent);
    if (kind == NodeKind::image || kind == NodeKind::paint_layer) continue;
    const auto* group = document.find_group(*parent);
    if (!group || group->pattern || group->perspective || group->drawing_sheet || group->live_paint ||
        group->particles_3d)
      return true;
  }
  if (const auto* children = document.children_of(id))
    for (const auto& child : *children)
      if (document.node_kind(child) == NodeKind::bend) return true;
  return document.rig_mapping(id) != nullptr;
}

// The counts come first: the status bar elides a long message at its end.
std::string trim_summary(const TrimReport& report, std::string_view edge) {
  std::string message;
  const auto trimmed = report.trimmed.size();
  if (trimmed != 0)
    message = "Trimmed " + std::to_string(trimmed) + " to the " + std::string(edge) + ".";
  else if (report.skipped.empty())
    message = "Nothing to trim: everything ends inside the " + std::string(edge) + ".";
  else
    message = "Nothing was trimmed.";
  if (report.skipped.empty()) return message;
  message += " Skipped " + std::to_string(report.skipped.size()) + ":";
  std::size_t named = 0;
  for (const auto& skip : report.skipped) {
    if (skip.code == "hidden" || named == 3) continue;  // Hidden objects are expected; only counted.
    message += std::string(named == 0 ? " " : "; ") + skip.name + " " + skip.reason;
    ++named;
  }
  if (named < report.skipped.size())
    message += std::string(named == 0 ? " " : "; ") + std::to_string(report.skipped.size() - named) + (named == 0 ? " hidden." : " more.");
  else
    message += ".";
  return message;
}

}  // namespace

bool trim_applies(const Document& document, const Uuid& id) noexcept {
  if (const auto* image = document.raster.find_image(id)) return !image->video && !image->gltf;
  return document.raster.find_paint_layer(id) != nullptr;
}

std::vector<Uuid> trim_targets(const Document& document) {
  std::vector<Uuid> targets;
  for (const auto& image : document.raster.images())
    if (trim_applies(document, image.id)) targets.push_back(image.id);
  for (const auto& layer : document.raster.paint_layers()) targets.push_back(layer.id);
  return targets;
}

TrimReport PaintLayerCommands::trim_to_bounds(const BranchRasterizer& rasterizer, const std::vector<Uuid>& targets,
                                              TrimBounds trim_bounds) {
  TrimReport report;
  const auto fail = [&](std::string message) {
    report.result = {false, "Trim: " + std::move(message)};
    return report;
  };
  if (!rasterizer) return fail("the output renderer is unavailable");
  if (!editor_.session_.document_open || editor_.session_.transaction || editor_.session_.text_edit)
    return fail("open a document and finish the active edit first");
  std::vector<Uuid> objects;
  for (const auto& id : targets)
    if (trim_applies(editor_.session_.document, id)) objects.push_back(id);
  if (objects.empty()) return fail("select images or Paint Layers. Video and image sequences are not trimmed");

  editor_.motion.end_motion_audition();
  const auto sampled = sampled_document_at_frame(editor_.session_.document, editor_.timeline_.current_frame,
                                                 editor_.session_.document.mutation_revision(), {});
  // Final quality waits for exact pixels; same path as Rasterize Image.
  const auto evaluated = editor_.evaluation.evaluate_final_for_export(editor_.session_.document.mutation_revision());
  const auto restore_preview = [&] {
    editor_.evaluation_.set_quality(EvaluationQuality::preview);
    editor_.evaluate();
  };
  if (!evaluated.scene || evaluated.scene->quality != EvaluationQuality::final) {
    restore_preview();
    return fail("Final evaluation of the current frame failed");
  }
  std::unordered_set<Uuid> warped;
  for (const auto& item : evaluated.scene->items)
    if (item.raster_warp) warped.insert(item.owner);

  const std::string edge = trim_bounds == TrimBounds::bleed ? "bleed" : "artboard";
  Document candidate = editor_.session_.document;
  for (const auto& id : objects) {
    const std::string name(editor_.session_.document.name_of(id));
    const auto skip = [&](const char* code, std::string reason) {
      report.skipped.push_back({id, name, code, std::move(reason)});
    };
    // Any lock the Object Manager shows on the object itself, or a full lock on an ancestor.
    const auto locks = candidate.locks_of(id);
    if ((locks && locks->edit_locked()) || candidate.effective_lock(id, LockScope::full_branch)) { skip("locked", "is locked"); continue; }
    if (!sampled->effective_visibility(id)) { skip("hidden", "is hidden"); continue; }
    if (pixels_land_elsewhere(*sampled, id) || warped.contains(id)) { skip("deformed", "is driven by a parent, deformer or rig"); continue; }
    const auto* board = sampled->owning_artboard(id);
    const auto world = sampled->world_matrix(id);
    const auto from_board = board ? inverse(affine_from(board->transform)) : std::nullopt;
    if (!world || !from_board) { skip("no_artboard", "has no usable artboard"); continue; }
    const auto to_board = compose(*from_board, *world);
    const auto to_local = inverse(to_board);
    if (!to_local) { skip("no_area", "has no area"); continue; }
    const auto kept = kept_rect(*board, trim_bounds);
    const auto outside = "is outside its " + edge;

    const auto* existing = candidate.raster.find_paint_layer(id);
    if (existing && existing->floating) { skip("floating", "has floating pixels; place them first"); continue; }
    DrawItem item;
    if (const auto captured = capture_own_pixels(*sampled, id, item); !captured.ok) {
      skip("no_pixels", captured.message.starts_with(name) ? captured.message.substr(name.size() + 1) : captured.message);
      continue;
    }

    if (existing) {
      auto layer = *existing;
      const auto keep = with_pixel_margin(kept, to_board, layer.density);
      const auto rebuild = [&](std::vector<std::uint8_t> bytes) { return PaintTile::from_bytes(layer.format, std::move(bytes)); };
      bool changed = clear_outside(layer.tiles, layer.density, to_board, keep, layer.format == PaintPixelFormat::rgba8 ? 4 : 8, rebuild);
      if (layer.indexed) {
        const auto rebuild_index = [](std::vector<std::uint8_t> bytes) { return PaintIndexTile::from_bytes(std::move(bytes)); };
        changed = clear_outside(layer.indexed->tiles, layer.density, to_board, keep, 3, rebuild_index) || changed;
      }
      if (!changed) { ++report.inside; continue; }
      if (layer.tiles.empty() && (!layer.indexed || layer.indexed->tiles.empty())) { skip("outside", outside); continue; }
      if (!candidate.raster.replace_paint_layer(id, std::move(layer))) { skip("rejected", "could not be changed"); continue; }
      report.trimmed.push_back(id);
      continue;
    }

    if (!item.image_pixels) { skip("no_pixels", "has no pixels at this frame"); continue; }
    const auto bounds = item.local_bounds;
    if (!(bounds.width > 0 && bounds.height > 0)) { skip("no_area", "has no area"); continue; }
    if (std::ranges::all_of(corners(bounds), [&](const Point& corner) { return contains(kept, transform_point(to_board, corner)); })) {
      ++report.inside;  // Stays linked: there is nothing to remove.
      continue;
    }
    // Only what stays is rendered, so an image far larger than its artboard keeps its
    // resolution and costs no more than the part that shows.
    const auto visible = mapped_bounds(kept, *to_local);
    const double left = std::max(visible.x, bounds.x), top = std::max(visible.y, bounds.y);
    const double right = std::min(visible.x + visible.width, bounds.x + bounds.width);
    const double bottom = std::min(visible.y + visible.height, bounds.y + bounds.height);
    if (right <= left || bottom <= top) { skip("outside", outside); continue; }

    EvaluatedArtboard render_board;
    if (const auto found = std::ranges::find(evaluated.scene->artboards, board->id, &EvaluatedArtboard::id);
        found != evaluated.scene->artboards.end()) {
      render_board = *found;
    } else {
      // The Final scene holds the active artboard; the render replaces this board's geometry.
      render_board.id = board->id;
      render_board.name = board->name;
      render_board.color = board->background;
    }
    const auto* image = candidate.raster.find_image(id);
    PaintLayerIntent layer;
    static_cast<VectoObjectIntent&>(layer) = *image;  // identity, hierarchy, transform and compositing stay
    const auto wanted = image_layer_density(item);
    if (const auto rendered = render_image_layer(rasterizer, *evaluated.scene, render_board, std::move(item),
                                                 {left, top, right - left, bottom - top}, layer);
        !rendered.ok) {
      skip("render_failed", rendered.message.starts_with(name) ? rendered.message.substr(name.size() + 1) : rendered.message);
      continue;
    }
    if (layer.density < wanted * (1.0 - 1e-9)) { skip("too_large", "is too large to trim at full resolution"); continue; }
    const auto rebuild = [&](std::vector<std::uint8_t> bytes) { return PaintTile::from_bytes(layer.format, std::move(bytes)); };
    (void)clear_outside(layer.tiles, layer.density, to_board, with_pixel_margin(kept, to_board, layer.density),
                        layer.format == PaintPixelFormat::rgba8 ? 4 : 8, rebuild);
    if (layer.tiles.empty()) { skip("outside", outside); continue; }
    if (!candidate.raster.replace_image_with_paint_layer(id, std::move(layer))) {
      skip("in_use", "must stay an image for an object that uses it");
      continue;
    }
    report.trimmed.push_back(id);
  }

  const auto summary = trim_summary(report, edge);
  if (report.trimmed.empty()) {
    restore_preview();
    report.result = {true, summary};
    return report;
  }
  editor_.evaluation_.set_quality(EvaluationQuality::preview);
  const auto committed = editor_.structural_action(trim_bounds == TrimBounds::bleed ? "Trim to Bleed" : "Trim to Artboard", [&] {
    editor_.session_.document = std::move(candidate);
    return true;
  });
  if (!committed.ok) {
    restore_preview();
    report.trimmed.clear();
    report.result = committed;
    return report;
  }
  editor_.evaluation_.evaluator().prune_to(editor_.session_.document);
  report.result = {true, summary};
  return report;
}

}  // namespace vecto::core
