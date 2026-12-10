#pragma once
// Object particles for the path tracer (particles-3d.md 8.7): every particle of a 3D Particle
// System's Object appearance becomes one traced instance of an object nested in its appearance
// owner. The particles live on the GPU, so each frame's instances are exported there and read
// back: asynchronously while working interactively (nothing waits; the caller asks again),
// waited for in final output.
#include "vecto/core/rendering_space.hpp"

#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>

class GrRecordingContext;
namespace vecto::core {
struct Particle3DFrame;
}
namespace vecto::solid {
struct SolidInstanceBatch;
}
namespace vecto::renderer {
class RenderCaches;

struct ParticleObjectRequest final {
  // The frame as the layer's body draws it (body_particle_frame, skia_layer_3d_body.hpp): the
  // export simulates that very frame, so the body's draw finds it simulated.
  std::shared_ptr<const core::Particle3DFrame> frame;
  std::uint32_t participant{~0u};  // The system's primary-composition participant.
};

struct ParticleObjectBatches final {
  // One batch per requested system that has live Object particles, in request order. While
  // `pending`, a system still in work contributes its latest complete batch, if it has one.
  std::vector<std::shared_ptr<const solid::SolidInstanceBatch>> batches;
  // A system's simulation or export is still in work: ask again shortly.
  bool pending{};
  // Why instances are missing (a system above the instance limit, or a failed export).
  std::string diagnostic;
};

// The Object particle exports of one 3D Layer body, kept from frame to frame: an unchanged
// system keeps its batch (the same object), so the path tracer does not rebuild its instances.
class ParticleObjectExports final {
 public:
  ParticleObjectExports();
  ~ParticleObjectExports();
  ParticleObjectExports(const ParticleObjectExports&) = delete;
  ParticleObjectExports& operator=(const ParticleObjectExports&) = delete;

  // Call on the thread that draws the layer's body, with the render caches and GPU context that
  // body draws its systems with. `space` is the path tracer's rendering space, which the
  // instances' colours are converted to. `final_quality` is the quality the body draws with.
  // With `wait` (output) every export completes before this returns; without it nothing waits
  // for the GPU.
  [[nodiscard]] ParticleObjectBatches batches(RenderCaches& caches, GrRecordingContext* context,
      std::span<const ParticleObjectRequest> requests, core::RenderingSpace space, bool final_quality,
      bool wait);

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

}  // namespace vecto::renderer
