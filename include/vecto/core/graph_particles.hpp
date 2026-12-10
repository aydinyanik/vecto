#pragma once

#include "vecto/core/node_graph_native.hpp"
#include "vecto/core/particle_evaluation.hpp"

namespace vecto::core {
// Recipes are immutable evaluated resources. They never own a solver or advance
// time; the particle worker consumes them at its ordinary fixed-tick boundary.
enum class GraphParticleStage { emission, initialized, simulated, instanced };
enum class GraphParticleAvailability { birth, pre_step, post_step };
struct GraphParticlePrototype final {
  Uuid id;
  GraphGeometryPtr geometry; // canonical owner-local geometry, without appearance
  std::optional<Color> color; // absent: use the Particle System owner's appearance
  double weight{1};
};
struct GraphPrototypeCollection final {
  std::vector<GraphParticlePrototype> entries;
};
struct GraphParticleStream final {
  Uuid id; // stable expanded node-instance UUID, never collection position
  ParticleIntent settings;
  GraphGeometryPtr geometry;
  GraphPrototypeCollectionPtr prototypes;
  std::function<void(Particle&, std::uint64_t)> initialize;
};
struct GraphParticleRecipe final {
  GraphParticleStage stage{GraphParticleStage::emission};
  ParticleIntent settings;
  std::vector<GraphParticleStream> streams;
  // Current-scene-time appearance, applied to a disposable render copy only.
  std::function<void(Particle&, double)> appearance;
};
// A typed, immutable per-particle expression. Availability propagates through
// ordinary math; an expression can never be evaluated as a scene scalar.
struct GraphParticleField final {
  GraphParticleAvailability availability{GraphParticleAvailability::birth};
  enum class Type { number, integer, vector3 } type{Type::number};
  std::function<std::optional<GraphValue>(const Particle&, double)> sample;
  std::size_t depth{1};
  std::size_t work{1};
};
struct GraphParticleRecipeResult final {
  bool present{}; // includes invalid Particle Outputs: do not fall back silently
  GraphParticleRecipePtr recipe;
  std::string diagnostic;
};
// `sampled` already includes animation at this exact fixed frame. Geometry and
// prototype appearance preparation stay with the caller's shared source sampler.
[[nodiscard]] GraphParticleRecipeResult evaluate_graph_particle_recipe(
    const Document& sampled, const Uuid& owner, double frame,
    const Document* authored = nullptr, GraphEvaluationCache* cache = nullptr);
[[nodiscard]] const NativeGraphNodeType* graph_particle_type(PropertyGraphNodeKind);
[[nodiscard]] bool configure_graph_particle(PropertyGraphNode&, std::string_view);
[[nodiscard]] bool valid_graph_particle(const PropertyGraphNode&);
[[nodiscard]] bool valid_graph_particle_value(const PropertyGraphNode&, std::string_view, const AnimationValue&);
[[nodiscard]] std::string_view graph_particle_input_label(PropertyGraphNodeKind, std::size_t);
[[nodiscard]] std::string_view graph_particle_input_type(const PropertyGraphNode&, std::size_t);
[[nodiscard]] std::string_view graph_particle_output_type(const PropertyGraphNode&);
[[nodiscard]] std::optional<GraphValue> graph_particle_default_input(const PropertyGraphNode&, std::size_t);
[[nodiscard]] std::optional<GraphValue> evaluate_graph_particle_node(
    const Document&, const Uuid& owner, const PropertyGraphNode&,
    const std::vector<GraphValue>&, std::string& error);
[[nodiscard]] std::optional<GraphValue> graph_particle_field_operation(
    const PropertyGraphNode&, const std::vector<GraphValue>&, double seconds, std::string& error);
[[nodiscard]] bool graph_particle_dependency_error(const Document&, const Uuid& owner,
    const NodeGraphTag&, std::string& error);
[[nodiscard]] NodeGraphTag particle_starter_graph(const ParticleIntent&);
} // namespace vecto::core
