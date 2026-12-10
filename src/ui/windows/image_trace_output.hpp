#pragma once

#include "vecto/core/evaluator.hpp"

#include <array>
#include <cmath>
#include <set>
#include <span>
#include <unordered_set>

namespace vecto::ui::windows {

template<class Visitor>
void visit_image_trace_output(const core::Document& document, const core::EvaluatedScene& scene,
    std::span<const core::Uuid> selection, Visitor&& visit) {
  std::unordered_set<std::string> owners;
  for (const auto& id : selection) {
    const auto* generate = document.find_generate_modifier(id);
    if (generate && generate->enabled && generate->kind == core::GenerateModifierKind::image_trace)
      owners.insert(id.text());
  }
  if (owners.empty()) return;
  for (const auto& item : scene.items)
    if (owners.contains(item.owner.text()) && item.paint_visible && item.image_key.empty() && item.path)
      visit(item);
}

struct ImageTraceStatistics final {
  std::size_t colors{}, points{}, segments{}, islands{};
};

ImageTraceStatistics image_trace_statistics(const core::Document& document,
    const core::EvaluatedScene& scene, std::span<const core::Uuid> selection);

} // namespace vecto::ui::windows
