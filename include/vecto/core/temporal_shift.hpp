#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <string_view>

namespace vecto::core {
inline constexpr std::size_t temporal_transform_capacity = 257;
enum class TemporalBoundary { hold, loop, ping_pong, transparent };
inline constexpr std::array<std::string_view, 4> temporal_boundary_names{
    "hold", "loop", "ping_pong", "transparent"};
inline constexpr std::string_view temporal_boundary_name(TemporalBoundary value) {
  const auto index = static_cast<std::size_t>(value);
  return index < temporal_boundary_names.size() ? temporal_boundary_names[index] : "";
}
inline constexpr std::optional<TemporalBoundary> parse_temporal_boundary(std::string_view value) {
  for (std::size_t i = 0; i < temporal_boundary_names.size(); ++i)
    if (temporal_boundary_names[i] == value) return static_cast<TemporalBoundary>(i);
  return {};
}
// Frames: Time Offset counts scene frames. Seconds: Time Offset counts seconds.
enum class TemporalShiftUnits { frames, seconds };
inline constexpr std::array<std::string_view, 2> temporal_shift_units_names{"frames", "seconds"};
inline constexpr std::string_view temporal_shift_units_name(TemporalShiftUnits value) {
  const auto index = static_cast<std::size_t>(value);
  return index < temporal_shift_units_names.size() ? temporal_shift_units_names[index] : "";
}
inline constexpr std::optional<TemporalShiftUnits> parse_temporal_shift_units(std::string_view value) {
  for (std::size_t i = 0; i < temporal_shift_units_names.size(); ++i)
    if (temporal_shift_units_names[i] == value) return static_cast<TemporalShiftUnits>(i);
  return {};
}
struct TemporalShiftSettings final {
#define TEMPORAL_SHIFT_FIELD(TYPE, MEMBER, DEFAULT, LOW, HIGH) TYPE MEMBER{DEFAULT};
#include "temporal_shift_fields.inc"
#undef TEMPORAL_SHIFT_FIELD
  friend bool operator==(const TemporalShiftSettings&, const TemporalShiftSettings&) = default;
};
struct TemporalShiftPatch final {
#define TEMPORAL_SHIFT_FIELD(TYPE, MEMBER, DEFAULT, LOW, HIGH) std::optional<TYPE> MEMBER;
#include "temporal_shift_fields.inc"
#undef TEMPORAL_SHIFT_FIELD
  friend bool operator==(const TemporalShiftPatch&, const TemporalShiftPatch&) = default;
};
inline void apply_temporal_shift_patch(TemporalShiftSettings& value, const TemporalShiftPatch& patch) {
#define TEMPORAL_SHIFT_FIELD(TYPE, MEMBER, DEFAULT, LOW, HIGH) if (patch.MEMBER) value.MEMBER = *patch.MEMBER;
#include "temporal_shift_fields.inc"
#undef TEMPORAL_SHIFT_FIELD
}
inline bool valid_temporal_shift(const TemporalShiftSettings& value) {
  return std::isfinite(value.offset) && std::abs(value.offset) <= 3600 &&
      std::isfinite(value.freeze_at) && std::abs(value.freeze_at) <= 1000000 &&
      !temporal_boundary_name(value.boundary).empty() &&
      !temporal_shift_units_name(value.units).empty();
}
// Freeze: the time base is Freeze At (counted in Units) instead of the current
// time, so the output holds one moment until the timings change.
inline double temporal_shift_base_frame(const TemporalShiftSettings& value, double frame, double fps) {
  if (!value.freeze) return frame;
  return value.units == TemporalShiftUnits::seconds ? value.freeze_at * fps : value.freeze_at;
}
// Times are continuous scene-frame coordinates. The interval includes the last
// authored playback frame; a one-frame interval has one possible source state.
inline std::optional<double> temporal_source_frame(double frame, double start, double end,
                                                   TemporalBoundary boundary) {
  if (frame >= start && frame <= end) return frame;
  if (boundary == TemporalBoundary::transparent) return {};
  if (boundary == TemporalBoundary::hold || end <= start) return std::clamp(frame, start, end);
  const double span = end - start;
  // Loop includes the last playback frame's duration; the next whole frame is
  // the first frame, not the second. Ping-pong reflects without duplicating ends.
  const double period = boundary == TemporalBoundary::ping_pong ? 2 * span : span + 1;
  double phase = std::fmod(frame - start, period);
  if (phase < 0) phase += period;
  if (boundary == TemporalBoundary::ping_pong && phase > span) phase = period - phase;
  return std::min(start + phase, end);
}
} // namespace vecto::core
