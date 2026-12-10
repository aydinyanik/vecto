#pragma once
#include "vecto/core/evaluator.hpp"
#include <algorithm>

namespace vecto::core {
inline bool material_transport_membership_changed(const Document& document, const DrawItem& item) {
  if (std::ranges::none_of(item.modifiers, [&](const auto& id) { return document.find_bend(id) != nullptr; })) return false;
  const auto membership_changed = [](const auto& before, const auto& after) {
    const auto missing = [](const auto& from, const auto& to) {
      return std::ranges::any_of(from, [&](const auto& entry) {
        if (entry.kind != AppearanceEntryKind::fill || !material_transport_eligible(entry.material)) return false;
        const auto found = std::ranges::find(to, entry.entry, &EvaluatedAppearanceEntry::entry);
        return found == to.end() || found->kind != AppearanceEntryKind::fill || !material_transport_eligible(found->material);
      });
    };
    return missing(before, after) || missing(after, before);
  };
  const auto source = item.source.text().empty() ? item.owner : item.source;
  // Blend samples carry interpolated paint, not the Blend's own appearance; their
  // endpoint items keep the source IDs whose membership changes matter.
  if (document.find_blend(source)) return false;
  if (membership_changed(item.appearance_program, resolve_appearance(document, source))) return true;
  const auto styles = resolve_style_effects(document, source);
  if (styles.size() != item.style_program.size()) return true;
  for (std::size_t i = 0; i < styles.size(); ++i)
    if (membership_changed(item.style_program[i].entries, styles[i].entries)) return true;
  return false;
}
}
