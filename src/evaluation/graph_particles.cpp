#include "vecto/core/graph_particles.hpp"
#include "vecto/core/graph_geometry.hpp"
#include "vecto/core/node_graph_groups.hpp"
#include "vecto/core/node_graph_loops.hpp"
#include <algorithm>
#include <cmath>
#include <numbers>
#include <stdexcept>
#include <unordered_set>
#include "vecto/core/property_graph_node_kind.hpp"

namespace vecto::core {
namespace {
using K = PropertyGraphNodeKind;
double number(const GraphValue& value) {
  if (const auto* n = std::get_if<double>(&value)) return *n;
  if (const auto* n = std::get_if<std::int64_t>(&value)) return double(*n);
  return 0;
}
bool apply_setting(ParticleIntent& intent, std::string_view field, const GraphValue& value) {
#define VECTO_PARTICLE_NUMBER(M, L, LOW, HIGH, D, I) \
  if (field == "particles." #M) { intent.M = number(value); return true; }
#include "vecto/core/particle_numbers.inc"
#undef VECTO_PARTICLE_NUMBER
#define VECTO_PARTICLE_CHOICE(M, L, T, D, ...) \
  if (field == "particles." #M) { const auto parsed = parse_particle_##M(std::get<std::string>(value)); \
    if (!parsed) { return false; } intent.M = *parsed; return true; }
#include "vecto/core/particle_choices.inc"
#undef VECTO_PARTICLE_CHOICE
  if (field == "particles.emission_enabled") { intent.emission_enabled = std::get<bool>(value); return true; }
  return false;
}
GraphPrototypeCollectionPtr prototypes(const GraphValue& value, const Uuid& id) {
  if (const auto* collection = std::get_if<GraphPrototypeCollectionPtr>(&value)) return *collection;
  if (const auto* geometry = std::get_if<GraphGeometryPtr>(&value); geometry && *geometry) {
    auto collection = std::make_shared<GraphPrototypeCollection>();
    collection->entries.push_back({id, *geometry, {}, 1}); return collection;
  }
  return {};
}
double speed(const Particle& particle) {
  const auto& v = particle.velocity; return std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
}
GraphParticleFieldPtr attribute(std::string_view name, GraphParticleAvailability availability) {
  auto field = std::make_shared<GraphParticleField>(); field->availability = availability;
  field->type = name == "id" ? GraphParticleField::Type::integer :
      name == "position" || name == "velocity" ? GraphParticleField::Type::vector3 : GraphParticleField::Type::number;
  field->sample = [name = std::string(name)](const Particle& particle, double time) -> std::optional<GraphValue> {
    if (name == "id") {
      // Includes the expanded emitter identity, unlike a packed index/ordinal.
      std::uint64_t hash = particle.id.origin ? particle.id.origin->graph_prefix : 1469598103934665603ULL;
      hash ^= particle.id.ordinal; hash *= 1099511628211ULL;
      return std::int64_t(hash & 0x7fffffffffffffffULL);
    }
    if (name == "position") return particle.position;
    if (name == "velocity") return particle.velocity;
    if (name == "speed") return speed(particle);
    const auto age = std::max(0., time - particle.birth_time);
    return name == "normalized_age" ? std::clamp(age / std::max(particle.lifetime, .0001), 0., 1.) : age;
  };
  return field;
}
bool birth_field(std::string_view field) {
  return field == "particles.lifetime" || field == "particles.speed" || field == "particles.size" ||
      field == "particles.opacity" || field == "particles.rotation" || field == "particles.spin";
}
void apply_birth(Particle& particle, std::string_view field, double value) {
  if (field == "particles.lifetime") particle.lifetime = value;
  if (field == "particles.size") particle.initial_scale = particle.scale = value;
  if (field == "particles.opacity") particle.opacity = value;
  if (field == "particles.rotation") particle.rotation = value * std::numbers::pi / 180.;
  if (field == "particles.spin") particle.angular_velocity = value * std::numbers::pi / 180.;
  if (field == "particles.speed") {
    const auto old = speed(particle);
    if (old > 0) { particle.velocity.x *= value / old; particle.velocity.y *= value / old; particle.velocity.z *= value / old; }
  }
}
bool scalar_value(const GraphValue& value, const NativeGraphProperty& spec) {
  AnimationValue converted;
  bool convertible{};
  std::visit([&](const auto& v) {
    if constexpr (std::is_constructible_v<AnimationValue, decltype(v)>) { converted = v; convertible = true; }
  }, value);
  if (!convertible || converted.index() != spec.initial.index() || !finite_animation_value(converted)) return false;
  if (const auto* n = std::get_if<double>(&converted)) return *n >= spec.minimum && *n <= spec.maximum;
  if (const auto* n = std::get_if<std::int64_t>(&converted)) return *n >= spec.minimum && *n <= spec.maximum;
  if (const auto* text = std::get_if<std::string>(&converted))
    return text->find('|') == std::string::npos && ("|" + spec.choices + "|").find("|" + *text + "|") != std::string::npos;
  return true;
}
}
std::optional<GraphValue> evaluate_graph_particle_node(const Document& document, const Uuid& owner,
    const PropertyGraphNode& node, const std::vector<GraphValue>& args, std::string& error) {
  const auto fail = [&](std::string text) -> std::optional<GraphValue> { error = std::move(text); return {}; };
  const auto* generator = document.find_generate_modifier(owner);
  if (!generator || generator->kind != GenerateModifierKind::particle_system)
    return fail("Particle nodes require a Particle System owner. Use Create Particle System.");
  const auto* type = graph_particle_type(node.kind);
  const auto count = graph_native_input_count(node.kind);
  if (!type || args.size() != count + type->properties.size()) return fail("Particle node input is unavailable.");
  for (std::size_t port = 0; port < count; ++port)
    if (std::holds_alternative<GraphParticleFieldPtr>(args[port]))
      return fail("Particle stage violation: scene resources and emission directions cannot consume per-particle attributes.");
  for (std::size_t i = 0; i < type->properties.size(); ++i) {
    const auto& value = args[count + i]; const auto& spec = type->properties[i];
    if (const auto* field = std::get_if<GraphParticleFieldPtr>(&value)) {
      if (!*field || (*field)->type != GraphParticleField::Type::number ||
          (!(node.kind == K::initialize_particles && birth_field(spec.id) && (*field)->availability == GraphParticleAvailability::birth) &&
           !(node.kind == K::instance_particles && spec.id.starts_with("appearance.") && (*field)->availability == GraphParticleAvailability::post_step)))
        return fail("Particle stage violation: this input cannot consume that attribute availability/type.");
    } else if (!scalar_value(value, spec)) return fail(spec.label + " has an incompatible type or out-of-range value.");
  }
  const auto value = [&](std::string_view field) -> const GraphValue& {
    return args[count + graph_native_property_index(node, field)];
  };
  if (node.kind == K::particle_attribute) {
    const auto& stage = std::get<std::string>(value("attribute.stage"));
    return GraphValue{attribute(std::get<std::string>(value("attribute.value")), stage == "birth" ?
        GraphParticleAvailability::birth : stage == "pre_step" ? GraphParticleAvailability::pre_step : GraphParticleAvailability::post_step)};
  }
  if (node.kind == K::particle_prototypes) {
    const auto* geometry = std::get_if<GraphGeometryPtr>(&args[0]);
    const auto* input = std::get_if<GraphPrototypeCollectionPtr>(&args[1]);
    if (!geometry || !*geometry || !input) return fail("Prototype Collection requires Geometry and an optional Prototype Collection.");
    auto collection = std::make_shared<GraphPrototypeCollection>();
    if (*input) collection->entries = (*input)->entries;
    if (collection->entries.size() >= 4096) return fail("Prototype Collection exceeds the 4096 prototype budget.");
    if (std::ranges::any_of(collection->entries, [&](const auto& item) { return item.id == node.id; })) return fail("Duplicate prototype identity.");
    collection->entries.push_back({node.id, *geometry, std::get<bool>(value("prototype.use_color")) ?
        std::optional{std::get<Color>(value("prototype.color"))} : std::nullopt, number(value("prototype.weight"))});
    return GraphValue{GraphPrototypeCollectionPtr{collection}};
  }
  auto recipe = std::make_shared<GraphParticleRecipe>(); recipe->settings = generator->particles;
  if (node.kind == K::emit_particles) {
    const auto* geometry = std::get_if<GraphGeometryPtr>(&args[0]);
    const auto* direction = std::get_if<SpatialPoint>(&args[1]);
    if (!geometry || !*geometry || !direction) return fail("Emit from Shape requires Geometry and a Vector3 direction.");
    recipe->streams.push_back({node.id, generator->particles, *geometry, {}, {}});
  } else {
    const auto* source = std::get_if<GraphParticleRecipePtr>(&args[0]);
    if (!source || !*source) return fail("Connect a typed particle recipe.");
    *recipe = **source;
  }
  if (node.kind == K::collect_emitters) {
    const auto* source = std::get_if<GraphParticleRecipePtr>(&args[1]);
    if (!source || !*source || recipe->stage > GraphParticleStage::initialized || (*source)->stage > GraphParticleStage::initialized)
      return fail("Particle stage violation: merge emitter recipes before Simulate Particles.");
    if (recipe->streams.size() + (*source)->streams.size() > 256) return fail("Emitter Collection exceeds the 256 stream budget.");
    for (const auto& stream : (*source)->streams) {
      if (std::ranges::any_of(recipe->streams, [&](const auto& entry) { return entry.id == stream.id; }))
        return fail("Emitter Collection contains the same birth stream twice. Duplicate the Emit node for an independent stream.");
      recipe->streams.push_back(stream);
    }
    recipe->stage = std::min(recipe->stage, (*source)->stage);
    return GraphValue{GraphParticleRecipePtr{recipe}};
  }
  if ((node.kind == K::initialize_particles && recipe->stage > GraphParticleStage::initialized) ||
      (node.kind == K::simulate_particles && recipe->stage != GraphParticleStage::initialized) ||
      (node.kind == K::instance_particles && recipe->stage != GraphParticleStage::simulated))
    return fail("Particle stage violation: use Emit → Initialize → Simulate → Instance → Particle Output.");
  GraphPrototypeCollectionPtr artwork;
  if (node.kind == K::initialize_particles || node.kind == K::instance_particles) {
    artwork = prototypes(args[1], node.id);
    if (!artwork && !std::holds_alternative<GraphPrototypeCollectionPtr>(args[1]))
      return fail("Artwork requires Geometry or a Prototype Collection.");
  }
  for (std::size_t i = 0; i < type->properties.size(); ++i) {
    const auto& spec = type->properties[i]; const auto& input = args[count + i];
    if (std::holds_alternative<GraphParticleFieldPtr>(input)) continue;
    if (node.kind == K::simulate_particles || node.kind == K::instance_particles) (void)apply_setting(recipe->settings, spec.id, input);
    for (auto& stream : recipe->streams) (void)apply_setting(stream.settings, spec.id, input);
  }
  if (node.kind == K::emit_particles) {
    auto& settings = recipe->streams.front().settings;
    if (graph_input(node, 1)) {
      const auto direction = std::get<SpatialPoint>(args[1]);
      if (!std::isfinite(direction.x) || !std::isfinite(direction.y) || !std::isfinite(direction.z)) return fail("Direction must be finite.");
      settings.direction_x = direction.x; settings.direction_y = direction.y; settings.direction_z = direction.z;
    }
    if (std::get<bool>(value("burst.enabled"))) settings.bursts.push_back({node.id, number(value("burst.frame")), number(value("burst.count")), true});
  }
  for (auto& stream : recipe->streams) {
    if (artwork) stream.prototypes = artwork;
    if (!valid_particle_intent(stream.settings)) return fail("Particle recipe settings are invalid.");
  }
  if (node.kind == K::initialize_particles) {
    recipe->stage = GraphParticleStage::initialized;
    for (auto& stream : recipe->streams) {
      std::vector<std::pair<NativeGraphProperty, GraphParticleFieldPtr>> fields;
      for (std::size_t i = 0; i < type->properties.size(); ++i)
        if (const auto* field = std::get_if<GraphParticleFieldPtr>(&args[count + i])) fields.emplace_back(type->properties[i], *field);
      if (!fields.empty()) stream.initialize = [previous = stream.initialize, fields](Particle& particle, std::uint64_t ordinal) {
        if (previous) previous(particle, ordinal);
        const auto birth = particle; // all sibling inputs see the same birth state
        for (const auto& [spec, field] : fields) {
          const auto sampled = field->sample(birth, birth.birth_time);
          if (!sampled || !scalar_value(*sampled, spec))
            throw std::runtime_error("Particle birth attribute is unavailable or outside the range of " + spec.label);
          apply_birth(particle, spec.id, number(*sampled));
        }
      };
    }
  }
  if (node.kind == K::simulate_particles) {
    const auto* physics = document.physics.rigid_body(owner);
    if (physics && physics->enabled && recipe->settings.dimension == ParticleDimension::spatial)
      return fail("Box2D Particle Physics supports 2D systems only.");
    recipe->stage = GraphParticleStage::simulated;
  }
  if (node.kind == K::instance_particles) {
    const auto* physics = document.physics.rigid_body(owner);
    if (physics && physics->enabled && recipe->settings.orientation != ParticleOrientation::world)
      return fail("Physical particle artwork must remain aligned to its solved pose.");
    if (recipe->settings.orientation == ParticleOrientation::camera && recipe->settings.dimension != ParticleDimension::spatial)
      return fail("Camera-facing particles require a 3D Particle System.");
    if (physics && physics->enabled &&
        (!std::holds_alternative<double>(value("appearance.scale")) || number(value("appearance.scale")) != 1 ||
         !std::holds_alternative<double>(value("appearance.rotation")) || number(value("appearance.rotation")) != 0))
      return fail("Physical particle size and rotation must be initialized before simulation; use Size over Life for collider-safe growth.");
    recipe->stage = GraphParticleStage::instanced;
    const auto scale = value("appearance.scale"), opacity = value("appearance.opacity"), rotation = value("appearance.rotation");
    recipe->appearance = [scale, opacity, rotation](Particle& particle, double time) {
      const auto state = particle;
      const auto sample = [&](const GraphValue& value, double fallback, double low, double high) {
        auto sampled = std::optional<GraphValue>{value};
        if (const auto* field = std::get_if<GraphParticleFieldPtr>(&value)) sampled = (*field)->sample(state, time);
        const auto* n = sampled ? std::get_if<double>(&*sampled) : nullptr;
        return n && std::isfinite(*n) ? std::clamp(*n, low, high) : fallback;
      };
      particle.scale *= sample(scale, 1, 0, 10000);
      particle.opacity *= sample(opacity, 1, 0, 1);
      particle.rotation += sample(rotation, 0, -1000000, 1000000) * std::numbers::pi / 180.;
    };
  }
  return GraphValue{GraphParticleRecipePtr{recipe}};
}
std::optional<GraphValue> graph_particle_field_operation(const PropertyGraphNode& node,
    const std::vector<GraphValue>& args, double seconds, std::string& error) {
  auto field = std::make_shared<GraphParticleField>();
  std::optional<GraphParticleAvailability> availability;
  std::vector<GraphValue> test; test.reserve(args.size());
  for (const auto& value : args) {
    if (const auto* input = std::get_if<GraphParticleFieldPtr>(&value); input && *input) {
      if (availability && *availability != (*input)->availability) { error = "Particle stage violation: mixed attribute availability."; return {}; }
      if ((*input)->work > kGraphLoopWork - field->work) {
        error = "Particle attribute expression exceeds its 1000000-operation budget.";
        return {};
      }
      field->work += (*input)->work;
      availability = (*input)->availability; field->depth = std::max(field->depth, (*input)->depth + 1);
      test.push_back((*input)->type == GraphParticleField::Type::vector3 ? GraphValue{SpatialPoint{1, 1, 1}} :
          (*input)->type == GraphParticleField::Type::integer ? GraphValue{std::int64_t{1}} : GraphValue{1.});
    } else test.push_back(value);
  }
  if (!availability || field->depth > 64) { error = "Particle attribute expression exceeds its 64-node depth budget."; return {}; }
  const auto output = graph_operation(node, test, seconds, error);
  // Division/domain errors depend on the actual particle; retain the typed numeric
  // expression and validate its sampled result at the birth/appearance boundary.
  if (!output && !error.empty()) return {};
  if (output && std::holds_alternative<SpatialPoint>(*output)) field->type = GraphParticleField::Type::vector3;
  else if (output && std::holds_alternative<std::int64_t>(*output)) field->type = GraphParticleField::Type::integer;
  else if (!output || !std::holds_alternative<double>(*output)) { error = "This operation is unavailable for per-particle attributes."; return {}; }
  field->availability = *availability;
  field->sample = [node, args, seconds](const Particle& particle, double time) -> std::optional<GraphValue> {
    std::vector<GraphValue> values; values.reserve(args.size());
    for (const auto& value : args) {
      if (const auto* input = std::get_if<GraphParticleFieldPtr>(&value)) {
        const auto sample = (*input)->sample(particle, time); if (!sample) return {}; values.push_back(*sample);
      } else values.push_back(value);
    }
    std::string error; return graph_operation(node, values, seconds, error);
  };
  return GraphValue{GraphParticleFieldPtr{field}};
}
bool graph_particle_dependency_error(const Document& document, const Uuid& owner,
    const NodeGraphTag& graph, std::string& error) {
  if (std::ranges::none_of(graph.nodes, [](const auto& node) { return node.kind == K::output_particles; })) return false;
  for (const auto& node : graph.nodes) if (graph_has_reference(node.kind)) {
    const auto target = resolve_graph_reference(document, owner, node.reference);
    if (!target) continue;
    const bool geometry = std::ranges::any_of(graph.nodes, [&](const auto& consumer) {
      for (std::size_t i = 0; i < consumer.inputs.size(); ++i)
        if (consumer.inputs[i] == node.id && graph_input_output(consumer, i) == kGraphGeometry) return true;
      return false;
    });
    if (!geometry) continue;
    std::unordered_set<Uuid> seen;
    const auto recursive = [&](auto&& self, const Uuid& id) -> bool {
      if (!seen.insert(id).second) return false;
      if (id == owner) return true;
      if (const auto* generate = document.find_generate_modifier(id)) {
        if (generate->kind == GenerateModifierKind::particle_system) return true;
        for (const auto& source : {generate->cloner_area_reference, generate->cloner_path_reference, generate->cloner_point_cloud_reference})
          if (source && self(self, *source)) return true;
      }
      if (const auto* instance = document.find_instance(id); instance && self(self, instance->source)) return true;
      if (const auto* blend = document.find_blend(id))
        for (const auto& source : {blend->source_a, blend->source_b}) if (source && self(self, *source)) return true;
      if (const auto* object = document.object_of(id)) {
        for (const auto& child : object->children) if (self(self, child)) return true;
        for (const auto& attached : object->node_graphs) if (attached.enabled) {
          const auto expanded = expand_node_graph(document, {id, attached.id}, attached);
          for (const auto& query : expanded.graph.nodes) if (graph_has_target(query.kind))
            if (const auto source = resolve_graph_reference(document, id, query.reference); source && self(self, *source)) return true;
        }
      }
      return false;
    };
    if (recursive(recursive, *target)) {
      error = "Cycle detected: particle emission/prototypes cannot capture a branch containing a particle simulation output."; return true;
    }
  }
  return false;
}
GraphParticleRecipeResult evaluate_graph_particle_recipe(const Document& sampled, const Uuid& owner,
    double frame, const Document* authored, GraphEvaluationCache* cache) {
  GraphParticleRecipeResult result;
  const auto* object = sampled.object_of(owner); if (!object) return result;
  for (const auto& graph : object->node_graphs) if (graph.enabled) {
    const auto expanded = expand_node_graph(sampled, {owner, graph.id}, graph);
    if (std::ranges::any_of(expanded.graph.nodes, [](const auto& node) { return node.kind == K::output_particles; })) result.present = true;
  }
  if (!result.present) return result;
  const auto evaluated = evaluate_node_graphs(sampled, frame, authored, cache);
  if (const auto at = evaluated.particles.find(owner.text()); at != evaluated.particles.end()) result.recipe = at->second;
  for (const auto& diagnostic : evaluated.diagnostics) if (diagnostic.graph.owner == owner) {
    if (!result.diagnostic.empty()) result.diagnostic += '\n';
    result.diagnostic += diagnostic.message;
  }
  if (!result.recipe && result.diagnostic.empty()) result.diagnostic = "Particle Output is unavailable.";
  return result;
}
} // namespace vecto::core
