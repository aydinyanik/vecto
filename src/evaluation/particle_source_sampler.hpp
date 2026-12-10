#pragma once
#include "particle_geometry.hpp"
#include "particle_prototypes.hpp"
#include "vecto/core/graph_particles.hpp"
#include <map>

namespace vecto::core {
struct EvalContext;
class ParticleSourceSampler final {
 public:
  ParticleSourceSampler(std::shared_ptr<const Document>,PhysicsWorldIntent,Uuid);
  [[nodiscard]] ParticleTickInput sample(double frame,std::stop_token);
 private:
  struct EmitterCache final {
    std::vector<ParticlePathPlane> paths;
    ParticleDimension dimension{};ParticleRegion region{};
    SpatialPoint custom;
    std::shared_ptr<const ParticleEmitterGeometry> geometry;
  };
  struct PrototypeCache final {
    std::vector<DrawItem> visible,collision;
    AffineTransform collection_inverse;
    std::optional<RigidBodyIntent> physics;
    std::shared_ptr<const ParticlePrototype> prototype;
  };
  std::shared_ptr<const Document> document_;
  PhysicsWorldIntent world_;
  Uuid owner_;
  RectangleEvaluator evaluator_;
  GraphEvaluationCache graph_cache_;
  GraphEvaluation graph_results_;
  std::uint64_t revision_{};
  std::vector<Uuid> animated_;
  std::map<std::string,EmitterCache> emitters_;
  std::map<std::string,PrototypeCache> prototypes_;
  std::map<std::string,std::shared_ptr<const ParticlePrototype>> circles_;
  std::vector<DrawItem> capture(const EvalContext&,const Document&,const Uuid&,double,std::stop_token);
  std::shared_ptr<const ParticleEmitterGeometry> emitter(const EvalContext&,const Document&,const Uuid&,
      const ParticleIntent&,double,std::stop_token);
  std::shared_ptr<const ParticleEmitterGeometry> prepare_emitter(const Uuid&,
      std::vector<ParticlePathPlane>,const ParticleIntent&,std::stop_token);
  void prototypes(const EvalContext&,const Document&,const GenerateModifierIntent&,ParticleEmissionStream&,double,std::stop_token);
  void circle_prototype(const Document&,const Uuid&,ParticleEmissionStream&);
  bool graph_streams(const EvalContext&,const Document&,const GenerateModifierIntent&,double,std::stop_token,ParticleTickInput&);
};
} // namespace vecto::core
