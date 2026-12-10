#pragma once
#include "vecto/core/document_value_types.hpp"
#include <cstdint>
#include <span>
#include <vector>
namespace vecto::core {
class Document;
struct MotionTrackerIntent;
enum class TrackingChannel : std::uint8_t;
// One animated channel of one track: an attach offset component (source pixels) or its
// Enabled (0: off, otherwise on).
struct TrackingChannelValue final { Uuid track; TrackingChannel channel{}; double value{}; };
class MotionTrackingFamily final {
 public:
  explicit MotionTrackingFamily(Document& document) noexcept : document_(document) {}
  MotionTrackingFamily(const MotionTrackingFamily&) = delete;
  MotionTrackingFamily& operator=(const MotionTrackingFamily&) = delete;
  [[nodiscard]] const std::vector<MotionTrackerIntent>& all() const noexcept;
  [[nodiscard]] const MotionTrackerIntent* find(Uuid owner) const noexcept;
  [[nodiscard]] const MotionTrackerIntent* for_footage(Uuid footage) const noexcept;
  [[nodiscard]] Uuid footage(Uuid owner) const noexcept;
  [[nodiscard]] bool set(MotionTrackerIntent);
  // One channel of one track (a finite attach offset component, or Enabled); copies only that
  // track's record page. False when the tracker or track does not exist or the value is refused.
  bool set_channel(Uuid owner, Uuid track, TrackingChannel, double value);
  // Several channels at once (sampled animation): one change mark and one copy per touched
  // record page. Non-finite, out-of-range or missing-track values are skipped; returns how many applied.
  std::size_t set_channels(Uuid owner, std::span<const TrackingChannelValue>);
  void erase_owners(const std::vector<Uuid>&);
 private:
  Document& document_;
};
} // namespace vecto::core
