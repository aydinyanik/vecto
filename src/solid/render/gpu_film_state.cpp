#include "gpu_film_state.hpp"

namespace vecto::solid {
std::size_t GpuFilmState::bytes() const noexcept {
  std::size_t bytes{};
  for (const auto* buffer : {&film, &receiver, &display, &sample_counts, &moments, &artwork_film,
      &positive_residual, &guide_film, &guides, &denoiser_input, &denoised, &denoised_receiver}) bytes += buffer->size;
  for (const auto& block:replay) bytes+=block.reservation->bytes;
  return bytes;
}
void copy_gpu_scene_parameters(LaunchParams& to, const LaunchParams& from) {
  to.traversable=from.traversable;to.meshes=from.meshes;to.instances=from.instances;to.materials=from.materials;
  to.lights=from.lights;to.light_count=from.light_count;
  to.environment_low=from.environment_low;to.environment_high=from.environment_high;
  to.environments=from.environments;to.environment_count=from.environment_count;to.textures=from.textures;
  to.opaque_shadows=from.opaque_shadows;to.bounces=from.bounces;to.rendering_space=from.rendering_space;
  to.to_rec709=from.to_rec709;to.from_rec709=from.from_rec709;
  to.receiver_backdrop=from.receiver_backdrop;
  to.primary=from.primary;to.primary_region=from.primary_region;to.primary_prefix=from.primary_prefix;
  to.primary_count=from.primary_count;
  to.prefix_revision=from.prefix_revision;to.blend_space=from.blend_space;
}
}  // namespace vecto::solid
