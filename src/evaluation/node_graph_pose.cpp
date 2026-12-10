#include "node_graph_pose.hpp"
#include "node_graph_pass.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/node_graph_pose.hpp"
#include "vecto/core/object_constraint.hpp"
#include "vecto/core/object_constraint_family.hpp"
#include "vecto/core/physics_family.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace vecto::core::graph_engine {
namespace {
struct GraphObjectPose final { Point position; double direction{}; };
std::optional<GraphObjectPose> graph_object_pose(
    const Document& doc, const Uuid& target, std::optional<Uuid> frame, std::string& error) {
  const auto world = doc.world_matrix(target);
  const auto* transform = doc.transform_of(target);
  if (!world || !transform) { error = "Object Pose needs an existing object transform."; return {}; }
  auto matrix = *world;
  if (frame) {
    const auto space = doc.world_matrix(*frame);
    const auto invert = space ? inverse(*space) : std::nullopt;
    if (!invert) { error = "Object Pose cannot invert the graph owner's transform."; return {}; }
    matrix = compose(*invert, matrix);
  }
  const auto position = transform_point(matrix, transform->origin);
  const double length = std::hypot(matrix.a, matrix.b);
  if (!std::isfinite(position.x) || !std::isfinite(position.y) || !std::isfinite(length) || length <= 1e-12) {
    error = "Object Pose has a singular direction or non-finite position."; return {};
  }
  return GraphObjectPose{position, std::atan2(matrix.b, matrix.a) * 180. / std::numbers::pi};
}
bool append_chain(const Document& doc, const Uuid& target, std::vector<Uuid>& chain, std::string& error) {
  auto at = std::optional{target};
  for (std::size_t depth = 0; at && depth < 4096; ++depth, at = doc.parent_of(*at)) {
    if (std::ranges::find(chain, *at) != chain.end()) return true;
    // Graphs precede these solvers. Do not quietly return yesterday's solved pose
    // or recurse into a second evaluation from inside the dependency pass.
    if (doc.physics.rigid_body(*at) ||
        (doc.object_constraints.find(*at) && !doc.object_constraints.find(*at)->tags.empty())) {
      error = "Object Pose cannot read a post-graph Constraint or Physics transform."; return false;
    }
    chain.push_back(*at);
  }
  if (at) { error = "Object Pose transform chain exceeds its depth budget."; return false; }
  if (const auto* board = doc.owning_artboard(target))
    if (std::ranges::find(chain, board->id) == chain.end()) chain.push_back(board->id);
  return true;
}
} // namespace

std::optional<GraphValue> evaluate_pose_read(GraphPass& pass, const Context& ctx,
    const Uuid& target, std::string_view socket) {
  if (ctx.node->kind != K::read_result) {
    pass_diagnose(pass, ctx, "Object Pose outputs require Read Result."); return {};
  }
  const bool local = std::ranges::find(kGraphOwnerLocalPose, socket) != kGraphOwnerLocalPose.end();
  const auto frame = local ? std::optional{ctx.graph().owner} : std::nullopt;
  std::string error;
  std::vector<Uuid> chain;
  if (!append_chain(pass.document, target, chain, error) ||
      (frame && !append_chain(pass.document, *frame, chain, error))) {
    pass_diagnose(pass, ctx, error); return {};
  }
  const Document* placed = &pass.document;
  if (const auto* result = pass_track_placement(pass, chain, error)) placed = result;
  if (!error.empty()) {
    pass_diagnose(pass, ctx, "Cycle detected: Object Pose depends on a transform written by this branch."); return {};
  }
  const auto pose = graph_object_pose(*placed, target, frame, error);
  if (!pose) { pass_diagnose(pass, ctx, error); return {}; }
  ++pass.result.operations;
  if (socket.ends_with(".x")) return pose->position.x;
  if (socket.ends_with(".y")) return pose->position.y;
  return pose->direction;
}
} // namespace vecto::core::graph_engine
