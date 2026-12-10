// GAME-014: Curve Follow Rig Bindings in a Game Character export (game_character_curve_follow.hpp).
#include "vecto/application/game_character_curve_follow.hpp"

#include "vecto/application/game_character_live_mesh.hpp"  // game_character_grid_mesh
#include "../modifiers/rig_binding_map.hpp"
#include "vecto/application/output.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto_runtime_tools/character_data.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace vecto::application {
namespace {
using core::AffineTransform;
using core::Document;
using core::Point;
using core::Uuid;
using Status = GameCharacterStatus;

AffineTransform translation(Point offset) { return {1, 0, 0, 1, offset.x, offset.y}; }

// A node's runtime frame in document world space (game_character_atlas.cpp node_frame).
std::optional<AffineTransform> node_frame(const Document& document, const GameCharacterNode& node) {
  const auto world = document.world_matrix(node.id);
  if (!world) return std::nullopt;
  return core::compose(*world, translation(node.origin));
}

GameCharacterRow* row_of(GameCharacterPlan& plan, const Uuid& id) {
  const auto found = std::ranges::find(plan.rows, id.text(), &GameCharacterRow::id);
  return found == plan.rows.end() ? nullptr : &*found;
}

void refuse(GameCharacterPlan& plan, const Uuid& id, std::string reason) {
  if (auto* row = row_of(plan, id); row && row->status != Status::refused) {
    row->status = Status::refused;
    row->reason = std::move(reason);
  }
}

// Rotation and uniform scale only (no stretch across, no shear).
bool similarity(const AffineTransform& m) {
  const double x = std::hypot(m.a, m.b), y = std::hypot(m.c, m.d);
  const double scale = std::max({x, y, 1e-12});
  return std::abs(x - y) <= 1e-6 * scale && std::abs(m.a * m.c + m.b * m.d) <= 1e-6 * scale * scale;
}

// The point `p` whose rest mapping is `drawn` (Newton with a numeric Jacobian, scaled to the
// route as rig_binding_rest_point does), or nothing when it does not converge.
std::optional<Point> undo_rest(const core::RigBindingPlan& rest, Point drawn) {
  const double scale = std::max(rest.follow.total, 1.0);
  const double step = scale * 1e-6, tolerance = scale * 1e-9;
  Point q = drawn;
  for (int iteration = 0; iteration < 32; ++iteration) {
    const Point f = core::map_rig_binding(q, rest);
    const Point r{drawn.x - f.x, drawn.y - f.y};
    if (std::hypot(r.x, r.y) <= tolerance) return q;
    const Point fx = core::map_rig_binding({q.x + step, q.y}, rest);
    const Point fy = core::map_rig_binding({q.x, q.y + step}, rest);
    const double ax = (fx.x - f.x) / step, ay = (fx.y - f.y) / step;
    const double bx = (fy.x - f.x) / step, by = (fy.y - f.y) / step;
    const double determinant = ax * by - bx * ay;
    if (!(std::abs(determinant) > 1e-12)) return std::nullopt;
    q = {q.x + (r.x * by - bx * r.y) / determinant, q.y + (ax * r.y - r.x * ay) / determinant};
  }
  return std::nullopt;
}

}  // namespace

void plan_game_character_curve_follow(const Document& document, GameCharacterPlan& plan, const Uuid& id,
                                      const std::vector<std::size_t>& reached,
                                      const std::map<std::string, std::size_t>& nodes, GameCharacterRow& row) {
  const auto& rig = document.find_bend(id)->rig_binding;
  GameCharacterBinding binding;
  binding.id = id;
  binding.curve_follow = true;
  for (const auto p : reached) {
    const auto* part_row = row_of(plan, plan.parts[p].id);
    if (part_row && part_row->status != Status::refused) binding.parts.push_back(p);
  }
  std::string problem;
  if (rig.route.empty()) problem = "This binding has no Bones. Rebind the artwork.";
  for (const auto& bone : rig.route)
    if (problem.empty() && !nodes.contains(bone.bone.text()))
      problem = "A Bone of this binding is not part of the Game Character. Move the Bone into it or exclude the binding.";
  if (!problem.empty()) {
    row.status = Status::refused;
    row.reason = problem;
    return;
  }
  if (binding.parts.empty()) {
    row.status = Status::not_in_output;
    row.reason = "Moves no exported artwork.";
    return;
  }
  row.status = Status::live;
  row.reason = "Curve Follow: its artwork is drawn as a mesh that bends along its Bones in the game, with Vecto's own "
               "spine, joint curves and width response.";
  if (row.excluded) return;
  for (const auto& bone : rig.route) binding.bones.push_back(nodes.at(bone.bone.text()));
  plan.bindings.push_back(std::move(binding));
}

