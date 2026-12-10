#include "particles_3d_draw.hpp"
#include "particles_3d_bake.hpp"
#include "particles_3d_objects.hpp"
#include <stdexcept>
namespace vecto::renderer {
namespace particles3d {
bool pipelines_preparing() noexcept { return false; }
}
void begin_particle_presentation(std::uint64_t,const void*,ParticleViewport) {}
void forget_particle_presentation(const void*) {}
ParticlePresentationScope::ParticlePresentationScope(std::uint64_t,const void*) {}
ParticlePresentationScope::~ParticlePresentationScope() = default;
void poll_particle_counts(const core::EvaluatedScene&,PresenterMetrics&,const Layer3DDrawProvider*) {}
class ParticleShadows final {};
std::shared_ptr<ParticleShadows> prepare_particle_shadows(std::span<const std::shared_ptr<const core::Particle3DFrame>>,
                                                          SceneDrawMetrics&, bool, bool,
                                                          const std::shared_ptr<const ParticleSolidCasters>&) {
  return nullptr;
}
bool draw_particles_3d(SkCanvas&, const std::shared_ptr<const core::Particle3DFrame>&, SceneDrawMetrics&, bool,
                       const ParticleSurfaceDepth*, const ParticleShadows*) {
  return false;
}
bool particles_3d_ready(RenderCaches&, GrRecordingContext*, std::span<const std::shared_ptr<const core::Particle3DFrame>>) {
  return true;
}
struct ParticleObjectExports::Impl final {};
ParticleObjectExports::ParticleObjectExports() = default;
ParticleObjectExports::~ParticleObjectExports() = default;
ParticleObjectBatches ParticleObjectExports::batches(RenderCaches&, GrRecordingContext*, std::span<const ParticleObjectRequest>,
                                                     core::RenderingSpace, bool, bool) {
  return {};
}
struct Particle3DBaker::Impl final {};
Particle3DBaker::Particle3DBaker() {
  throw std::runtime_error("3D particle baking needs the Vulkan particle runtime, which this platform does not have yet");
}
Particle3DBaker::~Particle3DBaker() = default;
core::Particle3DCacheLayout Particle3DBaker::layout(const core::Particle3DFrame&, std::int64_t, double) { return {}; }
core::Particle3DCacheFrame Particle3DBaker::bake(const std::shared_ptr<const core::Particle3DFrame>&) { return {}; }
Particle3DExportRecord Particle3DBaker::export_frame(const std::shared_ptr<const core::Particle3DFrame>&) { return {}; }
}
