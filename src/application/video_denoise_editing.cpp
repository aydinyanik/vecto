#include "vecto/core/editor_core.hpp"
#include "vecto/core/effect_commands.hpp"
#include <algorithm>
namespace vecto::core {
ActionResult EffectCommands::pair_video_denoise(const std::vector<EffectSelection>& effects) {
  return editor_.structural_action("Pair Video Denoise with Delta Keyer", [&] {
    if (effects.empty()) return false;
    auto candidate = editor_.session_.document;
    bool added{};
    std::vector<EffectSelection> visited;
    for (const auto& selection : effects) {
      if (std::ranges::find(visited, selection) != visited.end()) continue;
      visited.push_back(selection);
      const auto* entries = candidate.effects.effect_entries(selection.definition, selection.effect);
      if (!entries) return false;
      const auto target = std::ranges::find(*entries, selection.effect, &EffectEntry::id);
      if (target == entries->end() || target->type != EffectType::video_denoise) return false;
      const auto group = target->group;
      const auto next = std::find_if(target + 1, entries->end(), [&](const auto& e) { return e.enabled && e.group == group; });
      if (next != entries->end() && next->type == EffectType::delta_keyer) continue;
      const auto index = static_cast<std::size_t>(target - entries->begin()) + 1;
      const auto id = candidate.effects.add_effect(selection.definition, EffectType::delta_keyer, index);
      if (id.empty()) return false;
      if (group && !candidate.effects.set_effect_properties({{selection.definition,id}},
          {.group = std::optional<std::optional<Uuid>>{std::in_place,group}})) return false;
      added = true;
    }
    if (!added) return false;
    editor_.session_.document = std::move(candidate);
    return true;
  });
}
} // namespace vecto::core
