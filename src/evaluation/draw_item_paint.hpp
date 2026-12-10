#pragma once
#include "vecto/core/evaluator.hpp"
#include <algorithm>

namespace vecto::core {
// Keeps only the fill or only the stroke entries of an evaluated item, for
// pieces that carry one kind of their source's paint (Knife pieces, release shards).
inline void paint_kind(DrawItem& item, AppearanceEntryKind kind) {
  std::erase_if(item.appearance_program.edit(), [&](const auto& entry) { return entry.kind != kind; });
  for (auto& style : item.style_program)
    std::erase_if(style.entries.edit(), [&](const auto& entry) { return entry.kind != kind; });
  std::erase_if(item.appearance_layers.edit(), [&](const auto& entry) { return entry.kind != kind; });
  if (kind == AppearanceEntryKind::fill) { item.stroke.reset(); item.role = DrawRole::fill; }
  else item.role = DrawRole::stroke;
}
// Whether an evaluated item paints fill or stroke, before or after resolution.
inline bool paints(const DrawItem& item, AppearanceEntryKind kind) {
  return std::ranges::any_of(item.appearance_program, [&](const auto& e) { return e.kind == kind; }) ||
      std::ranges::any_of(item.appearance_layers, [&](const auto& e) { return e.kind == kind; }) ||
      (!item.appearance_resolved && (kind == AppearanceEntryKind::fill ? item.role == DrawRole::fill : item.stroke.has_value()));
}
} // namespace vecto::core
