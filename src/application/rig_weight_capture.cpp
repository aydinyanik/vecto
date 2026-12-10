#include "rig_weight_capture.hpp"

#include "../modifiers/rig_auto_weights.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/evaluator.hpp"
#include "vecto/core/half_float.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/paint_layer.hpp"

#include <algorithm>
#include <cmath>
#include <memory>
#include <vector>

namespace vecto::core {
namespace {
bool under(const Document& doc, const Uuid& node, const Uuid& host) {
  for (std::optional<Uuid> at = node; at; at = doc.parent_of(*at))
    if (*at == host) return true;
  return false;
}

AffineTransform scale_translate(double sx, double sy, double tx, double ty) noexcept { return {sx, 0, 0, sy, tx, ty}; }

void add_paint(RigWeightSource& source, const PaintRaster& raster, AffineTransform space_to_local) {
  for (const auto& [key, tile] : raster.tiles) {
    if (!tile || tile->empty()) continue;
    CoverageRaster entry;
    entry.width = entry.height = kPaintTileSize;
    entry.space_to_pixel = compose(scale_translate(raster.density, raster.density, -double(key.x) * kPaintTileSize,
                                                   -double(key.y) * kPaintTileSize),
                                   space_to_local);
    entry.alpha.resize(kPaintTilePixels);
    for (std::size_t i = 0; i < kPaintTilePixels; ++i)
      entry.alpha[i] = std::uint8_t(std::lround(std::clamp(tile->pixel(i)[3], 0.0f, 1.0f) * 255));
    source.rasters.push_back(std::move(entry));
  }
}

bool add_image(RigWeightSource& source, std::shared_ptr<const ImagePixels> pixels, Rect bounds, AffineTransform space_to_local) {
  if (pixels && pixels->preview) pixels = pixels->preview;
  if (pixels && pixels->half_rgba.empty() && pixels->external) pixels = pixels->external->cpu_pixels();
  if (!pixels || pixels->half_rgba.size() != std::size_t(pixels->width) * pixels->height || !(bounds.width > 0) ||
      !(bounds.height > 0)) return false;
  CoverageRaster entry;
  entry.width = pixels->width;
  entry.height = pixels->height;
  entry.space_to_pixel = compose(scale_translate(pixels->width / bounds.width, pixels->height / bounds.height,
                                                 -bounds.x * pixels->width / bounds.width, -bounds.y * pixels->height / bounds.height),
                                 space_to_local);
  entry.alpha.resize(pixels->half_rgba.size());
  for (std::size_t i = 0; i < entry.alpha.size(); ++i)
    entry.alpha[i] = std::uint8_t(std::lround(std::clamp(half_to_float(pixels->half_rgba[i][3]), 0.0f, 1.0f) * 255));
  source.rasters.push_back(std::move(entry));
  return true;
}

// The local outlines of a stroke item whose stroke entries are all dashed, as the renderer
// strokes them; empty when a stroke is solid or cannot be outlined.
std::vector<CanonicalPath> dashed_outlines(const DrawItem& item) {
  std::vector<CanonicalPath> outlines;
  for (const auto& entry : item.appearance_program) {
    if (entry.kind != AppearanceEntryKind::stroke) continue;
    if (entry.dash_pattern.empty()) return {};
    auto outline = expand_canonical_stroke(*item.path, entry.stroke_width, entry.stroke_cap, entry.stroke_join,
                                           entry.miter_limit, entry.dash_pattern, entry.dash_offset);
    if (outline.elements.empty()) return {};
    outlines.push_back(std::move(outline));
  }
  return outlines;
}

// The rest artwork of every part under `host`, in paint order and in the space of
// `binding` (when it exists) or else the host's: evaluated at `frame` with `binding`
// shown at rest.
std::vector<std::pair<Uuid, RigWeightSource>> rest_sources(const Document& document, const RectangleEvaluator& live,
                                                           double frame, const Uuid& host,
                                                           const std::optional<Uuid>& binding, std::string& problem) {
  std::vector<std::pair<Uuid, RigWeightSource>> sources;
  const auto* board = document.owning_artboard(host);
  if (!board) { problem = "The artwork is not on an artboard"; return sources; }
  const Document& rest = document;
  RectangleEvaluator evaluator;
  // The evaluator bypasses the binding, so a keyed Enabled cannot turn it back on.
  if (binding) evaluator.set_rest_bindings({*binding});
  // A fresh evaluator has decoded nothing: images take the app's decoded pixels.
  for (const auto& image : rest.raster.images())
    if (auto pixels = live.image_pixels(image)) evaluator.publish_image(rest, image_content_key(image), std::move(pixels));
  (void)evaluator.evaluate_frame(rest, frame, board->id);
  // The items sit at the frame's sampled transforms; so does the space they convert into.
  const auto* sampled = evaluator.frame_document();
  const auto& placed = sampled ? *sampled : rest;
  const auto space = binding && placed.transform_of(*binding) ? *binding : host;
  const auto host_world = placed.world_matrix(space);
  const auto to_space = host_world ? inverse(*host_world) : std::nullopt;
  if (!to_space) { problem = "The artwork has a singular transform"; return sources; }
  for (const auto& item : evaluator.scene().items.view()) {
    if (!item.paint_visible || item.owner.text().empty() || !under(rest, item.owner, host)) continue;
    const auto local_to_space = compose(*to_space, item.world_matrix);
    const auto space_to_local = inverse(local_to_space);
    if (!space_to_local) continue;
    auto found = std::ranges::find(sources, item.owner, &std::pair<Uuid, RigWeightSource>::first);
    if (found == sources.end()) found = sources.insert(sources.end(), {item.owner, {}});
    auto& source = found->second;
    if (item.paint_raster) { add_paint(source, *item.paint_raster, *space_to_local); continue; }
    if (!item.image_key.empty()) {
      if (add_image(source, item.image_pixels, item.local_bounds, *space_to_local)) continue;
      // Its alpha shapes the binding: never fall back to the whole frame.
      problem = "\"" + std::string(rest.name_of(item.owner)) + "\" is still loading; bind it once it shows";
      return {};
    }
    if (!item.path || item.path->elements.empty()) continue;
    if (item.stroke) {
      // Dashes leave visible gaps: cover each dashed stroke's outline rather than its whole
      // centerline (a solid stroke entry still covers the centerline).
      auto outlines = dashed_outlines(item);
      if (!outlines.empty()) {
        for (auto& outline : outlines)
          source.fills.push_back(transform_canonical_path(std::make_shared<const CanonicalPath>(std::move(outline)),
                                                          local_to_space));
        continue;
      }
    }
    const auto path = transform_canonical_path(item.path, local_to_space);
    if (item.stroke) {
      const double scale = std::sqrt(std::abs(local_to_space.a * local_to_space.d - local_to_space.b * local_to_space.c));
      source.strokes.push_back({path, item.stroke->width * scale / 2});
    } else {
      source.fills.push_back(path);
    }
  }
  if (sources.empty()) problem = "The bound artwork has nothing visible to bind";
  return sources;
}

// A part's coverage as a Paint Field grid at a power-of-two cell about 1/384 of its
// extent (the Puppet mesh lattice), 1 where the artwork covers.
PaintFieldGrid cage_grid(const RigWeightSource& source) {
  PaintFieldGrid grid;
  const auto found = coverage_source_bounds(source);
  if (!found) return grid;
  const double extent = std::max(found->width, found->height);
  if (!(extent > 0) || !std::isfinite(extent)) return grid;
  const auto level = std::clamp(std::int32_t(std::ceil(std::log2(extent / 384))), kPaintFieldMinLevel, kPaintFieldMaxLevel);
  CoverageLattice lattice;
  lattice.cell = paint_field_cell_size(level);
  lattice.i0 = std::int64_t(std::floor(found->x / lattice.cell)) - 2;
  lattice.j0 = std::int64_t(std::floor(found->y / lattice.cell)) - 2;
  lattice.columns = std::int32_t(std::int64_t(std::ceil((found->x + found->width) / lattice.cell)) - lattice.i0 + 3);
  lattice.rows = std::int32_t(std::int64_t(std::ceil((found->y + found->height) / lattice.cell)) - lattice.j0 + 3);
  std::vector<std::uint8_t> covered(lattice.size(), 0);
  cover_source(lattice, covered, source);
  constexpr auto cells = std::int64_t(kPaintFieldTileCells);
  const auto tile_of = [&](std::int64_t node) { return std::int32_t(paint_field_floor_div(node, cells)); };
  for (auto ty = tile_of(lattice.j0); ty <= tile_of(lattice.j0 + lattice.rows - 1); ++ty)
    for (auto tx = tile_of(lattice.i0); tx <= tile_of(lattice.i0 + lattice.columns - 1); ++tx) {
      PaintFieldTile tile{};
      bool any = false, full = true;
      for (int sy = 0; sy < kPaintFieldTileSamples; ++sy)
        for (int sx = 0; sx < kPaintFieldTileSamples; ++sx) {
          const auto i = std::int64_t(tx) * cells + sx - lattice.i0, j = std::int64_t(ty) * cells + sy - lattice.j0;
          const bool in = i >= 0 && j >= 0 && i < lattice.columns && j < lattice.rows &&
                          covered[lattice.index(std::int32_t(i), std::int32_t(j))];
          tile[std::size_t(sy * kPaintFieldTileSamples + sx)] = in ? 65535 : 0;
          any = any || in;
          full = full && in;
        }
      const PaintFieldTileKey key{level, tx, ty};
      if (full) (void)grid.set_uniform(key, 65535);
      else if (any)
        if (auto* samples = grid.write(key)) *samples = tile;
    }
  return grid;
}
}  // namespace

RigCageCapture capture_rig_cage(const Document& document, const RectangleEvaluator& live, double frame,
                                const Uuid& host, const std::optional<Uuid>& binding) {
  RigCageCapture result;
  const auto sources = rest_sources(document, live, frame, host, binding, result.problem);
  if (sources.empty()) return result;
  std::vector<RigCagePart> parts;
  for (const auto& [owner, source] : sources) {
    auto grid = cage_grid(source);
    if (!grid.empty()) parts.push_back({owner, std::move(grid)});
  }
  if (parts.empty()) { result.problem = "The bound artwork has nothing visible to mesh"; return result; }
  result.cage = make_rig_binding_cage(std::move(parts));
  return result;
}

RigWeightCapture capture_rig_weights(const Document& document, const RectangleEvaluator& live, double frame,
                                     const Uuid& host, std::span<const RigBindingBone> bones,
                                     const std::optional<Uuid>& binding) {
  RigWeightCapture result;
  const auto sources = rest_sources(document, live, frame, host, binding, result.problem);
  if (sources.empty()) return result;
  std::vector<RigWeightBone> segments;
  for (const auto& bone : bones)
    segments.push_back({bone.origin, {bone.origin.x + std::cos(bone.angle) * bone.length, bone.origin.y + std::sin(bone.angle) * bone.length}});
  std::vector<RigPartWeights> parts;
  for (const auto& [owner, source] : sources) {
    auto weights = compute_rig_auto_weights(source, segments);
    if (!weights.problem.empty()) {
      result.problem = std::string(document.name_of(owner)) + ": " + weights.problem;
      return result;
    }
    parts.push_back({owner, std::move(weights.bones), {}, std::move(weights.coverage)});
  }
  result.weights = make_rig_binding_weights(std::move(parts));
  return result;
}
}  // namespace vecto::core
