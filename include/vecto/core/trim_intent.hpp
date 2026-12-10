#pragma once
#include "vecto/core/profile_animation.hpp"
#include <cmath>
#include <type_traits>

namespace vecto::core {
enum class TrimUnits : std::uint8_t { percentage, distance };
inline std::string_view trim_units_name(TrimUnits value) {
  return value == TrimUnits::distance ? "distance" : "percentage";
}
inline std::optional<TrimUnits> trim_units_from_name(std::string_view name) {
  if (name == "percentage") return TrimUnits::percentage;
  if (name == "distance") return TrimUnits::distance;
  return {};
}
inline constexpr double kMaximumTrimsPerIteration = 16.0;

inline std::vector<SplineProfilePoint> default_trim_profile() {
  return {{make_uuid_v7(), 0.0, 1.0, {}, {1.0 / 3.0, 0.0}},
          {make_uuid_v7(), 1.0, 1.0, {-1.0 / 3.0, 0.0}, {}}};
}

struct TrimRepetitionIntent final {
  TrimUnits units{TrimUnits::percentage};
  bool reverse{};
  bool connected_network{};
#define VECTO_TRIM_PROPERTY(ID, MEMBER, LABEL, LOW, HIGH, DEFAULT, INTEGER) \
  std::conditional_t<INTEGER, std::uint32_t, double> MEMBER{DEFAULT};
#include "vecto/core/trim_properties.inc"
#undef VECTO_TRIM_PROPERTY
  std::vector<SplineProfilePoint> count_profile{default_trim_profile()};
  std::vector<SplineProfilePoint> length_profile{default_trim_profile()};
  std::vector<SplineProfilePoint> speed_profile{default_trim_profile()};
  friend bool operator==(const TrimRepetitionIntent&, const TrimRepetitionIntent&) = default;
};

template<class Intent, class Visitor>
bool visit_trim_number(Intent& value, std::string_view property, Visitor&& visit) {
#define VECTO_TRIM_PROPERTY(ID, MEMBER, LABEL, LOW, HIGH, DEFAULT, INTEGER) \
  if (property == "trim." ID) { visit(value.MEMBER, double(LOW), double(HIGH)); return true; }
#include "vecto/core/trim_properties.inc"
#undef VECTO_TRIM_PROPERTY
  return false;
}

inline bool valid_trim_profile(const std::vector<SplineProfilePoint>& points, double maximum) {
  if (points.size() < 2 || points.size() > 64) return false;
  for (std::size_t i = 0; i < points.size(); ++i) {
    const auto& p = points[i];
    if (!is_uuid_v7(p.id.text()) || !std::isfinite(p.position) || !std::isfinite(p.value) ||
        !std::isfinite(p.in_handle.x) || !std::isfinite(p.in_handle.y) ||
        !std::isfinite(p.out_handle.x) || !std::isfinite(p.out_handle.y)) return false;
    for (std::size_t j = 0; j < i; ++j) if (points[j].id == p.id) return false;
  }
  auto bounded = points;
  bound_sampled_profile(bounded, 0.0, maximum, false, 0.0);
  return bounded == points;
}

inline bool valid_trim_intent(const TrimRepetitionIntent& value) {
  if (value.units != TrimUnits::percentage && value.units != TrimUnits::distance) return false;
#define VECTO_TRIM_PROPERTY(ID, MEMBER, LABEL, LOW, HIGH, DEFAULT, INTEGER) \
  if (!std::isfinite(static_cast<double>(value.MEMBER)) || static_cast<double>(value.MEMBER) < LOW || static_cast<double>(value.MEMBER) > HIGH) return false;
#include "vecto/core/trim_properties.inc"
#undef VECTO_TRIM_PROPERTY
  return valid_trim_profile(value.count_profile, kMaximumTrimsPerIteration) &&
      valid_trim_profile(value.length_profile, 1.0) && valid_trim_profile(value.speed_profile, 1.0);
}
} // namespace vecto::core
