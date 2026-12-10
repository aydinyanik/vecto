#include "motion_tracking_validation.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/group_intent.hpp"
#include "vecto/core/motion_tracking.hpp"
#include <algorithm>
#include <unordered_set>
#include <vector>
namespace vecto::core {
bool valid_motion_tracking_state(const Document& document) {
  std::unordered_set<Uuid> owners;
  std::vector<std::uint32_t> points;
  for (const auto& tracker : document.motion_tracking.all()) {
    const auto* group = document.find_group(tracker.owner);
    if (!valid_motion_tracker(tracker) || !owners.insert(tracker.owner).second || !group ||
        group->layout || group->filter_layer || group->recording || group->perspective || group->pattern ||
        group->editorial || group->composition || group->camera || group->alembic || group->alembic_proxy ||
        group->drawing_sheet || group->bone || document.layers_3d.find(tracker.owner)) return false;
    // kTrackingPointLimit bounds each tracker (valid_motion_tracker); the document total is
    // bounded by the shared memory ledger, so every accepted edit stays saveable.
    for (const auto& point : tracker.points) points.push_back(point.id.handle());
  }
  // Detached trackers retain observations; only their immediate video parent supplies footage.
  // Every identity is a UUIDv7 text checked when it was created or decoded.
  std::ranges::sort(points);
  return std::ranges::adjacent_find(points) == points.end();
}
}
