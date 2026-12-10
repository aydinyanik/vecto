#pragma once
#include "optix_launch.hpp"
#include "bevel_bvh.hpp"
#include "cuda_buffer.hpp"
#include "render_budget.hpp"
#include "texture_conversion_identity.hpp"
#include "gpu_displacement.hpp"
namespace vecto::solid {
struct DeviceMesh {
  std::shared_ptr<const Mesh> source;
  Buffer vertices, triangles, normals, normal_triangles, surface, acceleration;
  // Bevel probe hierarchy (bevel_bvh.hpp), uploaded once a Bevel node shades this mesh.
  Buffer bevel_nodes, bevel_triangles;
  // Wireframe hidden edges (wireframe_edges.hpp), uploaded once a Wireframe node shades this mesh.
  Buffer hidden_edges;
  OptixTraversableHandle handle{};
  std::shared_ptr<RenderBudget::Reservation> geometry_reservation,acceleration_reservation;
};
struct DeviceEnvironment {
  std::shared_ptr<const EnvironmentMap> source;
  Buffer pixels,sampling;
  std::shared_ptr<RenderBudget::Reservation> reservation;
};
struct DeviceTexture {
  // Scenes and the scene builder own the immutable conversion identity. A retiring
  // scene must not evict a conversion still needed by its pending successor.
  TextureConversionIdentity source;
  Buffer pixels;
  std::shared_ptr<RenderBudget::Reservation> reservation;
};
struct GpuSceneState {
  Scene source;
  LaunchParams bindings{};
  // `instances` and `mesh_views` are the traced copies: a diced mesh's view follows the scene's
  // meshes, and its instances point to it (gpu_displacement.cpp).
  Buffer materials,acceleration,mesh_views,instances,native_instances,lights,environment_views,texture_views;
  GpuDisplacement displacement;
  Buffer shader_words, shader_pool; // Material graph programs (Scene::shader_words / shader_pool).
  Buffer particles; // Scene::particles (SG-006).
  Buffer shader_maps; // Material graph texture slots (Scene::shader_maps).
  std::vector<OptixTraversableHandle> instance_handles;
  std::vector<unsigned> instance_masks; // A material edit can change one (traversal_mask).
  std::vector<Instance> source_instances;
  unsigned primary_slots{}; // primary_record_slots of source_instances.
  std::vector<std::shared_ptr<DeviceEnvironment>> environments;
  std::shared_ptr<RenderBudget::Reservation> binding_reservation,acceleration_reservation;
  [[nodiscard]] std::size_t bytes() const noexcept;
};
}
