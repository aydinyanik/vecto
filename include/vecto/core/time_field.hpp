#pragma once

#include <array>
#include <cmath>
#include <cstdint>
#include <optional>
#include <string_view>

namespace vecto::core {

enum class TimeFieldMode { once, repeat, ping_pong, oscillate, pulse, random_hold };
enum class TimeFieldBoundary { zero, first, last };
enum class TimeFieldStagger { per_element, total_spread };
enum class TimeFieldOrder { forward, reverse, center_out, random };

template<class T> inline constexpr auto time_field_names = std::array<std::string_view, 0>{};
template<> inline constexpr auto time_field_names<TimeFieldMode> =
    std::array{"once", "repeat", "ping_pong", "oscillate", "pulse", "random_hold"};
template<> inline constexpr auto time_field_names<TimeFieldBoundary> = std::array{"zero", "first", "last"};
template<> inline constexpr auto time_field_names<TimeFieldStagger> = std::array{"per_element", "total_spread"};
template<> inline constexpr auto time_field_names<TimeFieldOrder> = std::array{"forward", "reverse", "center_out", "random"};

template<class T> constexpr std::string_view time_field_name(T value) noexcept {
  const auto index = static_cast<std::size_t>(value);
  return index < time_field_names<T>.size() ? time_field_names<T>[index] : std::string_view{};
}
template<class T> constexpr std::optional<T> parse_time_field(std::string_view text) noexcept {
  for (std::size_t i = 0; i < time_field_names<T>.size(); ++i)
    if (text == time_field_names<T>[i]) return static_cast<T>(i);
  return std::nullopt;
}

struct TimeFieldSettings final {
  TimeFieldMode mode{TimeFieldMode::repeat};
  double period{1.0}; // Canonical seconds; UI can display fractional frames.
  double start{};
  double phase{}; // Cycles, positive advances the waveform.
  bool reverse{};
  std::uint32_t repeats{}; // Zero is infinite. Once always runs one cycle.
  TimeFieldBoundary before{TimeFieldBoundary::zero};
  TimeFieldBoundary after{TimeFieldBoundary::last};
  double duty{0.5};
  double smoothing{}; // Pulse: fraction of on-time spent fading. Random Hold: fraction of cycle interpolating.
  double hold_low{};
  double hold_high{};
  TimeFieldStagger stagger_mode{TimeFieldStagger::per_element};
  double stagger{};
  TimeFieldOrder order{TimeFieldOrder::forward};
  std::int32_t seed{};
  double random_phase{};
  std::uint32_t levels{};
  friend bool operator==(const TimeFieldSettings&, const TimeFieldSettings&) = default;
};

inline bool valid_time_field(const TimeFieldSettings& value) noexcept {
#define VECTO_TIME_NUMBER(P, M, LABEL, LOW, HIGH, STEP) \
  if (!std::isfinite(value.M) || value.M < LOW || value.M > HIGH) return false;
#define VECTO_TIME_INTEGER(P, M, LABEL, LOW, HIGH) \
  if (static_cast<double>(value.M) < double(LOW) || static_cast<double>(value.M) > double(HIGH)) return false;
#define VECTO_TIME_BOOL(P, M, LABEL)
#define VECTO_TIME_CHOICE(P, M, LABEL, TYPE) if (time_field_name(value.M).empty()) return false;
#include "vecto/core/time_field_properties.inc"
#undef VECTO_TIME_NUMBER
#undef VECTO_TIME_INTEGER
#undef VECTO_TIME_BOOL
#undef VECTO_TIME_CHOICE
  return true;
}

// The same numeric catalog drives Field targets and per-sample parameter edits.
template<class Settings, class Visitor>
void visit_time_field_parameters(Settings& out, const TimeFieldSettings& base, Visitor&& visit) {
#define VECTO_TIME_NUMBER(P, M, LABEL, LOW, HIGH, STEP) visit(P, LABEL, out.M, base.M, double(LOW), double(HIGH));
#define VECTO_TIME_INTEGER(P, M, LABEL, LOW, HIGH) visit(P, LABEL, out.M, base.M, double(LOW), double(HIGH));
#define VECTO_TIME_BOOL(P, M, LABEL)
#define VECTO_TIME_CHOICE(P, M, LABEL, TYPE)
#include "vecto/core/time_field_properties.inc"
#undef VECTO_TIME_NUMBER
#undef VECTO_TIME_INTEGER
#undef VECTO_TIME_BOOL
#undef VECTO_TIME_CHOICE
}

} // namespace vecto::core
