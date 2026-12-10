#pragma once
// Render-worker scene builder: meshes the solids of a SolidFrameInput into the
// renderer's Scene, reusing meshes across requests, and adds its artwork planes.
#include "instance_batch_scene.hpp"
#include "solid_frame_input.hpp"
#include "solid_resource_store.hpp"
#include <array>
#include <cstddef>
#include <list>
#include <unordered_map>

namespace vecto::solid {
// What changed since the previous update. Backends rebuild only the affected parts.
struct SolidSceneChange {
  bool meshes{}, instances{}, materials{}, environment{};
  [[nodiscard]] bool any() const noexcept { return meshes || instances || materials || environment; }
};
class SolidSceneCache {
public:
  // Meshes are keyed by path content fingerprint, the solid's geometry fields and the
  // tolerance; material and AO changes never remesh. The cache keeps at most
  // `budget_bytes` of meshes and filled-domain bases that the current scene does not
  // use, least recently used first. Clones of one path share one mesh.
  explicit SolidSceneCache(std::size_t budget_bytes = std::size_t(256) << 20, double tolerance = kSolidTolerance,
      std::shared_ptr<RenderBudget> = {});
  [[nodiscard]] const std::shared_ptr<RenderBudget>& budget() const noexcept { return resources_->ledger; }
  // Worker only. Failed parametric meshes are omitted individually. Other
  // failures throw with the owner's name and leave the previous scene intact.
  // An instance batch adds one mesh and one material per piece of its shapes, and one instance
  // per particle and piece (instance_batch_scene.hpp).
  SolidSceneChange update(const SolidFrameInput&);
  [[nodiscard]] const Scene& scene() const noexcept { return scene_; }
  [[nodiscard]] const SolidSceneStats& stats() const noexcept { return stats_; }
  // Smallest view depth of the scene's solids (for the implicit front view's rays).
  [[nodiscard]] double nearest_depth(const core::CameraView&) const noexcept;
  // The scene's rays through `view` over `film`: make_ray_camera with the nearest depth and the scene's camera
  // receiver proxy mapping (RayCamera::proxy_map).
  [[nodiscard]] RayCamera ray_camera(const core::CameraView&, const FilmMapping&) const noexcept;
  [[nodiscard]] std::size_t cached_meshes() const noexcept { return resources_->meshes_.size(); }
private:
  std::shared_ptr<SolidResourceStore> resources_;
  Scene scene_;
  // Camera-visible solid, artwork and catcher boxes only. An instance batch adds one box, in
  // batch space, that holds all of its copies.
  std::vector<std::pair<Vec3,Vec3>> instance_bounds_;
  std::vector<core::SpatialMatrix> instance_placements_;
  UnitShapeCache unit_shapes_; // Of the previous update's instance batches.
  std::vector<Instance> spare_instances_; // Emptied storage of the scene before scene_, for the next one.
  std::array<float,6> proxy_map_{1,0,0, 0,1,0}; // RayCamera::proxy_map of the scene's camera receiver proxy.
  SolidSceneStats stats_;
};
}
