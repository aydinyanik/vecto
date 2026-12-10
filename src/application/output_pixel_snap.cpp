#include "output_pixel_snap.hpp"

#include "vecto/core/output_pixel_grid.hpp"

#include <algorithm>
#include <cmath>
#include <optional>
#include <unordered_map>

namespace vecto::application {
namespace {

constexpr double kAxisTolerance = 1.0e-9;

// Rotation by a multiple of 90 degrees, flips and scale keep edges on pixel rows
// and columns; any other rotation or skew does not.
bool axis_aligned(const core::AffineTransform& m) noexcept {
  const bool straight = std::abs(m.b) <= kAxisTolerance && std::abs(m.c) <= kAxisTolerance;
  const bool quarter = std::abs(m.a) <= kAxisTolerance && std::abs(m.d) <= kAxisTolerance;
  return straight || quarter;
}

double alignment_outset(core::StrokeAlignment alignment, double width) noexcept {
  switch (alignment) {
    case core::StrokeAlignment::inside: return 0.0;
    case core::StrokeAlignment::center: return width * 0.5;
    case core::StrokeAlignment::outside: return width;
  }
  return 0.0;
}

// The part of a stroke outside the geometry: half for centred, all for outside.
double stroke_outset(const core::DrawItem& item) noexcept {
  double local = 0.0;
  // Resolved appearance entries, and the layered form some generators publish.
  for (const auto& entry : item.appearance_program) {
    if (entry.kind != core::AppearanceEntryKind::stroke || entry.opacity <= 0.0) continue;
    local = std::max(local, alignment_outset(entry.stroke_alignment, entry.stroke_width));
  }
  for (const auto& layer : item.appearance_layers) {
    if (layer.kind != core::AppearanceEntryKind::stroke) continue;
    local = std::max(local, alignment_outset(layer.stroke_alignment, layer.stroke_width));
  }
  if (item.stroke) local = std::max(local, item.stroke->width * 0.5);
  const auto& m = item.world_matrix;
  const double world_scale = std::sqrt(std::abs(m.a * m.d - m.b * m.c));
  return std::isfinite(world_scale) ? local * world_scale : 0.0;
}

// Groups: the direct child of the artboard that contains `node`. Objects: the node.
core::Uuid snap_unit(const core::Document& document, const core::Uuid& artboard,
                     const core::Uuid& node, core::PixelSnap mode) {
  if (mode != core::PixelSnap::groups) return node;
  // Top-level objects have no parent node (or the artboard itself as parent).
  auto current = node;
  for (auto parent = document.parent_of(current); parent && *parent != artboard; parent = document.parent_of(current))
    current = *parent;
  return current;
}

struct UnitState final {
  std::optional<core::Rect> bounds;
  bool blocked{};
};

}  // namespace

void attach_output_pixel_grid(core::EvaluatedScene& scene, const core::Document& frame,
                              const OutputSnapshot& snapshot) {
  const auto& preset = snapshot.preset;
  if (!core::raster_pixel_output(preset.format)) return;
  if (preset.pixel_snap == core::PixelSnap::off && preset.antialiasing && snapshot.size.upscale <= 1) return;

  auto grid = std::make_shared<core::OutputPixelGrid>();
  grid->antialiasing = preset.antialiasing;
  grid->upscale = std::max<std::uint32_t>(snapshot.size.upscale, 1);

  const auto* board = frame.find_artboard(snapshot.artboard);
  // Output cameras project the whole board; nothing lands on the grid predictably.
  if (preset.pixel_snap != core::PixelSnap::off && board && !board->output_camera) {
    const double render_scale = snapshot.size.scale / grid->upscale;
    const auto& bleed = board->settings.bleed;
    std::unordered_map<core::Uuid, core::Uuid> key_units;
    std::unordered_map<core::Uuid, UnitState> units;

    for (const auto& item : scene.items) {
      if (item.artboard_owner != snapshot.artboard || !item.paint_visible) continue;
      const auto key = core::pixel_snap_key(item);
      auto found = key_units.find(key);
      if (found == key_units.end()) {
        found = key_units.emplace(key, snap_unit(frame, snapshot.artboard, key, preset.pixel_snap)).first;
      }
      auto& unit = units[found->second];
      // 3D cards and perspective-plane artwork are projected, not placed on the grid.
      if (item.spatial_card || item.perspective_source_to_world) unit.blocked = true;
      if (unit.blocked || item.transformed_bounds.empty()) continue;
      const double outset = stroke_outset(item);
      const core::Rect bounds{item.transformed_bounds.x - outset, item.transformed_bounds.y - outset,
                              item.transformed_bounds.width + 2.0 * outset,
                              item.transformed_bounds.height + 2.0 * outset};
      unit.bounds = unit.bounds ? core::united(*unit.bounds, bounds) : bounds;
    }

    std::unordered_map<core::Uuid, core::Point> unit_offsets;
    for (const auto& [root, unit] : units) {
      if (unit.blocked || !unit.bounds) continue;
      const auto matrix = frame.world_matrix(root);
      if (matrix && !axis_aligned(*matrix)) continue;
      // Output pixel of the unit's top-left: the board origin sits at the bleed corner.
      const double x = (unit.bounds->x + bleed.left) * render_scale;
      const double y = (unit.bounds->y + bleed.top) * render_scale;
      const core::Point shift{(std::floor(x + 0.5) - x) / render_scale,
                              (std::floor(y + 0.5) - y) / render_scale};
      if (shift.x != 0.0 || shift.y != 0.0) unit_offsets.emplace(root, shift);
    }
    for (const auto& [key, root] : key_units) {
      if (const auto found = unit_offsets.find(root); found != unit_offsets.end())
        grid->offsets.emplace(key, found->second);
    }
  }
  scene.pixel_grid = std::move(grid);
}

}  // namespace vecto::application
