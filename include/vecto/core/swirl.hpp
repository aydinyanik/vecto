#pragma once

#include "vecto/core/noise.hpp"
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace vecto::core {
// Distance is the owner-local radius. The remap maps normalized radial distance
// to a strength multiplier. Center offsets use the incoming unpadded FX center.
// MEMBER, DEFAULT, MINIMUM, MAXIMUM, LABEL
#define VECTO_SWIRL_PROPERTIES(V) \
  V(strength, 0., -1000000., 1000000., "Strength") \
  V(distance, 200., .01, 1000000., "Distance") \
  V(center_x, 0., -1000000., 1000000., "Center X") \
  V(center_y, 0., -1000000., 1000000., "Center Y")

struct SwirlSettings final {
#define VECTO_SWIRL_MEMBER(MEMBER, DEFAULT, ...) double MEMBER{DEFAULT};
  VECTO_SWIRL_PROPERTIES(VECTO_SWIRL_MEMBER)
#undef VECTO_SWIRL_MEMBER
  std::vector<SplineProfilePoint> remap;
  friend bool operator==(const SwirlSettings&, const SwirlSettings&) = default;
};
struct SwirlPatch final {
#define VECTO_SWIRL_MEMBER(MEMBER, ...) std::optional<double> MEMBER;
  VECTO_SWIRL_PROPERTIES(VECTO_SWIRL_MEMBER)
#undef VECTO_SWIRL_MEMBER
  friend bool operator==(const SwirlPatch&, const SwirlPatch&) = default;
};
struct SwirlProperty final {
  std::string_view id, label;
  double minimum, maximum, default_value;
  double SwirlSettings::*member;
  std::optional<double> SwirlPatch::*patch;
};
[[nodiscard]] std::span<const SwirlProperty> swirl_properties() noexcept;
[[nodiscard]] bool valid_swirl(const SwirlSettings&) noexcept;
void apply_swirl_patch(SwirlSettings&, const SwirlPatch&);
[[nodiscard]] std::vector<SplineProfilePoint> default_swirl_remap();
[[nodiscard]] std::string swirl_remap_field(const Uuid& point, std::string_view field);
struct SwirlRemapProperties final {
  Uuid source_effect;
  std::vector<SplineProfilePoint> points;
  bool replace_values{};
  friend bool operator==(const SwirlRemapProperties&, const SwirlRemapProperties&) = default;
};
} // namespace vecto::core
