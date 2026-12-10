#include "vecto/core/particle_output.hpp"
#include "vecto/core/spatial_scene.hpp"
#include <algorithm>
#include <cmath>

namespace vecto::core {
namespace {
// A navigated view is a free editor view: the output camera's lens distortion (TRACK-004) belongs to
// the plate it was solved for, not to an orbit around the scene.
CameraView without_lens(CameraView view) noexcept {
  view.lens.lens_model=LensModelKind::brown_conrady;
  view.lens.distortion_k1=view.lens.distortion_k2=view.lens.distortion_k3=0;
  view.lens.distortion_p1=view.lens.distortion_p2=0;
  return view;
}
} // namespace
CameraView navigation_camera_view(CameraView view, SpatialPoint pivot) noexcept {
  view=without_lens(view);
  if (!view.clip_depth) {
    view.lens.projection=CameraProjection::perspective;
    view.world_to_view.m[11]+=view.project({}).coefficients[4]-view.world_to_view.map(pivot).z;
    view.clip_depth=true;
  }
  return view;
}
std::optional<SpatialPoint> spatial_orbit_pivot(const DrawItem& item, Point world) noexcept {
  if (spatial_particle_batch(item)) return particle_batch_pivot(item,world);
  if (!item.spatial_card) return {};
  const auto source=spatial_unproject(item,world);
  const auto to_board=inverse(item.spatial_card->camera.world_to_view);
  if (!source || !to_board) return {};
  return to_board->map(item.spatial_card->source_world_to_view.map({source->x,source->y,0}));
}
CameraView orbit_camera_view(CameraView view, SpatialPoint pivot, double yaw, double pitch) noexcept {
  const auto local=view.world_to_view.map(pivot);
  TransformIntent turn;
  turn.spatial.enabled=true;
  turn.origin=turn.position={local.x,local.y};
  turn.spatial.origin_z=turn.spatial.position_z=local.z;
  turn.spatial.rotation_x=pitch; turn.spatial.rotation_y=yaw;
  view.world_to_view=compose(spatial_matrix(turn),view.world_to_view);
  return view;
}
CameraView pan_camera_view(CameraView view, SpatialPoint pivot, Point delta) noexcept {
  SpatialMatrix plane;
  plane.m[11]=std::max(view.near_depth(),view.world_to_view.map(pivot).z);
  const auto projection=view.project(plane).coefficients;
  view.world_to_view.m[3]+=delta.x*projection[8]/projection[0];
  view.world_to_view.m[7]+=delta.y*projection[8]/projection[4];
  return view;
}
CameraView dolly_camera_view(CameraView view, SpatialPoint pivot, double factor) noexcept {
  if (!std::isfinite(factor) || !(factor>0)) return view;
  const auto local=view.world_to_view.map(pivot);
  if (view.lens.projection==CameraProjection::orthographic) {
    const double height=std::clamp(view.lens.orthographic_height*factor,0.01,1e8);
    factor=height/view.lens.orthographic_height;
    view.lens.orthographic_height=height;
    view.world_to_view.m[3]+=local.x*(factor-1);
    view.world_to_view.m[7]+=local.y*(factor-1);
    // Orthographic dolly changes magnification, not the clipping distance.
    return view;
  }
  const double minimum=std::max(view.near_depth()*2,0.01);
  const double depth=std::max(std::abs(local.z),minimum);
  factor=std::clamp(factor,minimum/depth,std::max(minimum,view.far_depth()*.9)/depth);
  // Move along the cursor ray, keeping the picked point at the same pixel.
  view.world_to_view.m[3]+=local.x*(factor-1);
  view.world_to_view.m[7]+=local.y*(factor-1);
  view.world_to_view.m[11]+=depth*(factor-1);
  return view;
}
CameraView fly_camera_view(CameraView view, SpatialPoint motion, double yaw, double pitch) noexcept {
  TransformIntent turn;
  turn.spatial.enabled=true;
  turn.spatial.rotation_x=pitch; turn.spatial.rotation_y=yaw;
  view.world_to_view=compose(spatial_matrix(turn),view.world_to_view);
  view.world_to_view.m[3]-=motion.x;
  view.world_to_view.m[7]-=motion.y;
  view.world_to_view.m[11]-=motion.z;
  return view;
}
void RectangleEvaluator::set_editor_camera(std::shared_ptr<const EditorCameraView> camera) {
  editor_camera_=std::move(camera);
  editor_camera_scene_.reset(); editor_camera_source_=nullptr;
  editor_camera_source_identity_.reset();
}
const EvaluatedScene& RectangleEvaluator::editor_camera_scene(const EvaluatedScene& source) const {
  if (!editor_camera_scene_ || editor_camera_source_!=&source ||
      editor_camera_source_identity_!=source.paint_identity || editor_camera_source_generation_!=source.generation) {
    auto scene=std::make_shared<EvaluatedScene>(source);
    (void)reproject_spatial_scene(*scene,*editor_camera_);
    // Cached output-camera pixels and their retention key cannot represent a free view.
    scene->playback={}; scene->playback_image.reset(); scene->playback_view.clear();
    scene->paint_identity=std::make_shared<const std::uint8_t>(0);
    scene->full_redraw=true; scene->dirty_region.reset(); scene->dirty_item_indices.clear();
    editor_camera_source_=&source; editor_camera_source_identity_=source.paint_identity;
    editor_camera_source_generation_=source.generation; editor_camera_scene_=std::move(scene);
  }
  return *editor_camera_scene_;
}
} // namespace vecto::core