void build_game_character_curve_follow(GameCharacterSnapshot& snapshot, GameCharacterPlan& plan,
                                       GameCharacterAtlas& atlas, std::size_t index,
                                       std::optional<core::EvaluatedScene>& rest_scene, std::stop_token stop) {
  const auto& document = snapshot.rest.document;
  const auto& binding = plan.bindings[index];
  const auto* bend = document.find_bend(binding.id);
  const auto world = document.world_matrix(binding.id);
  const auto inverse_world = world ? core::inverse(*world) : std::nullopt;
  if (!bend || !inverse_world) {
    refuse(plan, binding.id, "This binding has a scale of zero at rest, so its artwork cannot be placed.");
    return;
  }
  const auto& rig = bend->rig_binding;
  // The binding must hold its artwork still at rest, or the game would bend it twice.
  std::string problem;
  const auto rest = core::prepare_document_rig_binding(document, rig, binding.id, *inverse_world, problem);
  if (!rest) {
    refuse(plan, binding.id, problem + ".");
    return;
  }
  double extent = 1;
  for (const auto& joint : rest->follow.rest.joints) extent = std::max({extent, std::abs(joint.x), std::abs(joint.y)});
  for (std::size_t j = 0; j < rest->follow.rest.joints.size(); ++j) {
    const auto& a = rest->follow.rest.joints[j];
    const auto& b = rest->follow.posed.joints[j];
    if (std::hypot(a.x - b.x, a.y - b.y) > 1e-6 * extent) {
      refuse(plan, binding.id, "This binding was captured in another pose than the rest pose, so the game would bend "
                               "its artwork twice. Rebind it at the rest pose.");
      return;
    }
  }

  GameCharacterFollow follow;
  follow.binding = index;
  follow.start_width = rig.start_width;
  follow.end_width = rig.end_width;
  follow.influence = rig.influence;
  // The binding space follows the nearest character node above the binding.
  std::optional<std::size_t> space_node;
  for (auto at = document.parent_of(binding.id); at && !space_node; at = document.parent_of(*at)) {
    const auto found = std::ranges::find(plan.nodes, *at, &GameCharacterNode::id);
    if (found != plan.nodes.end()) space_node = static_cast<std::size_t>(found - plan.nodes.begin());
  }
  const auto node_world = space_node ? node_frame(document, plan.nodes[*space_node]) : std::nullopt;
  const auto node_inverse = node_world ? core::inverse(*node_world) : std::nullopt;
  if (!node_inverse || !similarity(core::compose(*node_inverse, *world))) {
    refuse(plan, binding.id, "This binding is not inside a Group or Bone of the Game Character, or it is scaled "
                             "unevenly. Move it into the character and use the same Scale X and Y.");
    return;
  }
  follow.node = *space_node;
  follow.space = core::compose(*node_inverse, *world);
  // Bones: the route as captured, and Vecto's pivot (the Bone's own origin) in the node's frame.
  for (std::size_t b = 0; b < binding.bones.size(); ++b) {
    const auto& node = plan.nodes[binding.bones[b]];
    const auto frame = node_frame(document, node);
    if (!frame || !similarity(core::compose(*inverse_world, *frame))) {
      refuse(plan, binding.id, "A Bone of this binding or a Group above it is scaled unevenly at rest, which a game "
                               "bends differently. Use the same Scale X and Y there.");
      return;
    }
    const auto& captured = rig.route[b];
    follow.bones.push_back({binding.bones[b], captured.origin, captured.angle, captured.length,
                            Point{-node.origin.x, -node.origin.y}, node.bone.length});
  }
  // Render meshes at the densest Weighted spacing: the game interpolates between them.
  if (!rest_scene) rest_scene = evaluate_output(snapshot.rest, stop);
  for (const auto p : binding.parts) {
    auto mesh = game_character_grid_mesh(document, *rest_scene, plan, atlas, p, *inverse_world, 0.0);
    if (mesh.triangles.empty()) continue;
    // The atlas holds the artwork as Vecto draws it at rest, where a Start or End Width other than
    // 1 already tapers it. Each render vertex therefore carries the artwork point Vecto draws
    // there at rest (the rest map undone), so the game applies the binding once, as Vecto does.
    for (auto& point : mesh.rest) {
      const auto source = undo_rest(*rest, point);
      if (!source) {
        refuse(plan, binding.id, "Vecto's Start and End Width fold this artwork at rest, so the game cannot place it. "
                                 "Use widths closer to 1.");
        return;
      }
      point = *source;
    }
    mesh.binding = index;
    follow.parts.push_back(p);
    atlas.meshes.push_back(std::move(mesh));
    if (auto* part_row = row_of(plan, plan.parts[p].id)) {
      part_row->feature = "Mesh";
      part_row->reason = "Rendered into the atlas at rest and drawn as a mesh that bends along its Bones in the game; "
                         "strokes bend as an image.";
    }
  }
  if (follow.parts.empty()) {
    if (auto* row = row_of(plan, binding.id); row && row->status == Status::live) {
      row->status = Status::not_in_output;
      row->reason = "Moves no exported artwork.";
    }
    return;
  }
  atlas.follows.push_back(std::move(follow));
}

