#include "vecto/core/solid_scene.hpp"

#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/evaluator.hpp"
#include "vecto/core/spatial_scene.hpp"
#include "vecto/core/solid_intent.hpp"
#include "vecto/geometry/soft_body_mesh.hpp"
#include "deformer_text_clip.hpp"

#include <algorithm>
#include <cmath>
#include <exception>
#include <limits>
#include <unordered_map>

namespace vecto::core {
namespace {
std::optional<Uuid> nearest_solid(const Document& document, std::optional<Uuid> id,
                                const Uuid* prospective = nullptr, Uuid stop = {}, bool* boundary = nullptr) {
  // Bounded walk: a malformed hierarchy never loops.
  for (unsigned depth = 0; id && depth < 1024; ++depth) {
    if (document.layers_3d.find(*id)) { if (boundary) *boundary = true; return {}; }
    if ((prospective && *id == *prospective) || document.solids.solid(*id)) return id;
    if (*id == stop) return {};
    id = document.parent_of(*id);
  }
  return {};
}

std::optional<Uuid> solid_owner(const Document& document, const DrawItem& item, const Uuid* prospective = nullptr) {
  if (!item.expansion_path.empty()) {
    auto source = item.source.empty() ? item.owner : item.source;
    for (auto edge = item.expansion_path.rbegin(); edge != item.expansion_path.rend(); ++edge) {
      bool boundary{};
      if (const auto owner = nearest_solid(document, source, prospective, edge->source_root, &boundary)) return owner;
      if (boundary) return {};
      source = edge->owner;
    }
    return nearest_solid(document, source, prospective);
  }
  if (!item.source.empty())
    if (const auto owner = nearest_solid(document, item.source, prospective)) return owner;
  return nearest_solid(document, item.owner, prospective);
}

std::optional<Color> fill_color(const DrawItem& item) noexcept {
  // Disabled paints have already been removed from the evaluated programs.
  for (const auto& entry : item.appearance_program)
    if (entry.kind == AppearanceEntryKind::fill && entry.opacity > 0) return entry.color;
  for (const auto& layer : item.appearance_layers)
    if (layer.kind == AppearanceEntryKind::fill && layer.opacity > 0) return layer.color;
  for (const auto& style : item.style_program)
    for (const auto& entry : style.entries)
      if (entry.kind == AppearanceEntryKind::fill && entry.opacity > 0) return entry.color;
  if (!item.appearance_resolved && item.role == DrawRole::fill) return item.color;
  return {};
}

bool nonempty_fill(const CanonicalPath& path) {
  const auto contours = std::ranges::count(path.elements, PathVerb::move, &PathElement::verb);
  if (!contours || path.bounds.empty() ||
      contours != std::ranges::count(path.elements, PathVerb::close, &PathElement::verb)) return false;
  const auto normalized = normalize_canonical_fill(path);
  if (normalized.warning || !normalized.path) return false;
  for (const auto& ring : geometry::flatten_collision_boundaries(*normalized.path, .01)) {
    if (ring.size() < 3) continue;
    double area{};
    const auto origin = ring.front();
    for (std::size_t i = 1; i + 1 < ring.size(); ++i) {
      const auto a = ring[i], b = ring[i + 1];
      area += (a.x-origin.x)*(b.y-origin.y) - (a.y-origin.y)*(b.x-origin.x);
    }
    if (std::isfinite(area) && std::abs(area) > 0) return true;
  }
  return false;
}
}  // namespace

const SolidIntent* item_solid(const Document& document, const DrawItem& item) noexcept {
  try {
    const auto owner = solid_owner(document, item);
    return owner ? document.solids.solid(*owner) : nullptr;
  } catch (...) {
    return nullptr;
  }
}

bool traced_solid_fill(const DrawItem& item) noexcept {
  return item.role == DrawRole::fill && item.paint_visible && item.canonical_filled_region && item.path &&
         !item.path->elements.empty() && !item.path->bounds.empty() && fill_color(item).has_value() &&
         item.image_key.empty() && !item.image_pixels && !item.paint_raster && !item.filter_input &&
         !item.particle_instance && !item.particle_batch && !item.particle_pose &&
         (!item.spatial_card || item.spatial_card->source_visible);
}

std::shared_ptr<const CanonicalPath> SolidSourceCache::path(const DrawItem& item) {
  if (!item.path) return {};
  const auto rectangle = item.text_layout ? item.local_clip : std::nullopt;
  const auto clip = item.text_layout ? item.local_clip_path : nullptr;
  const auto found = std::ranges::find_if(entries_, [&](const Entry& entry) {
    return entry.source == item.path && entry.clip == clip && entry.rectangle == rectangle;
  });
  if (found != entries_.end()) {
    entries_.splice(entries_.begin(), entries_, found);
    return entries_.front().visible;
  }
  auto visible = item.path;
  try {
    if (rectangle || clip) {
      DrawItem source;
      source.path = item.path; source.text_layout = item.text_layout;
      source.local_clip = rectangle; source.local_clip_path = clip;
      visible = prepare_deformer_text_clip(source, "Solid") ? nullptr : source.path;
    }
    if (visible && !nonempty_fill(*visible)) visible.reset();
  } catch (const std::exception&) {
    visible.reset();
  }
  constexpr std::size_t element_budget = 131072, entry_budget = 256;
  const auto elements = item.path->elements.size() + (clip ? clip->elements.size() : 0) +
      (visible && visible != item.path ? visible->elements.size() : 0);
  if (elements <= element_budget) {
    while (!entries_.empty() && (entries_.size() >= entry_budget || elements_ + elements > element_budget)) {
      elements_ -= entries_.back().elements; entries_.pop_back();
    }
    entries_.push_front({item.path, clip, visible, rectangle, elements});
    elements_ += elements;
  }
  return visible;
}

std::optional<EvaluatedSolidFill> evaluated_solid_fill(const DrawItem& item, SolidSourceCache& cache) {
  if (!traced_solid_fill(item)) return {};
  const auto path = cache.path(item);
  if (!path) return {};
  return EvaluatedSolidFill{path, *fill_color(item)};
}

EvaluatedSolidOutput evaluated_solid_output(const Document& document, const EvaluatedScene& scene,
                                           const Uuid& owner, SolidSourceCache& cache) {
  EvaluatedSolidOutput result;
  for (const auto& item : scene.items.view()) {
    if (solid_owner(document, item, &owner) != owner) continue;
    if (item.particle_instance || item.particle_batch || item.particle_pose) result.particles = true;
    if (const auto fill = evaluated_solid_fill(item, cache)) {
      result.color = fill->color;
      break;
    }
  }
  return result;
}

std::optional<SpatialMatrix> flat_to_spatial(const Document& document, const Uuid& owner) {
  const auto flat = document.world_matrix(owner);
  const auto spatial = spatial_world(document, owner);
  const auto inverted = flat ? inverse(*flat) : std::nullopt;
  if (!spatial || !inverted) return std::nullopt;
  return compose(*spatial, spatial_matrix(*inverted));
}

SolidDepthRange solid_depth_range(const SolidIntent& solid) noexcept {
  const bool both = solid.direction == SolidDirection::both;
  // A pillow grows inflate_amount from the page on each side it inflates; a slab keeps
  // its depth (bevels round its edges inside it).
  if (solid.mode == SolidMode::inflate) return {-solid.inflate_amount, both ? solid.inflate_amount : 0.0};
  return both ? SolidDepthRange{-solid.depth / 2, solid.depth / 2} : SolidDepthRange{-solid.depth, 0.0};
}

std::optional<SpatialBox> solid_scene_bounds(const EvaluatedScene& scene, const Document& document,
                                             const Uuid& artboard, std::span<const Uuid> owners,
                                             const SolidDepthResolver& resolve) {
  if (document.solids.solids().empty()) return std::nullopt;
  constexpr double infinity = std::numeric_limits<double>::infinity();
  SpatialBox box{{infinity, infinity, infinity}, {-infinity, -infinity, -infinity}};
  std::unordered_map<Uuid, std::optional<SpatialMatrix>> placements;
  SolidSourceCache sources;
  bool found = false;
  for (const auto& item : scene.items.view()) {
    if (item.artboard_owner != artboard) continue;
    const auto* solid = item_solid(document, item);
    if (!solid || (!owners.empty() && std::ranges::find(owners, solid->owner) == owners.end())) continue;
    const auto fill = evaluated_solid_fill(item, sources);
    if (!fill) continue;
    auto [placement, inserted] = placements.try_emplace(item.owner);
    if (inserted) placement->second = flat_to_spatial(document, item.owner);
    if (!placement->second) continue;
    const auto matrix = compose(*placement->second, spatial_matrix(item.world_matrix));
    const auto& local = fill->path->bounds;
    const auto range = item.parametric_3d
        ? std::optional(SolidDepthRange{-parametric_3d_half_extents(*item.parametric_3d)[2],
                                        parametric_3d_half_extents(*item.parametric_3d)[2]})
        : resolve ? resolve(*fill->path, *solid) : std::optional(solid_depth_range(*solid));
    if (!range) continue;
    const auto depth = *range;
    for (unsigned corner = 0; corner < 8; ++corner) {
      const auto p = matrix.map({corner & 1 ? local.x + local.width : local.x,
                                 corner & 2 ? local.y + local.height : local.y, corner & 4 ? depth.back : depth.front});
      if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z)) continue;
      box.minimum = {std::min(box.minimum.x, p.x), std::min(box.minimum.y, p.y), std::min(box.minimum.z, p.z)};
      box.maximum = {std::max(box.maximum.x, p.x), std::max(box.maximum.y, p.y), std::max(box.maximum.z, p.z)};
      found = true;
    }
  }
  if (!found) return std::nullopt;
  return box;
}

}  // namespace vecto::core
