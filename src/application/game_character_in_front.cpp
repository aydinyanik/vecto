// GAME-012: Bone In Front in a Game Character export (game_character_in_front.hpp).
#include "vecto/application/game_character_in_front.hpp"

#include "../modifiers/puppet_plan.hpp"
#include "vecto/application/game_character_mesh.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/evaluator.hpp"
#include "vecto/core/group_intent.hpp"
#include "vecto/core/puppet_order.hpp"

#include <algorithm>
#include <array>
#include <numeric>
#include <optional>
#include <stdexcept>
#include <utility>

namespace vecto::application {

std::vector<std::uint32_t> game_character_triangle_order(const GameCharacterMesh& mesh,
                                                         const std::function<double(core::Point)>& depth) {
  std::vector<std::uint32_t> order(mesh.triangles.size());
  std::iota(order.begin(), order.end(), 0U);
  // As Vecto stacks a warped image (one texture): each vertex's depth, rounded to float,
  // then the triangles by the mean of their corners (src/evaluation/raster_warp_item.cpp).
  std::vector<float> at(mesh.rest.size());
  for (std::size_t v = 0; v < at.size(); ++v) at[v] = static_cast<float>(depth(mesh.rest[v]));
  std::vector<core::PuppetStackTriangle> triangles;
  triangles.reserve(mesh.triangles.size());
  core::PuppetStackRange range;
  for (std::size_t t = 0; t < mesh.triangles.size(); ++t) {
    const auto& corners = mesh.triangles[t];
    triangles.push_back(core::puppet_stack_triangle(at[corners[0]], at[corners[1]], at[corners[2]], 0,
                                                    static_cast<std::uint32_t>(t), range));
  }
  if (!core::puppet_stack_varies(range)) return order;
  std::vector<core::PuppetStackTriangle> scratch;
  core::puppet_stack_sort(triangles, range, true, scratch);
  for (std::size_t k = 0; k < triangles.size(); ++k) order[k] = triangles[k].index;
  return order;
}

void stack_game_character_mesh(GameCharacterMesh& mesh, const std::function<double(core::Point)>& depth) {
  const auto order = game_character_triangle_order(mesh, depth);
  std::vector<std::array<std::uint32_t, 3>> stacked;
  stacked.reserve(order.size());
  for (const auto t : order) stacked.push_back(mesh.triangles[t]);
  mesh.triangles = std::move(stacked);
}

void add_game_character_order_reference(const core::Document& sampled, const core::EvaluatedScene& scene,
                                        const GameCharacterPlan& plan, const GameCharacterAtlas& atlas,
                                        vecto_runtime::tools::ReferencePose& pose) {
  // The In Front this pose gives each SOLV bone (table 1 order), as the Mesh binding read it.
  std::vector<double> in_front;
  for (const auto& solve : atlas.solves)
    for (const auto& bone : solve.bones) {
      const auto* group = sampled.find_group(plan.nodes[bone.node].id);
      if (!group || !group->bone) throw std::runtime_error("The conformance check cannot read a Bone's In Front.");
      in_front.push_back(group->bone->in_front);
    }
  std::vector<std::optional<std::vector<std::uint32_t>>> rows;
  bool any = false;
  for (const auto part : atlas.draw_order) {
    const auto* mesh = game_character_mesh_of(atlas, part);
    if (!mesh) continue;
    const auto& binding = plan.bindings[mesh->binding];
    // GAME-013: a binding exported as Corrections only has no solve data; the game draws its rest order.
    const bool solved = std::ranges::any_of(atlas.solves, [&](const GameCharacterSolve& solve) {
      return solve.binding == mesh->binding;
    });
    if (!binding.live_mesh || !solved) {
      rows.emplace_back();
      continue;
    }
    const auto found = scene.rig_mesh_plans.find(binding.id);
    if (found == scene.rig_mesh_plans.end() || !found->second)
      throw std::runtime_error("The conformance check cannot evaluate a Mesh binding's draw order.");
    const auto& puppet = *found->second;
    const auto* owner = puppet.part_for(plan.parts[mesh->part].id);
    // What Vecto stacks the part's warped raster by (rig_mesh_depth): the plan's depth.
    rows.emplace_back(game_character_triangle_order(*mesh, [&](core::Point p) { return puppet.depth(p, owner); }));
    any = true;
  }
  if (any) {
    pose.order = std::move(rows);
    pose.order_in_front = std::move(in_front);
  }
}

}  // namespace vecto::application
