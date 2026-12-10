#include "vecto/core/creation_commands.hpp"
#include "vecto/core/editor_core.hpp"
#include <algorithm>
#include <utility>
#include <vector>

namespace vecto::core {
// Shape Particles + menu (particles-3d.md 4.2): one Condition testing `property` per system of
// the selected Emitters, placed after the first of them, becomes their spawn Condition and
// is selected so its Value can be set next. One undo step.
ActionResult CreationCommands::create_spawn_condition(Particle3DConditionProperty property) {
  const auto& document = editor_.session_.document;
  std::vector<std::pair<Uuid, std::vector<Uuid>>> systems;
  for (const auto& id : editor_.session_.selection.ordered) {
    const auto* group = document.find_group(id);
    if (!group || !group->particles_3d || !particle_3d_emitter(group->particles_3d->role)) continue;
    for (auto owner = document.parent_of(id); owner; owner = document.parent_of(*owner)) {
      if (!is_particle_3d_system(document, *owner)) continue;
      const auto found = std::ranges::find(systems, *owner, &std::pair<Uuid, std::vector<Uuid>>::first);
      (found == systems.end() ? systems.emplace_back(*owner, std::vector<Uuid>{}) : *found).second.push_back(id);
      break;
    }
  }
  if (systems.empty()) return {false, "Select one or more 3D particle Emitters"};
  const auto before = editor_.snapshot();
  auto candidate = document;
  std::vector<Uuid> created;
  for (const auto& [system, emitters] : systems) {
    const auto first = emitters.front();
    const auto parent = *candidate.parent_of(first);
    const auto* siblings = candidate.children_of(parent);
    const auto* board = candidate.owning_artboard(first);
    if (!siblings || !board) return {false, "The Emitter is not placed on an artboard"};
    const auto index = std::size_t(std::ranges::find(*siblings, first) - siblings->begin()) + 1;
    const auto id = candidate.create_group({board->id, parent, index}, {}, std::string(particle_3d_role_info(Particle3DRole::condition)->name));
    if (id.empty()) return {false, "The particle system's hierarchy is locked"};
    auto condition = *candidate.find_group(id);
    condition.particles_3d.emplace();
    condition.particles_3d->role = Particle3DRole::condition;
    condition.particles_3d->condition_property = property;
    if (property == Particle3DConditionProperty::collisions) condition.particles_3d->condition_value = 0;  // Collisions > 0.
    condition.transform.spatial.enabled = true;
    if (!candidate.replace_group(id, std::move(condition))) return {false, "Cannot create the Condition"};
    for (const auto& emitter : emitters) {
      auto group = *candidate.find_group(emitter);
      group.particles_3d->condition = id;
      if (!candidate.replace_group(emitter, std::move(group))) return {false, "Cannot pick the new Condition"};
    }
    created.push_back(id);
  }
  editor_.session_.document = std::move(candidate);
  editor_.session_.selection.ordered = created;
  editor_.session_.selection.primary = created.front();
  editor_.session_.selection.range_anchor = created.front();
  editor_.evaluate();
  editor_.push_history(created.size() == 1 ? "Create Condition" : "Create Conditions", before);
  return {true, {}};
}
}  // namespace vecto::core
