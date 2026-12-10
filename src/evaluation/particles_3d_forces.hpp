#pragma once
#include "vecto/core/particles_3d_frame.hpp"
#include "vecto/core/animation.hpp"
#include "vecto/core/document.hpp"
#include <optional>
#include <utility>
#include <vector>
namespace vecto::core {
class Particle3DOperatorSampler;
class Particle3DFieldCompiler;
// Resolves Force order, scope and animation tracks once per evaluated frame;
// sample() then runs per tick. The Document must outlive the sampler.
class Particle3DForceSampler final {
 public:
  Particle3DForceSampler(const Document&,const Uuid& system);
  [[nodiscard]] Particle3DForceTick sample(SpatialPoint origin,double frame,double step_seconds,const std::vector<Uuid>& groups,
                                         const Particle3DOperatorSampler* operators = nullptr,
                                         Particle3DFieldCompiler* fields = nullptr,
                                         Particle3DCoordinateFrame* step = nullptr);
 private:
  struct Source final {
    const PhysicsForceIntent* force{};
    std::vector<Uuid> conditions;
    std::optional<Uuid> condition_scope;
    std::vector<const AnimationTrack*> tracks, placement_tracks;
    std::vector<std::pair<Uuid,const AnimationTrack*>> ancestors; // Enabled track, when animated
    std::optional<Document> placed;
  };
  const Document& document_;
  Uuid system_;
  const ArtboardIntent* board_{};
  double units_{100};
  std::vector<Source> sources_;
  std::vector<AnimationSample> samples_;
  std::vector<Uuid> changed_;
};
[[nodiscard]] Particle3DForceTick particle_3d_forces(
    const Document&,const Uuid& system,SpatialPoint origin,double frame,double step_seconds,const std::vector<Uuid>& groups);
}
