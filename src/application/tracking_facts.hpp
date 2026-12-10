#pragma once
// TrackingCommands' memo of the consumers' Enabled rule and the per-track counts under it, so
// lists, status and the overlay never decode samples or resample Enabled on a plain refresh.
#include "vecto/core/motion_tracking.hpp"
#include "vecto/core/tracking_enabled.hpp"
#include <array>
#include <cstdint>
#include <memory>
#include <unordered_set>
#include <unordered_map>

namespace vecto::core {
struct VideoCadence;
struct TrackingFactsCache final {
  struct Exclusion final {
    Uuid document;
    std::array<std::uint64_t, 3> state{}; // session/restore generation, mutation revision
    double fps{};
    std::shared_ptr<const VideoCadence> cadence;
    std::shared_ptr<const TrackingExclusion> value;
  };
  // One track's counts and what they were derived from (held, so an identity is never reused).
  struct Facts final {
    std::shared_ptr<const TrackSamples> samples;
    std::shared_ptr<const TrackingFrameTable> frames;
    std::shared_ptr<const TrackingEnabledTimes> times;
    bool enabled{};
    std::uint64_t shape{}; // keys and provenance
    TrackingAnalysisInputs inputs;
    TrackingTrackFacts value;
  };
  // The tracker's current analysis inputs (mask and lens digests) per document state, and the
  // nodes they read: edits that touch none of them keep the digest without recomputing it.
  struct Inputs final {
    Uuid document;
    std::array<std::uint64_t, 3> state{};
    TrackingAnalysisInputs value;
    std::unordered_set<Uuid> nodes;
  };
  std::unordered_map<Uuid, Exclusion> exclusions; // by tracker
  std::unordered_map<Uuid, Inputs> inputs; // by tracker
  std::unordered_map<Uuid, std::unordered_map<Uuid, Facts>> facts; // by tracker, then track
};
} // namespace vecto::core
