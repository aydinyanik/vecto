#pragma once

#include "vecto/core/profile_animation.hpp"
#include <array>

namespace vecto::core {
enum class TrailTrace : std::uint8_t { pivot, points };
enum class TrailLengthMode : std::uint8_t { time, speed, distance };
enum class TrailRemapBy : std::uint8_t { distance, age };
inline constexpr std::array<std::string_view, 2> kTrailTraces{"pivot", "points"};
inline constexpr std::array<std::string_view, 3> kTrailLengthModes{"time", "speed", "distance"};
inline constexpr std::array<std::string_view, 2> kTrailRemapAxes{"distance", "age"};
template<class Enum, std::size_t N>
inline std::optional<Enum> trail_choice(std::string_view name, const std::array<std::string_view, N>& names) {
  const auto found = std::ranges::find(names, name);
  return found == names.end() ? std::nullopt : std::optional{static_cast<Enum>(found - names.begin())};
}
// Out-of-range values have no name (choice enumeration probes past the last value).
template<class Enum, std::size_t N>
inline std::string_view trail_choice_name(Enum v, const std::array<std::string_view, N>& names) {
  const auto index = static_cast<std::size_t>(v);
  return index < N ? names[index] : std::string_view{};
}
inline std::string_view trail_trace_name(TrailTrace v) { return trail_choice_name(v, kTrailTraces); }
inline std::string_view trail_length_mode_name(TrailLengthMode v) { return trail_choice_name(v, kTrailLengthModes); }
inline std::string_view trail_remap_by_name(TrailRemapBy v) { return trail_choice_name(v, kTrailRemapAxes); }
inline auto parse_trail_trace(std::string_view v) { return trail_choice<TrailTrace>(v, kTrailTraces); }
inline auto parse_trail_length_mode(std::string_view v) { return trail_choice<TrailLengthMode>(v, kTrailLengthModes); }
inline auto parse_trail_remap_by(std::string_view v) { return trail_choice<TrailRemapBy>(v, kTrailRemapAxes); }
inline std::vector<SplineProfilePoint> default_trail_remap() {
  return {{make_uuid_v7(), 0, 0, {}, {1.0/3, 1.0/3}},
          {make_uuid_v7(), 1, 1, {-1.0/3, -1.0/3}, {}}};
}
struct TrailIntent final {
  TrailTrace trace{TrailTrace::pivot};
  TrailLengthMode length_mode{TrailLengthMode::time};
  TrailRemapBy remap_by{TrailRemapBy::distance};
  bool retract_at_rest{true}, limit_speed_distance{};
#define VECTO_TRAIL_NUMBER(M, L, LOW, HIGH, D) double M{D};
#include "vecto/core/trail_numbers.inc"
#undef VECTO_TRAIL_NUMBER
  std::vector<SplineProfilePoint> thickness_remap, speed_remap;
  friend bool operator==(const TrailIntent&, const TrailIntent&) = default;
};
inline bool valid_trail_intent(const TrailIntent& value) {
  if (static_cast<std::size_t>(value.trace) >= kTrailTraces.size() ||
      static_cast<std::size_t>(value.length_mode) >= kTrailLengthModes.size() ||
      static_cast<std::size_t>(value.remap_by) >= kTrailRemapAxes.size()) return false;
#define VECTO_TRAIL_NUMBER(M, L, LOW, HIGH, D) \
  if (!std::isfinite(value.M) || value.M < LOW || value.M > HIGH) return false;
#include "vecto/core/trail_numbers.inc"
#undef VECTO_TRAIL_NUMBER
  for (const auto* profile : {&value.thickness_remap, &value.speed_remap}) {
    if (profile->size() < 2 || profile->size() > 64) return false;
    for (std::size_t i = 0; i < profile->size(); ++i) {
      const auto& p = (*profile)[i];
      if (!is_uuid_v7(p.id.text()) || !std::isfinite(p.position) || !std::isfinite(p.value) ||
          !std::isfinite(p.in_handle.x) || !std::isfinite(p.in_handle.y) ||
          !std::isfinite(p.out_handle.x) || !std::isfinite(p.out_handle.y)) return false;
      for (std::size_t j = 0; j < i; ++j) if (p.id == (*profile)[j].id) return false;
    }
    auto bounded = *profile;
    bound_sampled_profile(bounded, 0, profile == &value.thickness_remap ? 4 : 1, false, 0);
    if (bounded != *profile) return false;
  }
  return true;
}
} // namespace vecto::core
