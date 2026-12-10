#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

namespace vecto::core {
// Fixed operation identities keep animation addresses stable across reordering.
// Each stack contains at most one of each operation; removal also removes its tracks.
enum class RecordingCleanupKind : std::uint8_t { jitter, smooth };
enum class RecordingCleanupEdit : std::uint8_t {
  add_jitter, add_smooth, remove_jitter, remove_smooth, reverse,
  whole_clip, timeline_range, pin_playhead, clear_pins, reset
};
struct RecordingCleanupRange final {
  double first{}, last{}; // Source seconds, independent of clip placement.
  friend bool operator==(const RecordingCleanupRange&, const RecordingCleanupRange&) = default;
};
struct RecordingCleanup final {
  bool enabled{true}, jitter_enabled{true}, smooth_enabled{true};
  double jitter_radius{3}, jitter_strength{1}, smooth_window{0.12}, smooth_strength{1};
  std::vector<RecordingCleanupKind> order;
  std::optional<RecordingCleanupRange> range;
  std::vector<std::uint64_t> pins; // Immutable input sample IDs, sorted and unique.
  friend bool operator==(const RecordingCleanup&, const RecordingCleanup&) = default;
};
struct RecordingNumberSpec final {
  std::string_view property, label;
  double RecordingCleanup::*member;
  double low, high, initial, step;
  RecordingCleanupKind operation;
};
inline constexpr RecordingNumberSpec recording_cleanup_numbers[]{
  {"recording.jitter.radius", "Jitter Radius (source px)", &RecordingCleanup::jitter_radius, 0, 50, 3, 0.1, RecordingCleanupKind::jitter},
  {"recording.jitter.strength", "Jitter Strength", &RecordingCleanup::jitter_strength, 0, 1, 1, 0.01, RecordingCleanupKind::jitter},
  {"recording.smooth.window", "Smoothing Window (s)", &RecordingCleanup::smooth_window, 0.01, 1, 0.12, 0.01, RecordingCleanupKind::smooth},
  {"recording.smooth.strength", "Smoothing Strength", &RecordingCleanup::smooth_strength, 0, 1, 1, 0.01, RecordingCleanupKind::smooth},
};
inline bool recording_has_operation(const RecordingCleanup& v, RecordingCleanupKind kind) {
  return std::ranges::find(v.order, kind) != v.order.end();
}
inline const RecordingNumberSpec* recording_number_spec(std::string_view property) {
  for (const auto& spec : recording_cleanup_numbers) if (spec.property == property) return &spec;
  return nullptr;
}
inline bool recording_cleanup_active(const RecordingCleanup& v) {
  return v.enabled && ((recording_has_operation(v,RecordingCleanupKind::jitter) && v.jitter_enabled &&
      v.jitter_radius>0 && v.jitter_strength>0) ||
      (recording_has_operation(v,RecordingCleanupKind::smooth) && v.smooth_enabled && v.smooth_strength>0));
}
inline bool valid_recording_cleanup(const RecordingCleanup& v) {
  if (v.order.size() > 2 || v.pins.size() > 4096 ||
      !std::ranges::is_sorted(v.pins) || std::adjacent_find(v.pins.begin(), v.pins.end()) != v.pins.end()) return false;
  if (!v.pins.empty() && (!v.pins.front() || v.pins.back()>9007199254740991ULL)) return false;
  for (auto kind : v.order) if ((kind != RecordingCleanupKind::jitter && kind != RecordingCleanupKind::smooth) ||
      std::ranges::count(v.order, kind) != 1) return false;
  for (const auto& spec : recording_cleanup_numbers)
    if (!std::isfinite(v.*spec.member) || v.*spec.member < spec.low || v.*spec.member > spec.high) return false;
  return !v.range || (std::isfinite(v.range->first) && std::isfinite(v.range->last) &&
      v.range->first >= 0 && v.range->last > v.range->first && v.range->last <= 1000000);
}
} // namespace vecto::core
