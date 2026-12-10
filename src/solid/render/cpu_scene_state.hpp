#pragma once
#include "scene.hpp"
#include "bevel_bvh.hpp"
#include "wireframe_edges.hpp"
#include "solid/geometry/mesh_wire_edges.hpp"
#include "embree_runtime.hpp"
#include "cpu_displacement.hpp"
#include <cstdint>
#include <span>
#include <vector>

namespace vecto::solid {
struct CpuMesh final {
  std::shared_ptr<const Mesh> source;
  RTCScene scene{};
  // Bevel probe hierarchy, when a Bevel node shades this mesh (bevel_bvh.hpp).
  std::shared_ptr<const BevelBvh> bevel;
  // Wireframe hidden edges, when a Wireframe node shades this mesh (wireframe_edges.hpp).
  std::vector<std::uint8_t> hidden_edges;
  ~CpuMesh();
};
// A resident layer owns its top-level scene and bindings, never the device/team.
struct CpuSceneState {
  Scene source;
  RTCScene scene{};
  std::vector<std::shared_ptr<CpuMesh>> meshes;
  // What rays trace (bind_cpu_instances): the scene's instances with diced meshes in place of
  // their base meshes, the views of the base meshes followed by the diced ones, and the meshes
  // and masks the top-level scene was built from.
  std::vector<MeshView> mesh_views;
  std::vector<Instance> traced_instances;
  std::vector<std::shared_ptr<CpuMesh>> traced_meshes;
  std::vector<std::uint8_t> traced_masks;
  CpuDisplacement displacement;
  std::vector<EnvironmentView> environments;
  std::vector<TextureView> textures;
  bool opaque_shadows{};
  unsigned primary_slots{}; // primary_record_slots of the scene's instances.
  std::shared_ptr<RenderBudget::Reservation> binding_reservation;
  // The scene instances of a top-level geometry, by its geometry ID.
  struct InstanceGeometry {
    // An instance geometry: its scene instance. An instance array: where its instances start
    // in `array_instances`.
    std::uint32_t first{};
    bool array{};
  };
  std::vector<InstanceGeometry> instance_geometries;
  // The instance arrays' scene instances and their transforms, array after array. Embree shares
  // the transforms: they stay as they are while `scene` lives.
  std::vector<std::uint32_t> array_instances;
  std::vector<Transform> array_transforms;
  CpuSceneState()=default;
  CpuSceneState(CpuSceneState&&) noexcept;
  CpuSceneState& operator=(CpuSceneState&&) noexcept;
  ~CpuSceneState();
  // Attaches `instances` to the new, uncommitted top-level `scene`. Many instances of one mesh
  // with one traversal mask (object particles) become one instance array: Embree then keeps no
  // geometry object per instance. Every other instance keeps its own instance geometry, in
  // scene order. `masks` holds each instance's traversal mask, `scene_meshes` the scene's meshes.
  void attach_instances(RTCDevice device, std::span<const Instance> instances, std::span<const std::uint8_t> masks,
      std::span<const std::shared_ptr<CpuMesh>> scene_meshes);
  // The scene instance of a hit's top-level geometry and its primitive in that geometry.
  [[nodiscard]] std::uint32_t instance_index(unsigned geometry, unsigned primitive) const noexcept {
    const auto& found=instance_geometries[geometry];
    return found.array ? array_instances[found.first+primitive] : found.first;
  }
};
}
