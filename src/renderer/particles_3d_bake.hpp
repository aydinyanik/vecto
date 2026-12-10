#pragma once
#include "vecto/core/particles_3d_cache.hpp"
#include <array>
#include <cstdint>
#include <memory>
#include <vector>

namespace vecto::core { struct Particle3DFrame; }
namespace vecto::renderer {
// One live particle as File > Export 3D Layer writes it (alembic.md 14), in the System's output
// (artboard) space: what its look draws at the frame (object_export.comp, every look).
struct Particle3DExportParticle final {
  std::array<float, 3> position{}, velocity{};  // Pixels; pixels per second.
  std::array<float, 4> orientation{0, 0, 0, 1};  // Quaternion x, y, z, w.
  std::array<float, 3> color{1, 1, 1};           // Linear sRGB, Intensity included.
  float size{}, opacity{}, age{}, life{};         // Size: edge length in pixels; seconds.
  std::uint32_t copy{}, population{};             // Object look pick; population index.
  std::uint64_t id{};
};
// One particle's history in one Trail: the particle, then its records newest first, each with
// the time it was recorded (xyz in output space, then seconds).
struct Particle3DExportTrail final {
  std::uint64_t id{};
  std::uint32_t trail{};  // Index in Particle3DFrame::trails.
  std::vector<std::array<float, 4>> points;
};
struct Particle3DExportRecord final {
  std::vector<Particle3DExportParticle> particles;  // Sorted by id.
  std::vector<Particle3DExportTrail> trails;
};
// Disk cache bake (particles-3d.md 7.7): simulates one System's evaluated frames in document
// frame order on this thread's own GPU context and reads each frame's particle state back.
// Explicit, non-interactive work: it waits on the GPU. Use it on one thread only.
class Particle3DBaker final {
 public:
  Particle3DBaker();
  ~Particle3DBaker();
  Particle3DBaker(const Particle3DBaker&) = delete;
  Particle3DBaker& operator=(const Particle3DBaker&) = delete;
  // The layout of `frame`'s records: equal for every frame of one bake.
  [[nodiscard]] static core::Particle3DCacheLayout layout(const core::Particle3DFrame&, std::int64_t first_frame, double fps);
  // Continues the simulation to `frame` and returns its record. Throws std::runtime_error with
  // an actionable message.
  [[nodiscard]] core::Particle3DCacheFrame bake(const std::shared_ptr<const core::Particle3DFrame>& frame);
  // Continues `frame`'s System (each System keeps its own history) and reads back its live
  // particles and Trail points for an export. Throws std::runtime_error with an actionable message.
  [[nodiscard]] Particle3DExportRecord export_frame(const std::shared_ptr<const core::Particle3DFrame>& frame);

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};
} // namespace vecto::renderer
