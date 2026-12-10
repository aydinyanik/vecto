#pragma once
#include "vecto/core/document.hpp"
#include "vecto/core/particle_components.hpp"
#include "vecto/core/document_intents.hpp"

namespace vecto::core {
inline bool particle_vector_source(const Document& doc, const Uuid& id) {
  if (const auto* group = doc.find_group(id)) return !group->camera && !group->composition && !group->recording;
  return doc.find_primitive(id) || doc.find_path(id) || doc.find_text(id) ||
      doc.find_boolean(id) || doc.find_blend(id) || doc.find_bend(id) || doc.find_generate_modifier(id) || doc.find_instance(id);
}
inline bool particle_descendant(const Document& doc, Uuid node, const Uuid& parent) {
  while (const auto next = doc.parent_of(node)) {
    if (*next == parent) return true;
    node = *next;
  }
  return false;
}
inline std::optional<Uuid> particle_component_identity(std::string_view property, std::string_view prefix) {
  if (!property.starts_with(prefix)) return std::nullopt;
  const auto tail = property.substr(prefix.size());
  if (tail.size() < 38 || tail[36] != '.' || !is_uuid_v7(tail.substr(0, 36))) return std::nullopt;
  return Uuid{std::string(tail.substr(0, 36))};
}
inline bool particle_candidate(const Document& doc, const ParticleIntent& particles, const Uuid& id) {
  const auto* group = particles.prototypes ? doc.find_group(*particles.prototypes) : nullptr;
  return group && std::ranges::find(group->children, id) != group->children.end() && particle_vector_source(doc, id);
}
inline bool particle_property_available(const Document& doc, const GenerateModifierIntent& generate, std::string_view property) {
  if (generate.kind != GenerateModifierKind::particle_system) return false;
  if (property.starts_with("particle.burst.")) {
    if (property == "particle.burst.add") return true;
    const auto id = particle_component_identity(property, "particle.burst.");
    return id && std::ranges::find(generate.particles.bursts, *id, &ParticleBurst::id) != generate.particles.bursts.end();
  }
  if (property.starts_with("particle.prototype.")) {
    const auto id = particle_component_identity(property, "particle.prototype.");
    return id && (particle_candidate(doc, generate.particles, *id) ||
        std::ranges::find(generate.particles.prototype_bindings, *id, &ParticlePrototypeBinding::prototype) != generate.particles.prototype_bindings.end());
  }
  if (property.starts_with("particle.emitter.")) {
    if (property == "particle.emitter.add") return true;
    const auto id = particle_component_identity(property, "particle.emitter.");
    return id && std::ranges::find(generate.particles.emitters, *id) != generate.particles.emitters.end();
  }
  return true;
}
// Missing UUIDs survive deletion for deterministic diagnostics and undo. New role
// assignments require availability; existing references remain authored intent.
inline bool valid_particle_references(const Document& doc, const GenerateModifierIntent& generate,
                                     const GenerateModifierIntent* previous = nullptr) {
  const auto& p = generate.particles;
  const auto valid_source = [&](const Uuid& id, bool newly_assigned) {
    if (id == generate.id) return false;
    if (!doc.contains_node(id)) return !newly_assigned;
    return particle_vector_source(doc, id) && doc.owning_artboard(id) == doc.owning_artboard(generate.id);
  };
  for (const auto& emitter : p.emitters)
    if (!valid_source(emitter, previous && std::ranges::find(previous->particles.emitters, emitter) == previous->particles.emitters.end())) return false;
  if (p.prototypes) {
    const bool added = previous && p.prototypes != previous->particles.prototypes;
    if (!valid_source(*p.prototypes, added) || (doc.contains_node(*p.prototypes) && !doc.find_group(*p.prototypes))) return false;
  }
  for (const auto& binding : p.prototype_bindings) {
    const auto old = previous ? std::ranges::find(previous->particles.prototype_bindings, binding.prototype, &ParticlePrototypeBinding::prototype)
                              : p.prototype_bindings.end();
    if (binding.collision_proxy) {
      const bool added = previous && (old == previous->particles.prototype_bindings.end() || old->collision_proxy != binding.collision_proxy);
      if (!valid_source(*binding.collision_proxy, added)) return false;
      if (doc.contains_node(*binding.collision_proxy) && !particle_descendant(doc, *binding.collision_proxy, binding.prototype)) return false;
    }
  }
  return true;
}
} // namespace vecto::core
