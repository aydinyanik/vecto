#pragma once

#include "vecto/core/document_intents.hpp"

namespace vecto::core {

inline void select_authored_anchor(CanonicalPath& path, const PathIntent& intent,
                                   const Uuid& anchor, std::size_t first) {
  if (first >= path.elements.size()) return;
  path.point_anchors.push_back({anchor, first, path.elements.size()});
  for (const auto& tag : intent.point_selection_tags)
    if (tag.contains(anchor)) {
      const SelectionSetRef ref{intent.id, "points/" + tag.id.text()};
      const auto previous = std::ranges::find_if(path.selections, [&](const auto& range) {
        return range.selection == ref && range.end == first;
      });
      if (previous != path.selections.end()) previous->end = path.elements.size();
      else path.selections.push_back({ref, first, path.elements.size()});
    }
}

inline std::vector<EvaluatedSelection> authored_point_selections(
    const CanonicalPath& path, const PathIntent& intent) {
  std::vector<EvaluatedSelection> result;
  for (const auto& tag : intent.point_selection_tags) {
    const SelectionSetRef ref{intent.id, "points/" + tag.id.text()};
    for (const auto& source : path.point_anchors) if (tag.contains(source.anchor)) {
      if (!result.empty() && result.back().selection == ref && result.back().end == source.first)
        result.back().end = source.end;
      else result.push_back({ref, source.first, source.end});
    }
  }
  return result;
}

}  // namespace vecto::core
