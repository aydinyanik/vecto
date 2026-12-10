#include "vecto/core/rig_weight_mirror.hpp"

#include "../modifiers/rig_binding_map.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/rig_binding.hpp"
#include "vecto/core/rig_binding_weights.hpp"
#include "vecto/core/rig_weight_overlay.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <span>
#include <string>
#include <vector>

namespace vecto::core {
namespace {
// How far a mirrored Bone may land from its partner, as a share of the Bone's length.
constexpr double kPartnerTolerance = 0.35;

Point tip_of(const RigBindingBone& bone) noexcept {
  return {bone.origin.x + std::cos(bone.angle) * bone.length, bone.origin.y + std::sin(bone.angle) * bone.length};
}

double distance(Point a, Point b) noexcept { return std::hypot(a.x - b.x, a.y - b.y); }
}  // namespace

RigWeightMirror rig_weight_mirror(const Document& document, const RigBindingIntent& binding) {
  RigWeightMirror mirror;
  const auto& route = binding.route;
  mirror.partners.resize(route.size());
  if (route.empty()) return mirror;

  std::vector<Uuid> bones;
  bones.reserve(route.size());
  for (const auto& bone : route) bones.push_back(bone.bone);
  double sum = 0;
  int roots = 0;
  for (const auto& row : rig_weight_bone_tree(document, bones)) {
    if (row.depth != 0) continue;
    sum += route[row.bone].origin.x;
    ++roots;
  }
  mirror.axis = sum / std::max(roots, 1);

  const auto index_of = [&](const Uuid& id) -> std::optional<std::size_t> {
    const auto found = std::ranges::find(bones, id);
    return found == bones.end() ? std::nullopt : std::optional{std::size_t(found - bones.begin())};
  };
  // The nearest Bone to each mirrored Bone, for those no explicit pair covers.
  std::vector<std::optional<std::size_t>> nearest(route.size());
  for (std::size_t a = 0; a < route.size(); ++a) {
    if (const auto partner = document.rig_symmetry.partner_of(bones[a]))
      if (const auto index = index_of(*partner)) {
        mirror.partners[a] = index;
        continue;
      }
    const auto base = mirror.reflect(route[a].origin), tip = mirror.reflect(tip_of(route[a]));
    double best = std::numeric_limits<double>::infinity();
    for (std::size_t b = 0; b < route.size(); ++b) {
      const double away = std::max(distance(base, route[b].origin), distance(tip, tip_of(route[b])));
      if (away < best && away <= kPartnerTolerance * std::max(route[a].length, route[b].length)) {
        best = away;
        nearest[a] = b;
      }
    }
  }
  // Only a match both ways: each side must agree on who its other side is.
  for (std::size_t a = 0; a < route.size(); ++a)
    if (!mirror.partners[a] && nearest[a] && nearest[*nearest[a]] == a) mirror.partners[a] = nearest[a];
  return mirror;
}

bool rig_part_covers(const RigPartWeights& part, Point rest) {
  if (!part.coverage.empty()) return sample_paint_field_grid(part.coverage, rest) > 0.5;
  return std::ranges::any_of(part.bones, [&](const PaintFieldGrid& grid) {
    return !grid.empty() && sample_paint_field_grid(grid, rest) > 0;
  });
}

std::optional<Point> rig_weight_posed_point(const Document& sampled, const Uuid& binding, const Uuid& part, Point rest) {
  const auto* bend = sampled.find_bend(binding);
  if (!bend || bend->kind != DeformerKind::rig_binding || !bend->rig_binding.weights) return std::nullopt;
  const auto world = sampled.world_matrix(binding);
  const auto back = world ? inverse(*world) : std::nullopt;
  const auto* weights = bend->rig_binding.weights->part(part);
  if (!back || !weights) return std::nullopt;
  std::vector<Uuid> bones;
  bones.reserve(bend->rig_binding.route.size());
  for (const auto& bone : bend->rig_binding.route) bones.push_back(bone.bone);
  std::string problem;
  const auto plan = prepare_rig_binding(
      bend->rig_binding, pose_rig_binding_route(sampled, bones, *back, RigBindingMethod::weighted), problem);
  if (!plan) return std::nullopt;
  return transform_point(*world, map_rig_binding(rest, *plan, weights));
}
}  // namespace vecto::core