std::string add_game_character_curve_follow_json(std::string json, const GameCharacterPlan& plan,
                                                 const GameCharacterAtlas& atlas) {
  if (atlas.follows.empty()) return json;
  namespace runtime = vecto_runtime;
  runtime::tools::CharacterData data;
  std::string error;
  if (!runtime::tools::read_json(json, data, error))
    throw std::runtime_error("The runtime cannot read the exported character: " + error);
  if (data.nodes.size() != plan.nodes.size()) throw std::runtime_error("The exported nodes do not match the plan.");
  // Mesh record of a part: the data of its mesh attachment (the attachment id is the part id).
  const auto mesh_of = [&](std::size_t part) -> std::uint32_t {
    for (const auto& attachment : data.attachments)
      if (attachment.kind == static_cast<std::uint32_t>(runtime::AttachmentKind::mesh) &&
          data.text(attachment.id) == plan.parts[part].id.text())
        return attachment.data;
    throw std::runtime_error("A Curve Follow part has no mesh attachment.");
  };
  struct Followed final {
    std::uint32_t mesh{}, binding{};
    const std::vector<Point>* points{};
  };
  std::vector<Followed> followed;
  for (const auto& follow : atlas.follows) {
    runtime::FollowBindingRecord record{};
    record.node = static_cast<std::uint32_t>(follow.node);
    record.first_bone = static_cast<std::uint32_t>(data.follow_bones.size());
    record.bone_count = static_cast<std::uint32_t>(follow.bones.size());
    record.start_width = follow.start_width;
    record.end_width = follow.end_width;
    record.influence = follow.influence;
    record.space_a = follow.space.a;
    record.space_b = follow.space.b;
    record.space_c = follow.space.c;
    record.space_d = follow.space.d;
    record.space_tx = follow.space.tx;
    record.space_ty = follow.space.ty;
    const auto binding = static_cast<std::uint32_t>(data.follow_bindings.size());
    data.follow_bindings.push_back(record);
    for (const auto& bone : follow.bones)
      data.follow_bones.push_back({static_cast<std::uint32_t>(bone.node), 0, bone.rest.x, bone.rest.y, bone.angle,
                                   bone.length, bone.pivot.x, bone.pivot.y, bone.bone_length});
    for (const auto part : follow.parts) {
      const auto found = std::ranges::find(atlas.meshes, part, &GameCharacterMesh::part);
      if (found == atlas.meshes.end()) throw std::runtime_error("A Curve Follow part has no render mesh.");
      followed.push_back({mesh_of(part), binding, &found->rest});
    }
  }
  // Followed meshes in mesh order, each with one point per render vertex.
  std::ranges::sort(followed, {}, &Followed::mesh);
  for (const auto& entry : followed) {
    data.followed_meshes.push_back(
        {entry.mesh, entry.binding, static_cast<std::uint32_t>(data.follow_points.size()), 0});
    for (const auto& point : *entry.points) data.follow_points.push_back({point.x, point.y});
  }
  return runtime::tools::write_json(data);
}

}  // namespace vecto::application
