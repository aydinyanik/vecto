#include "replay_invalidation.hpp"

#include "vecto/core/effector_field_intent.hpp"
#include "vecto/core/fluid_intent.hpp"
#include "vecto/core/fx_graph.hpp"
#include "vecto/core/document_intents.hpp"
#include "vecto/core/physics.hpp"
#include "vecto/core/rope.hpp"

#include <algorithm>
#include <unordered_set>

namespace vecto::core {
namespace {

bool ancestor_or_self(const Document& document, const Uuid& ancestor, Uuid node) {
  for (std::optional<Uuid> cursor{node}; cursor; cursor = document.parent_of(*cursor))
    if (*cursor == ancestor) return true;
  return false;
}

// Inputs the dependency index does not name: physics couples its participants through the whole
// world, Halftone samples the artwork beneath it, a Sampler effector reads every appearance, and
// node graphs write anywhere.
bool coupled_across_hierarchy(const Document& document, std::span<const Uuid> roots) {
  if (document.has_node_graphs() || document_drives_fx_graphs(document)) return true;
  std::unordered_set<Uuid> participants;
  for (const auto& body : document.physics.rigid_bodies()) participants.insert(body.owner);
  for (const auto& rope : document.physics.ropes()) participants.insert(rope.owner);
  for (const auto& fluid : document.physics.fluids()) participants.insert(fluid.owner);
  const bool samplers = std::ranges::any_of(document.effectors(),
      [](const auto& effector) { return effector.kind == EffectorKind::sampler; });
  const auto coupled = [&](const Uuid& node) {
    if (participants.contains(node)) return true;
    const auto* generate = document.find_generate_modifier(node);
    return generate && (generate->kind == GenerateModifierKind::particle_system ||
        generate->kind == GenerateModifierKind::halftone || generate->kind == GenerateModifierKind::automata || (samplers && clones_child_sources(generate->kind)));
  };
  const auto subtree = [&](auto&& self, const Uuid& node) -> bool {
    if (coupled(node)) return true;
    if (const auto* children = document.children_of(node))
      for (const auto& child : *children) if (self(self, child)) return true;
    return false;
  };
  return std::ranges::any_of(roots, [&](const Uuid& root) {
    for (auto cursor = document.parent_of(root); cursor; cursor = document.parent_of(*cursor))
      if (coupled(*cursor)) return true;
    return subtree(subtree, root);
  });
}

}  // namespace

bool replay_inputs_changed(const Document& authored, const Document& sampled, const DependencyIndex& index,
                           std::uint64_t revision, std::span<const Uuid> roots) {
  if (revision == authored.mutation_revision()) return false;
  const auto changes = authored.changes_since(revision);
  if (!changes || changes->unattributed || coupled_across_hierarchy(authored, roots)) return true;
  NodeSet reached{changes->nodes};
  index.propagate(sampled, reached, [](const Uuid&) {});
  return std::ranges::any_of(reached, [&](const Uuid& node) {
    return authored.find_artboard(node) || std::ranges::any_of(roots, [&](const Uuid& root) {
      return ancestor_or_self(authored, root, node) || ancestor_or_self(authored, node, root);
    });
  });
}

}  // namespace vecto::core
