#pragma once

#include "vecto/core/document_intents.hpp"

#include <limits>
#include <unordered_set>

namespace vecto::core::detail {

template <typename Before, typename After>
void reset_duplicated_point_ids(Before before, After after) {
  std::unordered_set<std::string> identities;
  std::unordered_set<std::uint32_t> point_ids;
  before([&](const auto& point) {
    identities.insert(point.id.text());
    if (point.point_id) point_ids.insert(*point.point_id);
  });
  after([&](auto& point) {
    if (!identities.contains(point.id.text()) && point.point_id &&
        point_ids.contains(*point.point_id)) point.point_id.reset();
  });
}

inline void reset_duplicated_point_ids(const std::vector<PointCloudPoint>& before,
                                      std::vector<PointCloudPoint>& after) {
  reset_duplicated_point_ids([&](auto visit) { for (const auto& p : before) visit(p); },
                            [&](auto visit) { for (auto& p : after) visit(p); });
}

inline void reset_duplicated_point_ids(const PathIntent& before, PathIntent& after) {
  reset_duplicated_point_ids([&](auto visit) {
    for (const auto& c : before.contours) for (const auto& p : c.anchors) visit(p);
  }, [&](auto visit) {
    for (auto& c : after.contours) for (auto& p : c.anchors) visit(p);
  });
}

// Assign only unauthored IDs. Reordering or duplicating an entire source retains
// correspondence; explicit duplicate IDs are rejected rather than renumbered.
template <typename Visit>
bool assign_point_ids(Visit visit) {
  std::unordered_set<std::uint32_t> used;
  bool valid = true;
  visit([&](auto& point) {
    if (point.point_id && !used.insert(*point.point_id).second) valid = false;
  });
  if (!valid) return false;
  std::uint64_t next = 1;
  visit([&](auto& point) {
    if (point.point_id || !valid) return;
    while (next <= std::numeric_limits<std::uint32_t>::max() &&
           used.contains(static_cast<std::uint32_t>(next))) ++next;
    if (next > std::numeric_limits<std::uint32_t>::max()) {
      valid = false;
      return;
    }
    point.point_id = static_cast<std::uint32_t>(next++);
    used.insert(*point.point_id);
  });
  return valid;
}

inline bool assign_point_ids(PathIntent& path) {
  return assign_point_ids([&](auto visit) {
    for (auto& contour : path.contours)
      for (auto& anchor : contour.anchors) visit(anchor);
  });
}

inline bool assign_point_ids(std::vector<PointCloudPoint>& points) {
  return assign_point_ids([&](auto visit) {
    for (auto& point : points) visit(point);
  });
}

}  // namespace vecto::core::detail
