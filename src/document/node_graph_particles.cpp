#include "vecto/core/graph_particles.hpp"
#include "vecto/core/node_graph_primitives.hpp"
#include <algorithm>
#include <cmath>
#include "vecto/core/property_graph_node_kind.hpp"

namespace vecto::core {
namespace {
using K = PropertyGraphNodeKind;
bool belongs(K kind, std::string_view field) {
  if (kind == K::simulate_particles) return field == "dimension" || field == "count_limit";
  if (kind == K::instance_particles) return field == "orientation";
  const bool emission = field == "rate" || field == "start_frame" || field == "end_frame" ||
      field == "region" || field == "direction" || field == "side" || field == "direction_space" ||
      field.starts_with("direction_") || field == "seed";
  return kind == K::emit_particles ? emission : kind == K::initialize_particles &&
      !emission && field != "dimension" && field != "count_limit" && field != "orientation";
}
const std::vector<NativeGraphNodeType>& types() {
  static const auto result = [] {
    std::vector<NativeGraphNodeType> all;
    const ParticleIntent defaults;
    for (const auto kind : {K::emit_particles, K::collect_emitters, K::particle_prototypes,
        K::initialize_particles, K::simulate_particles, K::particle_attribute, K::instance_particles}) {
      const auto* info = graph_node_type(kind);
      NativeGraphNodeType type{std::string(info->id), std::string(info->label), {}};
#define VECTO_PARTICLE_NUMBER(M, L, LOW, HIGH, D, I) \
      if (belongs(kind, #M)) type.properties.push_back({"particles." #M, L, \
          I ? AnimationValue{std::int64_t(defaults.M)} : AnimationValue{defaults.M}, {}, LOW, HIGH, I ? 1. : .1});
#include "vecto/core/particle_numbers.inc"
#undef VECTO_PARTICLE_NUMBER
#define VECTO_PARTICLE_CHOICE(M, L, T, D, ...) \
      if (belongs(kind, #M)) { \
        std::string choices; \
        for (const auto name : kParticle_##M) { if (!choices.empty()) choices += '|'; choices += name; } \
        type.properties.push_back({"particles." #M, L, std::string(particle_##M##_name(defaults.M)), choices}); \
      }
#include "vecto/core/particle_choices.inc"
#undef VECTO_PARTICLE_CHOICE
      if (kind == K::emit_particles) {
        type.properties.push_back({"particles.emission_enabled", "Emission Enabled", defaults.emission_enabled});
        type.properties.push_back({"burst.enabled", "Burst Enabled", false});
        type.properties.push_back({"burst.frame", "Burst Frame", 0., {}, -1000000, 1000000, 1});
        type.properties.push_back({"burst.count", "Burst Count", std::int64_t{100}, {}, 0, 10000000, 1});
      }
      if (kind == K::particle_prototypes) {
        type.properties.push_back({"prototype.weight", "Weight", 1., {}, 0, 1000000, .1});
        type.properties.push_back({"prototype.use_color", "Explicit Color", false});
        type.properties.push_back({"prototype.color", "Color", Color{76, 141, 255, 255}});
      }
      if (kind == K::particle_attribute) {
        type.properties.push_back({"attribute.stage", "Availability", std::string{"post_step"}, "birth|pre_step|post_step"});
        type.properties.push_back({"attribute.value", "Attribute", std::string{"age"}, "id|age|normalized_age|position|velocity|speed"});
      }
      if (kind == K::instance_particles) {
        type.properties.push_back({"appearance.scale", "Scale Multiplier", 1., {}, 0, 10000, .1});
        type.properties.push_back({"appearance.opacity", "Opacity Multiplier", 1., {}, 0, 1, .01});
        type.properties.push_back({"appearance.rotation", "Rotation Offset", 0., {}, -1000000, 1000000, 1});
      }
      all.push_back(std::move(type));
    }
    return all;
  }();
  return result;
}
bool valid_value(const NativeGraphProperty& spec, const AnimationValue& value) {
  if (spec.initial.index() != value.index() || !finite_animation_value(value)) return false;
  if (const auto* n = std::get_if<double>(&value)) return *n >= spec.minimum && *n <= spec.maximum;
  if (const auto* n = std::get_if<std::int64_t>(&value)) return *n >= spec.minimum && *n <= spec.maximum;
  if (const auto* text = std::get_if<std::string>(&value))
    return !text->empty() && text->find('|') == std::string::npos &&
        ("|" + spec.choices + "|").find("|" + *text + "|") != std::string::npos;
  if (const auto* color = std::get_if<Color>(&value)) return valid_color(*color);
  return true;
}
}
const NativeGraphNodeType* graph_particle_type(K kind) {
  if (!graph_is_particle(kind)) return nullptr;
  const auto& all = types();
  const auto at = std::ranges::find(all, graph_node_type(kind)->id, &NativeGraphNodeType::id);
  return at == all.end() ? nullptr : &*at;
}
std::string_view graph_particle_input_label(K kind, std::size_t port) {
  if (kind == K::emit_particles) return port == 0 ? "Geometry" : "Direction";
  if (kind == K::particle_prototypes) return port == 0 ? "Geometry" : "Collection (optional)";
  if (kind == K::collect_emitters) return port == 0 ? "Emitters A" : "Emitters B";
  return port == 0 ? "Particles" : "Artwork (optional)";
}
std::string_view graph_particle_input_type(const PropertyGraphNode& node, std::size_t port) {
  if (port >= graph_native_input_count(node.kind)) return {};
  if (node.kind == K::emit_particles) return port == 0 ? "Geometry" : "Vector3";
  if (node.kind == K::particle_prototypes) return port == 0 ? "Geometry" : "Prototypes";
  if (port == 1 && (node.kind == K::initialize_particles || node.kind == K::instance_particles)) return "Geometry / Prototypes";
  return "Particles";
}
std::string_view graph_particle_output_type(const PropertyGraphNode& node) {
  if (node.kind == K::particle_prototypes) return "Prototypes";
  if (node.kind == K::particle_attribute) {
    const auto port = graph_native_property_index(node, "attribute.value");
    const auto* value = port < node.native_values.size() ? std::get_if<std::string>(&node.native_values[port]) : nullptr;
    if (value && (*value == "position" || *value == "velocity")) return "Vector3";
    return value && *value == "id" ? "Integer" : "Number";
  }
  return "Particles";
}
bool configure_graph_particle(PropertyGraphNode& node, std::string_view id) {
  const auto at = std::ranges::find(kGraphNodeTypes, id, &GraphNodeType::id);
  const auto* type = at != kGraphNodeTypes.end() ? graph_particle_type(at->kind) : nullptr;
  if (!type) return false;
  node.kind = at->kind; node.native_type = id;
  node.native_values.clear(); node.input_properties.clear(); node.input_outputs.clear();
  for (std::size_t port = 0; port < graph_native_input_count(node.kind); ++port)
    node.input_properties.push_back("resource." + std::to_string(port));
  for (const auto& spec : type->properties) {
    node.input_properties.push_back(spec.id); node.native_values.push_back(spec.initial);
  }
  node.inputs.assign(std::max(std::size_t{5}, node.input_properties.size()), {});
  return true;
}
bool valid_graph_particle_value(const PropertyGraphNode& node, std::string_view field, const AnimationValue& value) {
  const auto* type = graph_particle_type(node.kind);
  if (!type) return false;
  const auto at = std::ranges::find(type->properties, field, &NativeGraphProperty::id);
  return at != type->properties.end() && valid_value(*at, value);
}
bool valid_graph_particle(const PropertyGraphNode& node) {
  const auto* type = graph_particle_type(node.kind);
  const auto count = graph_native_input_count(node.kind);
  if (!type || node.native_type != type->id || node.native_values.size() != type->properties.size() ||
      node.input_properties.size() != count + type->properties.size()) return false;
  for (std::size_t i = 0; i < count; ++i)
    if (node.input_properties[i] != "resource." + std::to_string(i)) return false;
  for (std::size_t i = 0; i < type->properties.size(); ++i)
    if (node.input_properties[count + i] != type->properties[i].id || !valid_value(type->properties[i], node.native_values[i])) return false;
  return true;
}
std::optional<GraphValue> graph_particle_default_input(const PropertyGraphNode& node, std::size_t port) {
  if (port != 1) return {};
  if (node.kind == K::emit_particles) {
    const auto component = [&](std::string_view field) {
      const auto index = graph_native_property_index(node, field);
      return std::get<double>(node.native_values[index]);
    };
    return SpatialPoint{component("particles.direction_x"), component("particles.direction_y"), component("particles.direction_z")};
  }
  if (node.kind == K::initialize_particles || node.kind == K::instance_particles || node.kind == K::particle_prototypes)
    return GraphPrototypeCollectionPtr{};
  return {};
}
NodeGraphTag particle_starter_graph(const ParticleIntent& intent) {
  NodeGraphTag graph; graph.id = make_uuid_v7(); graph.name = "Particle System";
  const auto add = [&](K kind, Point position) -> PropertyGraphNode& {
    PropertyGraphNode node; node.id = make_uuid_v7(); node.kind = kind; node.position = position;
    if (graph_is_particle(kind)) (void)configure_graph_particle(node, graph_node_type(kind)->id);
    graph.nodes.push_back(std::move(node)); return graph.nodes.back();
  };
  // Explicit geometry locators are used for wrapped sources; a new empty system
  // starts entirely in the graph, with a native line and owner-styled circles.
  std::vector<Uuid> emitters;
  for (std::size_t i = 0; i < std::max(std::size_t{1}, intent.emitters.size()); ++i) {
    auto& source = add(intent.emitters.empty() ? K::primitive : K::read_animated, {0, double(i) * 420});
    if (intent.emitters.empty()) (void)configure_graph_primitive(source, "line");
    else { source.reference.absolute = true; source.reference.target = intent.emitters[i]; }
    const auto source_id = source.id;
    auto& emit = add(K::emit_particles, {310, double(i) * 420});
    emit.inputs[0] = source_id;
    emit.native_values[graph_native_property_index(emit, "particles.rate")] =
        intent.rate / double(std::max(std::size_t{1}, intent.emitters.size()));
    if (!intent.emitters.empty()) { emit.input_outputs.resize(emit.inputs.size()); emit.input_outputs[0] = std::string(kGraphGeometry); }
    emitters.push_back(emit.id);
  }
  auto combined = emitters.front();
  for (std::size_t i = 1; i < emitters.size(); ++i) {
    auto& merge = add(K::collect_emitters, {620, double(i - 1) * 180});
    merge.inputs[0] = combined; merge.inputs[1] = emitters[i]; combined = merge.id;
  }
  auto& initialize = add(K::initialize_particles, {930, 0}); initialize.inputs[0] = combined;
  const auto initialized = initialize.id;
  auto& simulate = add(K::simulate_particles, {1240, 0}); simulate.inputs[0] = initialized;
  const auto simulated = simulate.id;
  auto& instance = add(K::instance_particles, {1550, 0}); instance.inputs[0] = simulated;
  const auto instanced = instance.id;
  auto& output = add(K::output_particles, {1860, 0}); output.inputs[0] = instanced;
  return graph;
}
} // namespace vecto::core
