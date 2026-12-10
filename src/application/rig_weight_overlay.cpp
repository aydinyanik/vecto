#include "vecto/core/rig_weight_overlay.hpp"

#include "../modifiers/rig_binding_map.hpp"
#include "vecto/core/appearance.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/evaluator.hpp"
#include "vecto/core/rig_binding.hpp"
#include "vecto/core/rig_binding_weights.hpp"

#include <algorithm>
#include <array>
#include <cmath>

namespace vecto::core {
namespace {
// Distinct hues that read on light and dark canvases alike.
constexpr std::array<std::uint32_t, 10> kBoneColors{0xFFE8484Fu, 0xFF3FB85Au, 0xFF3F6FE0u, 0xFFF0912Eu, 0xFF9B4FD0u,
                                                    0xFF2EC4D6u, 0xFFE04FB8u, 0xFFA8C83Au, 0xFF8A6A4Au, 0xFF6F7F94u};
// Lattice vertices per side of one overlay mesh.
constexpr std::int32_t kOverlaySide = 96;
// Weight nodes per side of one overlay texture.
constexpr std::int32_t kTextureSide = 768;
// Weight textures kept for the parts on show; a stroke replaces its part's.
constexpr std::size_t kTextureCacheEntries = 32;

void append(CanonicalPath& into, const CanonicalPath& path) {
  if (path.elements.empty()) return;
  if (into.elements.empty()) into.bounds = path.bounds;
  else {
    const double right = std::max(into.bounds.x + into.bounds.width, path.bounds.x + path.bounds.width);
    const double bottom = std::max(into.bounds.y + into.bounds.height, path.bounds.y + path.bounds.height);
    into.bounds.x = std::min(into.bounds.x, path.bounds.x);
    into.bounds.y = std::min(into.bounds.y, path.bounds.y);
    into.bounds.width = right - into.bounds.x;
    into.bounds.height = bottom - into.bounds.y;
  }
  into.elements.insert(into.elements.end(), path.elements.begin(), path.elements.end());
}

// A part's visible vector artwork: its fills, and its strokes as outlines. Images and
// paint cels are drawn from their pixels instead, since their alpha is the shape.
void collect_artwork(const EvaluatedScene& scene, const Uuid& part, RigWeightOverlayMesh& mesh) {
  CanonicalPath clip;
  for (const auto& item : scene.items.view()) {
    if (item.owner != part || !item.paint_visible) continue;
    if (item.paint_raster || !item.image_key.empty()) {
      mesh.rasters.push_back({item.owner, item.source, item.image_key, item.image_pixels, item.paint_raster, item.raster_warp,
                              item.local_bounds, item.world_matrix});
      continue;
    }
    if (!item.path || item.path->elements.empty()) continue;
    std::shared_ptr<const CanonicalPath> local = item.path;
    if (item.stroke)
      local = std::make_shared<const CanonicalPath>(
          expand_canonical_stroke(*item.path, std::max(item.stroke->width, 1.0), item.stroke->cap, StrokeJoin::round, 4));
    if (const auto world = transform_canonical_path(local, item.world_matrix)) append(clip, *world);
  }
  if (!clip.elements.empty()) mesh.clip = std::make_shared<const CanonicalPath>(std::move(clip));
}

// Lattice nodes per texel of a part's weight texture.
std::int32_t texture_step(const RigWeightLattice& lattice) noexcept {
  return std::max<std::int32_t>(1, (std::max(lattice.columns, lattice.rows) + kTextureSide - 1) / kTextureSide);
}

std::uint8_t unit_byte(double value) noexcept {
  return std::uint8_t(std::lround(std::clamp(value, 0.0, 1.0) * 255));
}

std::shared_ptr<const RigWeightTexture> build_weight_texture(const RigBindingWeights& weights, const RigPartWeights& part,
                                                             const RigWeightLattice& lattice, std::size_t bones,
                                                             std::optional<std::size_t> active) {
  auto texture = std::make_shared<RigWeightTexture>();
  const auto step = texture_step(lattice);
  texture->width = (lattice.columns - 1) / step + 1;
  texture->height = (lattice.rows - 1) / step + 1;
  texture->rgba.resize(std::size_t(texture->width) * std::size_t(texture->height));
  std::array<double, kMaximumRigBindingBones> buffer{};
  const std::span<double> sample{buffer.data(), bones};
  auto* out = texture->rgba.data();
  for (std::int32_t j = 0; j < texture->height; ++j)
    for (std::int32_t i = 0; i < texture->width; ++i, ++out) {
      const Point rest{lattice.origin.x + i * step * lattice.cell, lattice.origin.y + j * step * lattice.cell};
      if (!sample_rig_part_weights(weights, part, rest, sample)) continue;
      if (active) {
        const double value = *active < bones ? sample[*active] : sample_rig_mush_mask(part, rest);
        // The smallest weight stays visible: only an exact zero shows as unweighted.
        if (value > 0) (*out)[3] = std::max<std::uint8_t>(unit_byte(value), 1);
        continue;
      }
      // Colors mix by weight; the share held at rest leaves the unweighted pattern showing.
      double r = 0, g = 0, b = 0, total = 0;
      for (std::size_t k = 0; k < sample.size(); ++k) {
        const auto c = rig_weight_bone_color(k);
        r += sample[k] * double((c >> 16) & 0xFF);
        g += sample[k] * double((c >> 8) & 0xFF);
        b += sample[k] * double(c & 0xFF);
        total += sample[k];
      }
      // Each channel's sum is already its color times the weight: premultiplied.
      *out = {unit_byte(r / 255), unit_byte(g / 255), unit_byte(b / 255), unit_byte(total)};
    }
  return texture;
}

// A stroke replaces its part's lattice, so the texture follows it and the other parts
// keep theirs. Strong lattice references keep a freed address from matching.
std::shared_ptr<const RigWeightTexture> weight_texture(const RigBindingWeights& weights, const RigPartWeights& part,
                                                       const std::shared_ptr<const RigWeightLattice>& lattice,
                                                       std::size_t bones, std::optional<std::size_t> active) {
  struct Entry final {
    std::shared_ptr<const RigWeightLattice> lattice;
    std::optional<std::size_t> active;
    std::size_t bones{};
    std::shared_ptr<const RigWeightTexture> texture;
  };
  thread_local std::vector<Entry> cache;
  const auto found = std::ranges::find_if(cache, [&](const Entry& entry) {
    return entry.lattice == lattice && entry.active == active && entry.bones == bones;
  });
  if (found != cache.end()) {
    std::rotate(cache.begin(), found, found + 1);
    return cache.front().texture;
  }
  auto texture = build_weight_texture(weights, part, *lattice, bones, active);
  if (cache.size() >= kTextureCacheEntries) cache.pop_back();
  cache.insert(cache.begin(), Entry{lattice, active, bones, texture});
  return texture;
}

// Mesh cells that hold rest artwork. Weights continue past the artwork's edge, and a
// pose can carry that empty surround over other artwork: only covered cells draw.
// A covered coverage sample covers every cell its interpolation reaches.
std::vector<std::uint8_t> covered_cells(const PaintFieldGrid& coverage, const RigWeightLattice& lattice, std::int32_t step,
                                        std::int32_t columns, std::int32_t rows) {
  const auto across = columns - 1, down = rows - 1;
  std::vector<std::uint8_t> covered(std::size_t(across) * std::size_t(down), coverage.empty() ? 1 : 0);
  if (coverage.empty()) return covered;
  const double size = step * lattice.cell;
  const auto cell_of = [&](double offset, std::int32_t count) {
    return std::int32_t(std::clamp(std::floor(offset / size), -1.0, double(count)));
  };
  for (const auto& [key, node] : coverage.sorted()) {
    const double reach = paint_field_cell_size(key.level);
    for (int sy = 0; sy < kPaintFieldTileSamples; ++sy)
      for (int sx = 0; sx < kPaintFieldTileSamples; ++sx) {
        if (!(node->at(sx, sy) > 0)) continue;
        const Point at{(double(key.x) * kPaintFieldTileCells + sx) * reach, (double(key.y) * kPaintFieldTileCells + sy) * reach};
        const auto i0 = std::max(cell_of(at.x - reach - lattice.origin.x, across), 0);
        const auto j0 = std::max(cell_of(at.y - reach - lattice.origin.y, down), 0);
        const auto i1 = std::min(cell_of(at.x + reach - lattice.origin.x, across), across - 1);
        const auto j1 = std::min(cell_of(at.y + reach - lattice.origin.y, down), down - 1);
        for (auto j = j0; j <= j1; ++j)
          for (auto i = i0; i <= i1; ++i) covered[std::size_t(j) * std::size_t(across) + std::size_t(i)] = 1;
      }
  }
  return covered;
}

// A node's position among its siblings, from the top of its hierarchy down: comparing
// two of these orders nodes as the Object Manager lists them.
std::vector<std::size_t> document_path(const Document& document, const Uuid& node) {
  std::vector<std::size_t> path;
  const auto position = [](const std::vector<Uuid>& siblings, const Uuid& id) {
    return std::size_t(std::ranges::find(siblings, id) - siblings.begin());
  };
  Uuid at = node;
  for (auto parent = document.parent_of(at); parent; at = *parent, parent = document.parent_of(at))
    if (const auto* children = document.children_of(*parent)) path.push_back(position(*children, at));
  if (const auto* board = document.owning_artboard(at)) path.push_back(position(board->children, at));
  std::ranges::reverse(path);
  return path;
}
}  // namespace

std::uint32_t rig_weight_bone_color(std::size_t index) noexcept { return kBoneColors[index % kBoneColors.size()]; }

std::vector<RigWeightOverlayMesh> rig_weight_overlay(const Document& sampled, const EvaluatedScene& scene,
                                                     const Uuid& binding, std::optional<std::size_t> active, double opacity) {
  std::vector<RigWeightOverlayMesh> result;
  const auto* bend = sampled.find_bend(binding);
  if (!bend || bend->kind != DeformerKind::rig_binding || !bend->enabled ||
      bend->rig_binding.method != RigBindingMethod::weighted || !bend->rig_binding.weights) return result;
  const auto world = sampled.world_matrix(binding);
  const auto back = world ? inverse(*world) : std::nullopt;
  if (!back) return result;
  std::vector<Uuid> bones;
  for (const auto& bone : bend->rig_binding.route) bones.push_back(bone.bone);
  std::string problem;
  const auto plan = prepare_rig_binding(
      bend->rig_binding, pose_rig_binding_route(sampled, bones, *back, RigBindingMethod::weighted), problem);
  if (!plan) return result;
  const auto& weights = *bend->rig_binding.weights;
  for (std::size_t index = 0; index < weights.parts.size(); ++index) {
    const auto& part = weights.parts[index];
    const auto* lattice = weights.lattice(part);
    if (!lattice || lattice->columns < 2 || lattice->rows < 2) continue;
    const auto step = std::max<std::int32_t>(1, (std::max(lattice->columns, lattice->rows) + kOverlaySide - 1) / kOverlaySide);
    const auto columns = (lattice->columns - 1 + step - 1) / step + 1, rows = (lattice->rows - 1 + step - 1) / step + 1;
    RigWeightOverlayMesh mesh;
    mesh.rainbow = active.has_value();
    mesh.opacity = opacity;
    mesh.weights = weight_texture(weights, part, weights.lattices[index], bones.size(), active);
    const double nodes_per_texel = texture_step(*lattice);
    mesh.positions.reserve(std::size_t(columns) * std::size_t(rows));
    mesh.texels.reserve(mesh.positions.capacity());
    for (std::int32_t j = 0; j < rows; ++j)
      for (std::int32_t i = 0; i < columns; ++i) {
        const auto node_x = std::min(i * step, lattice->columns - 1), node_y = std::min(j * step, lattice->rows - 1);
        const Point rest{lattice->origin.x + node_x * lattice->cell, lattice->origin.y + node_y * lattice->cell};
        mesh.positions.push_back(transform_point(*world, map_rig_binding(rest, *plan, &part)));
        // Texel centers sit at half coordinates.
        mesh.texels.push_back({node_x / nodes_per_texel + 0.5, node_y / nodes_per_texel + 0.5});
      }
    const auto covered = covered_cells(part.coverage, *lattice, step, columns, rows);
    for (std::int32_t j = 0; j + 1 < rows; ++j)
      for (std::int32_t i = 0; i + 1 < columns; ++i) {
        if (!covered[std::size_t(j) * std::size_t(columns - 1) + std::size_t(i)]) continue;
        const auto at = std::uint16_t(j * columns + i), right = std::uint16_t(at + 1);
        const auto below = std::uint16_t(at + columns), corner = std::uint16_t(below + 1);
        mesh.indices.insert(mesh.indices.end(), {at, right, corner, at, corner, below});
      }
    collect_artwork(scene, part.part, mesh);
    result.push_back(std::move(mesh));
  }
  return result;
}

std::vector<RigWeightBoneRow> rig_weight_bone_tree(const Document& document, std::span<const Uuid> bones) {
  const auto npos = bones.size();
  std::vector<std::size_t> parents(bones.size(), npos);
  std::vector<std::vector<std::size_t>> paths;
  paths.reserve(bones.size());
  for (std::size_t i = 0; i < bones.size(); ++i) {
    paths.push_back(document_path(document, bones[i]));
    for (auto at = document.parent_of(bones[i]); at && parents[i] == npos; at = document.parent_of(*at))
      if (const auto found = std::ranges::find(bones, *at); found != bones.end())
        parents[i] = std::size_t(found - bones.begin());
  }
  std::vector<std::size_t> order(bones.size());
  for (std::size_t i = 0; i < order.size(); ++i) order[i] = i;
  std::ranges::stable_sort(order, [&](std::size_t a, std::size_t b) { return paths[a] < paths[b]; });
  const auto is_last = [&](std::size_t position) {
    return std::none_of(order.begin() + std::ptrdiff_t(position) + 1, order.end(),
                        [&](std::size_t later) { return parents[later] == parents[order[position]]; });
  };
  std::vector<bool> last(bones.size());
  for (std::size_t position = 0; position < order.size(); ++position) last[order[position]] = is_last(position);
  std::vector<RigWeightBoneRow> rows;
  rows.reserve(order.size());
  for (const auto bone : order) {
    std::vector<std::size_t> chain;
    for (auto at = parents[bone]; at != npos; at = parents[at]) chain.push_back(at);
    RigWeightBoneRow row{bone, std::int32_t(chain.size()), last[bone], 0};
    // `chain` runs from the nearest ancestor (depth - 1) up to the root (depth 0).
    for (std::size_t up = 0; up + 1 < chain.size() && up < 32; ++up) {
      const auto depth = chain.size() - 1 - up;
      if (!last[chain[up]] && depth >= 1 && depth <= 32) row.continuing |= std::uint32_t(1) << (depth - 1);
    }
    rows.push_back(row);
  }
  return rows;
}
}  // namespace vecto::core
