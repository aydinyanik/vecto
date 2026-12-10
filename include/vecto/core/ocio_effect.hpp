#pragma once
#include "vecto/core/effect_types.hpp"
#include <optional>
#include <string>

namespace vecto::core {
// File paths are resource identities, not animation channels. OCIO names are
// resolved against this explicit config, never the process OCIO environment.
struct OcioEffectSettings final {
  std::string config, source{"linear-srgb"}, destination{"linear-srgb"};
  std::string file, look, display, view, named_transform;
  bool inverse{}, tetrahedral{true}, cdl_no_clamp{true};
  double slope_red{1}, slope_green{1}, slope_blue{1};
  double offset_red{}, offset_green{}, offset_blue{};
  double power_red{1}, power_green{1}, power_blue{1}, saturation{1};
  friend bool operator==(const OcioEffectSettings&, const OcioEffectSettings&) = default;
};
struct OcioEffectPatch final {
  std::optional<std::string> config, source, destination, file, look, display, view, named_transform;
  std::optional<bool> inverse, tetrahedral, cdl_no_clamp;
  std::optional<double> slope_red, slope_green, slope_blue, offset_red, offset_green, offset_blue;
  std::optional<double> power_red, power_green, power_blue, saturation;
  friend bool operator==(const OcioEffectPatch&, const OcioEffectPatch&) = default;
};
bool is_ocio_effect(EffectType type) noexcept;
bool valid_ocio_effect(const OcioEffectSettings&) noexcept;
void apply_ocio_effect_patch(OcioEffectSettings&, const OcioEffectPatch&);
} // namespace vecto::core
