#pragma once
// API-028 motion tracking (docs/slices/API-028-tracking.md): a side-effect free describe of Motion Trackers and their
// tracks, per-frame track samples, one native TrackingCommands command per edit over explicit IDs, and the start of a
// point-tracking run over an explicit frame range (the desktop's tracking timer accepts it).
#include "vecto/core/automation_commands.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace vecto::core {
inline constexpr std::size_t kTrackingTrackers = 16, kTrackingDescribedTracks = 256, kTrackingTracks = 64,
                             kTrackingValues = 8, kTrackingSampleFrames = 240, kTrackingRunFrames = 3600;

struct TrackingTrackView final {
  std::string id, name, kind;
  bool automatic{}, enabled{}, locked{}, lost{};
  int key_smooth{};
  Point pattern, search, attach, seed;
  std::int64_t seed_pts{};
  double seed_seconds{};
  std::size_t keys{};
  std::uint32_t samples{}, valid{}, gaps{}, excluded{};
  std::int64_t first_pts{}, last_pts{};
  double mean_error{};
};
struct TrackingTrackerView final {
  std::string id, name, footage, algorithm, status;
  std::uint32_t width{}, height{};
  bool solved{};
  std::size_t masks{}, track_count{};
  std::vector<TrackingTrackView> tracks;
};
struct TrackingDescribeResult final {
  std::optional<LifecycleRefusal> refusal;
  std::vector<PropertyTargetRefusal> refused;
  std::vector<TrackingTrackerView> trackers;
  bool truncated{};
  AutomationState state;
};
struct TrackingSampleView final {
  std::int32_t frame{};
  std::optional<double> source_seconds;
  std::optional<Point> position;
  std::optional<std::array<Point, 4>> corners;  // a surface track's corners (TL, TR, BR, BL; API-045)
};
struct TrackingSamplesResult final {
  std::optional<LifecycleRefusal> refusal;
  std::vector<TrackingSampleView> frames;
  AutomationState state;
};

enum class TrackingEditKind { create, add_track, remove_tracks, rename_tracks, track_values, bind, create_nulls, stabilize };
struct TrackingEditRequest final {
  TrackingEditKind kind{TrackingEditKind::create};
  std::string tracker, footage, name;    // footage: create
  std::string constraint;                // bind: "track" (default) or "landmark" (API-045)
  std::vector<std::string> tracks, targets;  // targets: bind
  std::int32_t frame{};                  // add_track
  Point position;                        // add_track (source px)
  std::vector<std::pair<std::string, PropertyValue>> values;
};
struct TrackingEditReceipt final {
  std::optional<LifecycleRefusal> refusal;
  std::vector<PropertyTargetRefusal> refused;
  bool committed{}, history_recorded{};
  std::string label, message;
  std::vector<std::string> created;  // create: the tracker; add_track: the track; bind/create_nulls: tags/Nulls
  AutomationState state;
};

struct TrackingRunRequest final {
  std::string tracker;
  std::vector<std::string> tracks;  // empty: the native rule (every unlocked track enabled at `first`)
  std::int32_t first{}, last{};
};
struct TrackingRunReceipt final {
  std::optional<LifecycleRefusal> refusal;
  std::vector<PropertyTargetRefusal> refused;
  Uuid tracker;
  std::vector<std::string> tracks;  // the run's tracks
  std::string message;
  std::int32_t first{}, last{};     // API-045 camera runs: the playback range they analyse
  AutomationState state;
};
}  // namespace vecto::core
