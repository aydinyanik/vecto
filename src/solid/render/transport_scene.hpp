#pragma once
// The scene as the CPU and CUDA transport read it: borrowed arrays only. Kept apart from
// transport.hpp so host code that only passes it along (displacement jobs) does not compile the
// OpenPBR functions transport.hpp defines.
#include "scene.hpp"
#include "ray_camera.hpp"

namespace vecto::solid {
struct TransportScene {
  const MeshView* meshes;
  const Instance* instances;
  const Material* materials;
  const AreaLight* lights;
  unsigned light_count;
  Vec3 environment_low,environment_high;
  const EnvironmentView* environments{};
  unsigned environment_count{};
  const TextureView* textures{};
  bool opaque_shadows{};
  BounceLimits bounces{};
  // The film's camera: a lens camera's receiver proxies show the canvas's flat artwork (hit_canvas).
  const RayCamera* camera{};
  // Material graph programs (Scene::shader_words / shader_pool).
  const std::uint32_t* shader_words{};
  const float* shader_pool{};
  const SurfaceMap* shader_maps{};
  // Scene::particles, read through Instance::particle (SG-006).
  const core::shader::field::FieldParticle* particles{};
};
}  // namespace vecto::solid
