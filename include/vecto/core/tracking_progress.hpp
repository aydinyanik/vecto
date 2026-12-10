#pragma once
#include "vecto/core/motion_tracking.hpp"
#include <unordered_map>
namespace vecto::core {
// One analysed source frame of a running job: the tracks (job lane indices) it sampled.
struct TrackingLiveSample final {
  std::uint32_t lane{};
  Point position;
  bool valid{};
  bool excluded{}; // the track's Enabled is off on this frame
};
// A surface lane's corners on that frame (the sample's position is their projective centre).
struct TrackingLiveCorners final {
  std::uint32_t lane{};
  std::array<Point, 4> corners{};
};
struct TrackingLiveFrame final {
  SourceFrameId frame;
  std::vector<TrackingLiveSample> samples;
  std::vector<TrackingLiveCorners> corners; // surface lanes only, sorted by lane
};
struct TrackingProgress final {
  bool running{}, lost{};
  std::size_t completed{}; // source frames analysed by the running/last job
  std::string message;
  Uuid tracker, footage;
  Uuid document; std::uint64_t revision{}; // the document state `message` describes
  std::vector<Uuid> tracks; // the running job's tracks; TrackingLiveSample::lane indexes it
  std::unordered_map<Uuid, std::uint32_t> lanes; // track -> lane
  std::vector<std::shared_ptr<const TrackingLiveFrame>> recent; // newest last (kTrackingRecentSamples)
};
}
