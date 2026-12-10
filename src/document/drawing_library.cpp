#include "vecto/core/drawing_library.hpp"

#include "vecto/core/document.hpp"
#include "vecto/core/group_intent.hpp"

#include <algorithm>

namespace vecto::core {

bool isolate_drawing_cycle(Document& document, const Uuid& layer, std::optional<std::pair<std::int32_t, std::int32_t>> range) {
  const auto* group = document.find_group(layer);
  if (!group || !group->drawing_sheet) return false;
  auto value = *group;
  auto& sheet = *value.drawing_sheet;
  std::vector<DrawingExposure> exposures;
  for (auto exposure : sheet.exposures) {
    if (range) {
      exposure.start = std::max(exposure.start, range->first);
      exposure.end = std::min(exposure.end, range->second);
    }
    if (exposure.start < exposure.end) exposures.push_back(exposure);
  }
  std::vector<Uuid> kept;
  for (const auto& exposure : exposures)
    if (!exposure.drawing.empty() && std::ranges::find(kept, exposure.drawing) == kept.end()) kept.push_back(exposure.drawing);
  if (kept.empty()) return false;
  const auto shift = exposures.front().start;
  for (auto& exposure : exposures) { exposure.start -= shift; exposure.end -= shift; }
  sheet.exposures = std::move(exposures);
  const auto keeps = [&](const Uuid& id) { return std::ranges::find(kept, id) != kept.end(); };
  std::erase_if(sheet.roles, [&](const DrawingRoleEntry& entry) { return !keeps(entry.drawing); });
  if (auto& chart = sheet.mouth_chart) {
    for (auto& phoneme : chart->phonemes) if (!keeps(phoneme.drawing)) phoneme.drawing = {};
    chart->dialogue = {};
  }
  sheet.show = {};
  sheet.takes.clear();
  sheet.active_take = 0;
  sheet.library_links.clear();
  std::vector<Uuid> dropped;
  for (const auto& child : value.children) if (!keeps(child)) dropped.push_back(child);
  if (!document.replace_group(layer, std::move(value))) return false;
  return dropped.empty() || document.erase_nodes(dropped);
}

}  // namespace vecto::core
