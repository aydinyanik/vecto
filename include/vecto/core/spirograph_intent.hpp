#pragma once
#include "vecto/core/noise.hpp"
#include <optional>
#include <string_view>

namespace vecto::core {
enum class SpirographAlignment { inside, outside, centered };

inline std::string_view spirograph_alignment_name(SpirographAlignment value) noexcept {
  switch (value) {
  case SpirographAlignment::inside: return "inside";
  case SpirographAlignment::outside: return "outside";
  case SpirographAlignment::centered: return "centered";
  }
  return {};
}

inline std::optional<SpirographAlignment> parse_spirograph_alignment(std::string_view value) noexcept {
  for (const auto alignment : {SpirographAlignment::inside, SpirographAlignment::outside,
                                SpirographAlignment::centered})
    if (value == spirograph_alignment_name(alignment)) return alignment;
  return std::nullopt;
}

inline std::vector<SplineProfilePoint> default_spirograph_profile() {
  // A physical pen stays at a fixed distance from the rolling wheel's center.
  return {{make_uuid_v7(), 0.0, 1.0, {}, {1.0 / 6.0, 0.0}},
          {make_uuid_v7(), 0.5, 1.0, {-1.0 / 6.0, 0.0}, {1.0 / 6.0, 0.0}},
          {make_uuid_v7(), 1.0, 1.0, {-1.0 / 6.0, 0.0}, {}}};
}

struct SpirographIntent final {
  // Distances are measured in modifier-local document units, per contour.
  double travel_length{2000.0};
  double cycle_length{200.0};
  double amplitude{24.0};
  double path_offset{};
  SpirographAlignment alignment{SpirographAlignment::inside};
  bool rotating_pen{true};
  // Initialized on Spirograph creation; other deformer kinds need no point IDs.
  std::vector<SplineProfilePoint> radius_profile;
  friend bool operator==(const SpirographIntent&, const SpirographIntent&) = default;
};
} // namespace vecto::core
