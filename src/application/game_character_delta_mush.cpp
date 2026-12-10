// GAME-014: the truth of a Weighted Rig Binding with Delta Mush (game_character_delta_mush.hpp).
#include "game_character_delta_mush.hpp"

#include "../modifiers/rig_binding_map.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/document_algorithms.hpp"

#include <algorithm>
#include <cmath>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>

namespace vecto::application::corrections {
namespace {
using core::AffineTransform;
using core::Point;

Affine affine(const AffineTransform& m) { return {m.a, m.b, m.c, m.d, m.tx, m.ty}; }

// One render mesh of the binding: its mesh record, the rest points in the binding space and
// the part whose weights move it.
struct Moved final {
  std::uint32_t mesh{};
  std::vector<Point> rest;
  core::Uuid part;
};

// Everything the truth needs, shared by the copies of the function.
struct Route final {
  core::RigBindingIntent intent;
  std::uint32_t space_node{};
  Affine space{};  // the binding space in the space node's carried frame
  std::vector<std::uint32_t> nodes;
  std::vector<Point> pivots;
  std::vector<core::BoneIntent> bones;
  std::vector<Moved> moved;
};

void pose_truth(const Route& route, const PoseSample& pose, std::span<const FitMesh> meshes,
                std::vector<std::vector<Point2>>& vertices) {
  const Affine space = compose(pose.carried.at(route.space_node), route.space);
  const Affine to_space = inverse(space);
  core::RigBindingRoutePose posed;
  for (std::size_t b = 0; b < route.nodes.size(); ++b) {
    const auto& joint = pose.joint.at(route.nodes[b]);
    const auto& carried = pose.carried.at(route.nodes[b]);
    // The Bone's stretch: its carried frame's axis against its joint frame's.
    const double unstretched = std::hypot(joint[0], joint[1]);
    const double stretch = unstretched > 0 ? std::hypot(carried[0], carried[1]) / unstretched : 1.0;
    const auto& pivot = route.pivots[b];
    const auto at = apply(joint, pivot.x, pivot.y);
    const auto tip = apply(joint, pivot.x + route.bones[b].length * stretch, pivot.y);
    const auto at_space = apply(to_space, at[0], at[1]);
    const auto tip_space = apply(to_space, tip[0], tip[1]);
    posed.joints.push_back({at_space[0], at_space[1]});
    posed.tips.push_back({tip_space[0], tip_space[1]});
    // The joint frame in the binding space: Vecto bends the artwork with its Scale too.
    const auto frame = compose(to_space, joint);
    posed.frames.push_back({frame[0], frame[1], frame[2], frame[3], frame[4], frame[5]});
    posed.sharpness.push_back(route.bones[b].joint_sharpness);
    posed.bias.push_back(route.bones[b].joint_bias);
    posed.bones.push_back(&route.bones[b]);
    posed.stretches.push_back(stretch);
  }
  std::string problem;
  const auto plan = core::prepare_rig_binding(route.intent, posed, problem);
  if (!plan) throw std::runtime_error("Vecto cannot pose the Delta Mush binding: " + problem);
  vertices.assign(meshes.size(), {});
  for (std::size_t m = 0; m < meshes.size(); ++m) {
    const auto found = std::ranges::find(route.moved, meshes[m].mesh, &Moved::mesh);
    if (found == route.moved.end()) throw std::runtime_error("A Delta Mush mesh has no render mesh.");
    const auto* part = plan->part(found->part);
    auto& out = vertices[m];
    out.reserve(found->rest.size());
    for (const auto& rest : found->rest) {
      const Point mapped = core::map_rig_binding(rest, *plan, part);
      out.push_back(apply(space, mapped.x, mapped.y));
    }
  }
}

}  // namespace

DeltaMushSource delta_mush_source(const core::Document& rest, const GameCharacterPlan& plan,
                                  const GameCharacterAtlas& atlas, const vecto_runtime::tools::CharacterData& data,
                                  std::size_t index) {
  const auto& binding = plan.bindings.at(index);
  const auto* bend = rest.find_bend(binding.id);
  const auto world = rest.world_matrix(binding.id);
  if (!bend || !world) throw std::runtime_error("The Delta Mush binding cannot be placed at rest.");
  auto route = std::make_shared<Route>();
  route->intent = bend->rig_binding;
  // The binding space follows the nearest character node above the binding (as Live Mesh).
  std::optional<std::size_t> space_node;
  for (auto at = rest.parent_of(binding.id); at && !space_node; at = rest.parent_of(*at)) {
    const auto found = std::ranges::find(plan.nodes, *at, &GameCharacterNode::id);
    if (found != plan.nodes.end()) space_node = static_cast<std::size_t>(found - plan.nodes.begin());
  }
  if (!space_node) throw std::runtime_error("The Delta Mush binding is not inside a Group or Bone of the character.");
  const auto& space = plan.nodes[*space_node];
  const auto node_world = rest.world_matrix(space.id);
  if (!node_world) throw std::runtime_error("The Delta Mush binding's Group has no world matrix.");
  const AffineTransform node_frame = core::compose(*node_world, {1, 0, 0, 1, space.origin.x, space.origin.y});
  const auto node_inverse = core::inverse(node_frame);
  if (!node_inverse) throw std::runtime_error("The Delta Mush binding's Group has a scale of zero.");
  route->space_node = static_cast<std::uint32_t>(*space_node);
  route->space = affine(core::compose(*node_inverse, *world));
  for (const auto node : binding.bones) {
    route->nodes.push_back(static_cast<std::uint32_t>(node));
    route->pivots.push_back({-plan.nodes[node].origin.x, -plan.nodes[node].origin.y});
    route->bones.push_back(plan.nodes[node].bone);
  }
  DeltaMushSource source;
  for (const auto& mesh : atlas.meshes) {
    if (mesh.binding != index) continue;
    const auto& part = plan.parts.at(mesh.part);
    for (const auto& attachment : data.attachments)
      if (attachment.kind == static_cast<std::uint32_t>(vecto_runtime::AttachmentKind::mesh) &&
          data.text(attachment.id) == part.id.text()) {
        route->moved.push_back({attachment.data, mesh.rest, part.id});
        source.meshes.push_back(attachment.data);
      }
  }
  if (source.meshes.empty()) throw std::runtime_error("The Delta Mush binding moves no mesh attachment.");
  source.bones = route->nodes;
  source.truth = [route](const PoseSample& pose, std::span<const FitMesh> meshes,
                         std::vector<std::vector<Point2>>& vertices) { pose_truth(*route, pose, meshes, vertices); };
  return source;
}

}  // namespace vecto::application::corrections
