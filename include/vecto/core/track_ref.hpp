#pragma once
// One track of one Motion Tracker (commands, pickers, Track constraint targets, Track Sample graph
// nodes). An empty track names the tracker's selected tracks.
#include "vecto/core/document_value_types.hpp"

namespace vecto::core {
struct TrackRef final {
  Uuid tracker, track;
  friend bool operator==(const TrackRef&, const TrackRef&) = default;
};
}  // namespace vecto::core
