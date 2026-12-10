#pragma once

#include "vecto/core/document.hpp"
#include <memory>
#include <stop_token>

namespace vecto::core {
inline constexpr std::size_t kMotionBakeFrameLimit = 4096;
inline constexpr std::size_t kMotionBakeKeyLimit = 65536;
inline constexpr std::size_t kMotionBakeSampleLimit = 1000000;
inline constexpr double kMotionBakeRelativeTolerance = .001;
inline constexpr double kMotionBakeAbsoluteTolerance = 1e-6;
inline constexpr double kMotionBakeMinRelativeTolerance = .0001;
inline constexpr double kMotionBakeMaxRelativeTolerance = .05;

struct MotionBakeRequest final {
  std::shared_ptr<const Document> source;
  std::vector<TrackKeyRef> intervals;
  std::vector<TrackKeyRef> selected_keys;
  std::vector<Uuid> selected_tracks, owners;
  std::optional<TrackKeyRef> primary_key;
  Uuid artboard;
  std::uint64_t session{};
  bool feature_aware{};
  double relative_tolerance{kMotionBakeRelativeTolerance};
  std::string error;
};
struct MotionBakeTrackSummary final {
  Uuid track;
  double first{}, last{};
  std::size_t intervals{}, linked_intervals{}, added_keys{};
  double relative_probe_error{};
};
struct MotionBakeResult final {
  MotionBakeRequest request;
  std::optional<Document> candidate;
  std::vector<TrackKeyRef> resulting_keys;
  std::vector<MotionBakeTrackSummary> tracks;
  std::size_t samples{};
  std::string error;
  bool cancelled{};
};
// Read-only preparation. Errors/cancellation never publish a partial candidate.
[[nodiscard]] MotionBakeResult prepare_motion_bake(MotionBakeRequest, std::stop_token = {});
}  // namespace vecto::core
