#include "vecto/core/editor_core.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/property_commands.hpp"
#include "vecto/core/evaluation_commands.hpp"
#include "vecto/core/creation_commands.hpp"
#include "vecto/core/effect_commands.hpp"
#include "vecto/core/motion_commands.hpp"
#include "vecto/core/camera_commands.hpp"
#include "vecto/core/spatial.hpp"
#include "vecto/core/transform_prefix.hpp"
#include "vecto/core/physics_force.hpp"
#include <algorithm>
#include <cmath>
#include <numbers>

namespace vecto::core {
void EvaluationCommands::set_editor_camera(std::shared_ptr<const EditorCameraView> camera) {
  auto& evaluation=editor_.evaluation_;
  if (!camera && !evaluation.evaluator().editor_camera()) return;
  // The canvas reads the camera and its reprojected scene from the published frame, so publish
  // the current scene through the new camera at once (no re-evaluation), keeping its warning.
  const auto warning=evaluation.evaluation_warning;
  evaluation.run([&](RectangleEvaluator& evaluator) {
    evaluator.set_editor_camera(std::move(camera));
    return warning;
  });
}
ActionResult CameraCommands::create_camera(CreationMode mode) {
  const CameraIntent camera;
  return editor_.creation.create_node(NodeKind::group, mode, ConstraintKind::hinge, nullptr,
                     ForceKind::directional, false, nullptr, nullptr, &camera);
}
ActionResult CameraCommands::make_output_camera(std::optional<Uuid> camera) {
  const auto* board = camera ? editor_.session_.document.owning_artboard(*camera) : editor_.session_.document.find_artboard(editor_.session_.active_artboard_id);
  if (!board) return {false, "Choose an artboard camera"};
  const auto before = editor_.snapshot();
  if (!editor_.session_.document.set_output_camera(board->id, std::move(camera))) return {false, "Output camera must belong to this artboard"};
  editor_.evaluate(); editor_.push_history("Set Output Camera", before); return {true, {}};
}
ActionResult CameraCommands::begin_camera_navigation(const Uuid& camera) {
  if (editor_.session_.transaction) return {false, "An edit transaction is already active"};
  const auto* board=editor_.session_.document.owning_artboard(camera);
  if (!board || board->output_camera!=camera || !camera_of(editor_.session_.document,camera))
    return {false, "Choose the active output camera"};
  if (editor_.session_.document.effective_lock(camera,LockScope::transform) ||
      editor_.session_.document.effective_lock(camera,LockScope::full_branch))
    return {false, "Camera transform is locked"};
  if (editor_.tools_.effect_compare) { editor_.effects.clear_effect_compare_preview(); editor_.evaluate(); }
  editor_.motion.end_motion_audition();
  editor_.session_.transaction=Transaction{"Navigate Camera",editor_.snapshot(),{camera},std::nullopt};
  editor_.session_.transaction->position_feedback_excluded=true;
  editor_.evaluation_.set_quality(EvaluationQuality::interactive);
  return {true,{}};
}
ActionResult CameraCommands::stream_camera_navigation(const CameraView& view) {
  if (!editor_.session_.transaction || editor_.session_.transaction->captured_targets.size()!=1)
    return {false,"Camera navigation requires an active gesture"};
  const auto camera=editor_.session_.transaction->captured_targets.front();
  const auto& displayed=editor_.session.evaluated_document();
  const auto* lens=camera_of(displayed,camera);
  const auto* transform=displayed.transform_of(camera);
  const auto world=spatial_world(displayed,camera);
  const auto desired=inverse(view.world_to_view);
  if (!lens || !transform || !world || !desired || !rigid(*desired))
    return {false,"Camera pose is unavailable"};

  // Remove the sampled parent and authored input spaces. Only the six pose
  // channels (and an explicitly dollied orthographic height) are edited below.
  const auto local_inverse=inverse(spatial_matrix(*transform));
  if (!local_inverse) return {false,"Camera transform is singular"};
  const auto input_inverse=inverse(compose(compose(*world,*local_inverse),
      spatial_matrix(transform_input_matrix(*transform))));
  if (!input_inverse) return {false,"Camera input space is singular"};
  const auto local=compose(*input_inverse,*desired);
  auto rotation=local;
  const std::array scale{transform->scale.x,transform->scale.y,transform->spatial.scale_z};
  for (unsigned c=0;c<3;++c) for (unsigned r=0;r<3;++r) rotation.m[r*4+c]/=scale[c];
  if (!rigid(rotation)) return {false,"Camera pose cannot be represented in its parent space"};
  const auto& m=rotation.m;
  constexpr double degrees=180/std::numbers::pi;
  const auto nearest=[](double angle,double reference) { return reference+std::remainder(angle-reference,360.); };
  const double cosine=std::hypot(m[0],m[4]);
  double y=std::atan2(-m[8],cosine)*degrees;
  double x{},z=transform->rotation;
  if (cosine>1e-8) {
    x=std::atan2(m[9],m[10])*degrees;
    z=std::atan2(m[4],m[0])*degrees;
  } else {
    const double sign=y>0?1.:-1.;
    x=sign*(z+std::atan2(m[1],m[5])*degrees);
  }
  const std::array reference{transform->spatial.rotation_x,transform->spatial.rotation_y,transform->rotation};
  std::array angles{nearest(x,reference[0]),nearest(y,reference[1]),nearest(z,reference[2])};
  const std::array alternate{nearest(x+180,reference[0]),nearest(180-y,reference[1]),nearest(z+180,reference[2])};
  const auto distance=[&](const auto& value) {
    return std::hypot(value[0]-reference[0],value[1]-reference[1],value[2]-reference[2]);
  };
  if (distance(alternate)<distance(angles)) angles=alternate;
  const auto position=local.map({transform->origin.x,transform->origin.y,transform->spatial.origin_z});
  std::vector<PropertyEdit> edits;
  const auto append=[&](std::string_view property,double value,double previous) {
    if (std::abs(value-previous)>1e-9*std::max(1.,std::abs(previous)))
      edits.push_back({std::string(property),value});
  };
  append(kTransformPositionX,position.x,transform->position.x);
  append(kTransformPositionY,position.y,transform->position.y);
  append("transform.position.z",position.z,transform->spatial.position_z);
  append("transform.rotation.x",angles[0],reference[0]);
  append("transform.rotation.y",angles[1],reference[1]);
  append(kTransformRotation,angles[2],reference[2]);
  append("camera.orthographic_height",view.lens.orthographic_height,lens->orthographic_height);
  return edits.empty()?ActionResult{true,{}}:editor_.properties.stream_properties(edits);
}
} // namespace vecto::core
