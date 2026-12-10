#pragma once
#include "vecto/core/node_graph_native.hpp"
#include "vecto/core/automata_intent.hpp"
#include "vecto/core/graph_geometry.hpp"
#include <algorithm>
#include <array>

namespace vecto::core {
// This first adapter accepts one explicit grouped source. Hierarchy discovery,
// source selection, Fields, appearance and reference-based layouts are not ports.
// Graph geometry is flat, so the depth settings (Position Z, Rotation X/Y, Scale Z, the
// Z layers and the Z step) that only act inside a 3D Layer are not node ports.
inline bool cloner_depth_property(std::string_view id) {
  return id.ends_with(".z") || id.ends_with(".rotation.x") || id.ends_with(".rotation.y") ||
      id.starts_with("cloner.grid.z_step.");
}
inline bool graph_cloner_property(std::string_view id) {
  if (cloner_depth_property(id)) return false;
  return id == kClonerDistribution || id.starts_with("cloner.grid.") ||
      id.starts_with("cloner.rows.") || (id.starts_with("cloner.radial.") && id != kClonerRadialAlign) ||
      id == kClonerPositionX || id == kClonerPositionY || id == kClonerRotation ||
      id == kClonerScaleX || id == kClonerScaleY;
}

// The graph Automata node adds the native Simulation settings to the Cloner layout.
inline bool graph_automata_property(std::string_view id) {
  return graph_cloner_property(id) || (id.starts_with("automata.") &&
      std::ranges::any_of(kAutomataNumbers, [&](const auto& number) { return number.id == id; }));
}

// Native bounds, integer steps and Simulation-tab choice names for one Automata setting.
inline void describe_graph_automata_property(NativeGraphProperty& property) {
  for (const auto& number : kAutomataNumbers) if (number.id == property.id) {
    property.minimum = number.minimum; property.maximum = number.maximum;
    if (number.discrete) property.step = 1;
  }
  const auto join = [&](const auto& names) {
    property.choices.clear();
    for (const auto name : names) { if (!property.choices.empty()) property.choices += '|'; property.choices += name; }
  };
  if (property.id == "automata.rule") join(kAutomataRules);
  if (property.id == "automata.neighborhood") join(kAutomataNeighborhoods);
  if (property.id == "automata.boundary") join(kAutomataBoundaries);
}

inline void order_graph_cloner_properties(NativeGraphNodeType& type) {
  // Keep the primary layout controls together ahead of per-copy transforms.
  constexpr std::array primary{kClonerDistribution, kClonerGridCountX, kClonerGridCountY,
      kClonerGridSpacingMode, kClonerGridSpacingX, kClonerGridSpacingY, kClonerGridAnchor,
      kClonerRadialPattern, kClonerRadialCount, kClonerRadialRadius, kClonerRadialLinkedRadii,
      kClonerRadialRadiusY, kClonerRadialPhase};
  std::stable_sort(type.properties.begin(), type.properties.end(), [&](const auto& a, const auto& b) {
    return std::ranges::find(primary, a.id) < std::ranges::find(primary, b.id);
  });
}

inline bool apply_graph_cloner_values(Document& document, const Uuid& owner,
    const NativeGraphNodeType& type, const std::vector<AnimationValue>& values) {
  // Apply modes first. Radius X drives linked radii, exactly as the native paired
  // control does; a retained Radius Y fallback must not overwrite it.
  for (int pass = 0; pass < 2; ++pass) for (std::size_t i = 0; i < values.size(); ++i) {
    if (std::holds_alternative<double>(values[i]) != (pass == 1)) continue;
    const auto& id = type.properties[i].id;
    if (id == kClonerRadialRadiusY && document.find_generate_modifier(owner)->cloner_radial_linked_radii) continue;
    if (!apply_graph_property_sample(document, {{}, owner, id, values[i]})) return false;
  }
  return true;
}

} // namespace vecto::core
