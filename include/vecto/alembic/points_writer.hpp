#pragma once
#include "vecto/core/particles_3d_cache.hpp"
#include <filesystem>
#include <memory>
#include <string_view>

namespace vecto::alembic {
// Alembic point export of a 3D particle disk cache (particles-3d.md 7.7, decision D4): one Ogawa
// archive with an Xform named after the System and a Points child sampled once per baked frame.
// Each sample holds the living particles' P (Y-up centimetres, the Alembic camera import's
// convention), .velocities (centimetres per second) and stable .ids, plus float "age" and "life"
// (seconds) arbitrary parameters. Written to a temporary file and renamed on finish().
// Throws std::runtime_error on I/O failure.
class ParticlePointsWriter final {
 public:
  ParticlePointsWriter(std::filesystem::path path, std::string_view name, const core::Particle3DCacheLayout&);
  ~ParticlePointsWriter();
  ParticlePointsWriter(const ParticlePointsWriter&) = delete;
  ParticlePointsWriter& operator=(const ParticlePointsWriter&) = delete;
  // Frames in document frame order from the layout's first frame.
  void add(const core::Particle3DCacheFrame&);
  void finish();

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};
} // namespace vecto::alembic
