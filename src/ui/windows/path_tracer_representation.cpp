#include "path_tracer_representation.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/evaluator.hpp"
#include <optional>
#include <algorithm>

namespace vecto::ui::windows {
bool active_participant(const core::Document& document, core::Uuid owner, core::Uuid artboard) {
  const auto* board=document.owning_artboard(owner);
  if (!board || board->id!=artboard || !document.effective_visibility(owner)) return false;
  for (auto node=std::optional{owner};node;node=document.parent_of(*node))
    if (!document.enabled_of(*node).value_or(true)) return false;
  return true;
}
PathTracerRepresentation::Occurrence PathTracerRepresentation::occurrence(core::Uuid solid_owner,
                                                                         const core::DrawItem& item) {
  return core::make_frame_occurrence(solid_owner, item);
}
bool PathTracerRepresentation::suppresses(const Occurrence& occurrence) const {
  return represented_.contains(occurrence);
}
bool PathTracerRepresentation::adopt(std::span<const Occurrence> occurrences) {
  bool changed=false;
  for (const auto& occurrence:occurrences) changed=represented_.insert(occurrence).second || changed;
  if (changed) ++revision_;
  return changed;
}
bool PathTracerRepresentation::retire(const core::Document& document, core::Uuid artboard) {
  const auto removed=std::erase_if(represented_,[&](const auto& entry) {
    if (!document.solids.solid(entry.solid_owner) || !active_participant(document,entry.solid_owner,artboard)) return true;
    if (!active_participant(document,entry.owner,artboard)) return true;
    // Explicit generator references may originate on another artboard.
    const auto source_retired=[&](core::Uuid source) {
      if (source.empty()) return false;
      const auto* board=document.owning_artboard(source);
      return !board || !active_participant(document,source,board->id);
    };
    if (source_retired(entry.source) || source_retired(entry.source_root)) return true;
    for (const auto& clone:entry.clones)
      if (source_retired(clone.owner) || source_retired(clone.source)) return true;
    return false;
  });
  if (removed) ++revision_;
  return removed!=0;
}
void PathTracerRepresentation::clear() {
  if (!represented_.empty()) { represented_.clear(); ++revision_; }
}
bool PathTracerRepresentation::retire_membership(std::span<const Occurrence> current) {
  const std::unordered_set<Occurrence, core::SolidFrameOccurrenceHash> membership(current.begin(), current.end());
  const auto removed=std::erase_if(represented_,[&](const auto& occurrence) {
    return !membership.contains(occurrence);
  });
  if (removed) ++revision_;
  return removed!=0;
}
std::uint64_t PathTracerRepresentation::revision() const noexcept { return revision_; }
} // namespace vecto::ui::windows
