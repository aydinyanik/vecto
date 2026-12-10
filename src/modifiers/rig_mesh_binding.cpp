#include "rig_mesh_binding.hpp"

#include "vecto/core/document_algorithms.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <limits>
#include <mutex>
#include <numbers>
#include <optional>
#include <vector>

namespace vecto::core {
namespace {
// The captured coverage is meshed on a lattice about this many cells across, as the
// Puppet meshes live artwork (puppet_mesh.cpp).
constexpr double kCageCells = 384;
constexpr std::size_t kCoverageWorkspaceBytes = 64 * 1024 * 1024;
// Bone samples sit about this many mesh spacings apart along each Bone.
constexpr double kSampleSpacings = 1.5;
constexpr int kMaximumBoneSegments = 12;

std::uint64_t mix(std::uint64_t value, std::uint64_t part) noexcept {
  value ^= part + 0x9E3779B97F4A7C15ULL + (value << 6) + (value >> 2);
  return value;
}
std::uint64_t mix(std::uint64_t value, double part) noexcept { return mix(value, std::bit_cast<std::uint64_t>(part)); }

// Process-wide: Rig Bindings are prepared by the evaluator and by the rig tools
// (Attach, painting through the pose, path bake) alike.
struct SharedCache final {
  std::mutex mutex;
  PuppetCache cache;
  // Every Mesh binding of the document shares it, one mesh and system per part (Per
  // Object): room for several characters, so playing them back never refactors.
  SharedCache() {
    cache.coverages.limit = 64;
    cache.meshes.limit = cache.systems.limit = cache.reaches.limit = 128;
  }
};
SharedCache& shared_cache() {
  static SharedCache cache;
  return cache;
}

// Covered sample bounds and the finest level of `grids`.
struct GridExtent final {
  Rect bounds{};
  std::int32_t finest{kPaintFieldMaxLevel};
  bool any{};
};
GridExtent extent_of(std::span<const PaintFieldGrid* const> grids) {
  GridExtent result;
  const auto add = [&](double x0, double y0, double x1, double y1) {
    if (!result.any) { result.bounds = {x0, y0, x1 - x0, y1 - y0}; result.any = true; return; }
    const double right = std::max(result.bounds.x + result.bounds.width, x1);
    const double bottom = std::max(result.bounds.y + result.bounds.height, y1);
    result.bounds.x = std::min(result.bounds.x, x0);
    result.bounds.y = std::min(result.bounds.y, y0);
    result.bounds.width = right - result.bounds.x;
    result.bounds.height = bottom - result.bounds.y;
  };
  for (const auto* grid : grids)
    for (const auto& [key, node] : grid->sorted()) {
      const double cell = paint_field_cell_size(key.level);
      const double ox = double(key.x) * kPaintFieldTileCells * cell, oy = double(key.y) * kPaintFieldTileCells * cell;
      bool covered = false;
      if (!node->samples) {
        if (node->uniform >= 32768) add(ox, oy, ox + kPaintFieldTileCells * cell, oy + kPaintFieldTileCells * cell), covered = true;
      } else {
        for (int sy = 0; sy < kPaintFieldTileSamples; ++sy)
          for (int sx = 0; sx < kPaintFieldTileSamples; ++sx)
            if (node->at(sx, sy) >= 0.5) {
              add(ox + sx * cell, oy + sy * cell, ox + sx * cell, oy + sy * cell);
              covered = true;
            }
      }
      if (covered) result.finest = std::min(result.finest, key.level);
    }
  return result;
}

// The covered union of `grids` on a lattice fine enough for the mesh (never finer than
// the finest captured grid) with room for the Expansion, as puppet_coverage builds it.
std::optional<PuppetCoverage> cage_coverage(std::span<const PaintFieldGrid* const> grids, double expansion,
                                          std::string& problem) {
  const auto found = extent_of(grids);
  const double extent = std::max(found.bounds.width, found.bounds.height);
  if (!found.any || !std::isfinite(extent)) return std::nullopt;
  const auto wanted = extent > 0 ? std::int32_t(std::ceil(std::log2(extent / kCageCells))) : found.finest;
  const auto level = std::clamp(std::max(wanted, found.finest), kPaintFieldMinLevel, kPaintFieldMaxLevel);
  PuppetCoverage result;
  auto& lattice = result.lattice;
  lattice.cell = paint_field_cell_size(level);
  const double margin = expansion + 3 * lattice.cell + 0.02 * extent;
  const auto& b = found.bounds;
  const double i0 = std::floor((b.x - margin) / lattice.cell);
  const double j0 = std::floor((b.y - margin) / lattice.cell);
  const double i1 = std::ceil((b.x + b.width + margin) / lattice.cell);
  const double j1 = std::ceil((b.y + b.height + margin) / lattice.cell);
  const double columns = i1 - i0 + 1;
  const double rows = j1 - j0 + 1;
  // Coverage, two distance fields and the region coexist during meshing. Include
  // the line-transform scratch buffers, with room for their vector growth.
  const double workspace = columns * rows * (sizeof(std::uint8_t) + 3 * sizeof(double)) +
      (2 * std::max(columns, rows) + 1) * (3 * sizeof(double) + sizeof(std::int32_t));
  if (!std::isfinite(workspace) || columns < 1 || rows < 1 ||
      columns > std::numeric_limits<std::int32_t>::max() ||
      rows > std::numeric_limits<std::int32_t>::max() ||
      i0 < static_cast<double>(std::numeric_limits<std::int64_t>::min()) ||
      j0 < static_cast<double>(std::numeric_limits<std::int64_t>::min()) ||
      i1 >= static_cast<double>(std::numeric_limits<std::int64_t>::max()) ||
      j1 >= static_cast<double>(std::numeric_limits<std::int64_t>::max()) ||
      workspace > static_cast<double>(kCoverageWorkspaceBytes)) {
    problem = "Rig Mesh coverage exceeds the 64 MiB workspace limit; reduce Expansion";
    return std::nullopt;
  }
  lattice.i0 = static_cast<std::int64_t>(i0);
  lattice.j0 = static_cast<std::int64_t>(j0);
  lattice.columns = static_cast<std::int32_t>(columns);
  lattice.rows = static_cast<std::int32_t>(rows);
  result.covered.assign(lattice.size(), 0);
  for (std::int32_t j = 0; j < lattice.rows; ++j)
    for (std::int32_t i = 0; i < lattice.columns; ++i) {
      const Point at = lattice.at(i, j);
      for (const auto* grid : grids)
        if (sample_paint_field_grid(*grid, at) >= 0.5) {
          result.covered[lattice.index(i, j)] = 1;
          break;
        }
    }
  fingerprint_puppet_coverage(result);
  return result;
}

double segment_distance(Point p, Point a, Point b) noexcept {
  const double dx = b.x - a.x, dy = b.y - a.y, length2 = dx * dx + dy * dy;
  const double t = length2 > 0 ? std::clamp(((p.x - a.x) * dx + (p.y - a.y) * dy) / length2, 0.0, 1.0) : 0.0;
  return std::hypot(p.x - (a.x + t * dx), p.y - (a.y + t * dy));
}

Point tip_of(const RigBindingBone& bone) noexcept {
  return {bone.origin.x + std::cos(bone.angle) * bone.length, bone.origin.y + std::sin(bone.angle) * bone.length};
}

}  // namespace

std::vector<PuppetPinRecipe> rig_mesh_pins(std::span<const PuppetMesh* const> meshes,
                                          std::span<const RigBindingBone> rest, bool combined) {
  std::vector<PuppetPinRecipe> recipe;
  if (meshes.empty()) return recipe;
  // Each Bone holds the mesh at samples along its rest segment: Position pins at its
  // joints (where neighbouring Bones meet) and Position + Bend pins between them. Per
  // Object, a Bone belongs to the mesh holding most of its samples, so an arm Bone
  // crossing the body moves only the arm.
  double spacing = std::numeric_limits<double>::infinity();
  for (const auto* mesh : meshes) spacing = std::min(spacing, mesh->spacing);
  std::vector<std::vector<bool>> held(meshes.size());
  for (std::size_t p = 0; p < meshes.size(); ++p) held[p].assign(meshes[p]->components, false);
  const auto hold = [&](std::size_t p, Point at, PuppetPinType type, std::size_t bone) {
    const auto where = puppet_pin_location(*meshes[p], at);
    if (!where) return;
    held[p][meshes[p]->vertex_component[meshes[p]->triangles[where->triangle][0]]] = true;
    recipe.push_back({std::uint32_t(p), std::uint32_t(bone), type, at, *where});
  };
  for (std::size_t b = 0; b < rest.size(); ++b) {
    const Point a = rest[b].origin, tip = tip_of(rest[b]);
    const int segments = static_cast<int>(std::clamp(
        std::ceil(rest[b].length / (kSampleSpacings * spacing)),
        1.0, static_cast<double>(kMaximumBoneSegments)));
    std::vector<Point> samples;
    for (int k = 0; k <= segments; ++k) {
      const double t = double(k) / segments;
      samples.push_back({a.x + (tip.x - a.x) * t, a.y + (tip.y - a.y) * t});
    }
    std::size_t owner = meshes.size() - 1;
    if (!combined) {
      std::size_t best = 0;
      for (std::size_t p = 0; p < meshes.size(); ++p) {
        std::size_t count = 0;
        for (const auto& q : samples) count += puppet_pin_location(*meshes[p], q).has_value();
        if (count > 0 && count >= best) best = count, owner = p;  // ties: the topmost
      }
    }
    for (std::size_t k = 0; k < samples.size(); ++k) {
      const bool joint = k == 0 || k + 1 == samples.size();
      hold(owner, samples[k], joint ? PuppetPinType::position : PuppetPinType::advanced, b);
    }
  }
  // Islands no Bone reaches follow their nearest Bone rigidly, from their middle.
  for (std::size_t p = 0; p < meshes.size(); ++p) {
    const auto& mesh = *meshes[p];
    for (std::uint32_t c = 0; c < mesh.components; ++c) {
      if (held[p][c]) continue;
      Point middle{};
      std::size_t count = 0;
      for (std::size_t v = 0; v < mesh.rest.size(); ++v)
        if (mesh.vertex_component[v] == c) middle.x += mesh.rest[v].x, middle.y += mesh.rest[v].y, ++count;
      if (count == 0) continue;
      middle = {middle.x / double(count), middle.y / double(count)};
      std::optional<Point> anchor;
      double nearest = std::numeric_limits<double>::infinity();
      for (std::size_t v = 0; v < mesh.rest.size(); ++v)
        if (mesh.vertex_component[v] == c)
          if (const double d = std::hypot(mesh.rest[v].x - middle.x, mesh.rest[v].y - middle.y); d < nearest)
            nearest = d, anchor = mesh.rest[v];
      std::size_t bone = 0;
      nearest = std::numeric_limits<double>::infinity();
      for (std::size_t b = 0; b < rest.size(); ++b)
        if (const double d = segment_distance(*anchor, rest[b].origin, tip_of(rest[b])); d < nearest) nearest = d, bone = b;
      hold(p, *anchor, PuppetPinType::advanced, bone);
    }
  }
  return recipe;
}

std::shared_ptr<const PuppetPlan> prepare_rig_mesh(const RigBindingIntent& binding,
                                                   std::span<const AffineTransform> bone_maps,
                                                   std::span<const double> bone_depths,
                                                   const std::function<double(Point)>& stiffness,
                                                   std::string& problem) {
  if (!binding.cage) { problem = "The Mesh binding has no captured artwork; Rebind the artwork"; return {}; }
  const auto& cage = *binding.cage;
  const std::span<const RigBindingBone> rest = binding.route;
  if (cage.parts.empty()) { problem = "The Mesh binding has no captured artwork; Rebind the artwork"; return {}; }
  if (rest.size() != bone_maps.size() || rest.size() != bone_depths.size() || rest.empty()) {
    problem = "Rig Binding Bones changed; Rebind the artwork"; return {};
  }
  auto& shared = shared_cache();
  const std::scoped_lock lock(shared.mutex);
  auto& cache = shared.cache;
  const PuppetMeshOptions options{binding.triangles, binding.expansion};
  const bool combined = binding.mesh_mode == PuppetMeshMode::combined;

  // Meshes: one over all parts (Combined) or one per captured part, in paint order.
  std::vector<PuppetPart> parts;
  std::string meshing;
  const auto add_part = [&](Uuid owner, std::span<const PaintFieldGrid* const> grids, std::uint64_t key) {
    key = mix(mix(key, options.expansion), std::uint64_t(0xCA6E));
    auto coverage = cache.coverages.find(key);
    std::string failed;
    if (!coverage) {
      auto made = cage_coverage(grids, options.expansion, failed);
      if (!made) {
        if (failed.empty()) return true;
        meshing = std::move(failed);
        return false;
      }
      coverage = std::make_shared<const PuppetCoverage>(std::move(*made));
      cache.coverages.put(key, coverage);
    }
    if (auto mesh = cached_puppet_mesh(*coverage, options, cache, failed))
      parts.push_back({owner, std::move(mesh), {}, {}, {}, {}, 0, {}, {}});
    else if (meshing.empty())
      meshing = std::move(failed);
    return true;
  };
  if (combined) {
    std::vector<const PaintFieldGrid*> grids;
    for (const auto& part : cage.parts) grids.push_back(&part.coverage);
    if (!add_part({}, grids, mix(cage.fingerprint, std::uint64_t(1)))) {
      problem = meshing;
      return {};
    }
  } else {
    for (std::size_t index = 0; index < cage.parts.size(); ++index) {
      const PaintFieldGrid* grid = &cage.parts[index].coverage;
      if (!add_part(cage.parts[index].part, std::span(&grid, 1),
                    mix(mix(cage.fingerprint, std::uint64_t(2)), std::uint64_t(index)))) {
        problem = meshing;
        return {};
      }
    }
  }
  if (parts.empty()) {
    problem = meshing.empty() ? "The Mesh binding has no visible artwork to mesh" : meshing;
    return {};
  }

  PuppetIntent intent;
  intent.triangles = binding.triangles;
  intent.expansion = binding.expansion;
  intent.refinement = binding.refinement;
  intent.engine = binding.engine;
  intent.mesh_mode = binding.mesh_mode;
  std::vector<const PuppetMesh*> meshes;
  for (const auto& part : parts) meshes.push_back(part.mesh.get());
  std::vector<std::size_t> placement;
  for (const auto& recipe : rig_mesh_pins(meshes, rest, combined)) {
    const auto posed = pin_from(recipe.rest, bone_maps[recipe.bone], recipe.type, bone_depths[recipe.bone]);
    PuppetPin pin;
    pin.type = posed.type;
    pin.rest = posed.rest;
    pin.in_front = posed.in_front;
    pin.position = posed.position;
    pin.rotation = posed.rotation;
    pin.scale = posed.scale;
    intent.pins.push_back(pin);
    placement.push_back(recipe.part);
  }
  return pose_puppet_parts(std::move(parts), intent, cache, stiffness, nullptr, placement, std::move(meshing));
}

}  // namespace vecto::core
