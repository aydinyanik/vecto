#include "effect_handle_properties.hpp"
#include "vecto/core/appearance.hpp"
#include <algorithm>
#include <cmath>

namespace vecto::ui::windows {
namespace {
unsigned corner_mask(TransformHandle handle) {
  if (!is_corner_pin_handle(handle)) return 0;
  const unsigned index = static_cast<unsigned>(handle) - static_cast<unsigned>(TransformHandle::corner_pin_0);
  return index < 4 ? 1u << index : (1u << (index-4)) | (1u << ((index-3)%4));
}
}
std::vector<std::string_view> effect_handle_property_names(const core::EffectEntry& effect, TransformHandle handle) {
  std::vector<std::string_view> result;
  if (effect.type == core::EffectType::swirl && handle == TransformHandle::effect_radius) return {"swirl.distance"};
  if (effect.type == core::EffectType::swirl && handle == TransformHandle::effect_strength) return {"swirl.strength"};
  if (effect.type == core::EffectType::lens_flare) {
    if (handle == TransformHandle::effect_radius) return {"lens_flare.size"};
    if (handle == TransformHandle::effect_strength) return {"lens_flare.center_offset_x", "lens_flare.center_offset_y"};
    if (effect.lens_flare.source_mode != core::LensFlareSourceMode::point) return {"lens_flare.offset_x", "lens_flare.offset_y"};
    return {"lens_flare.position_x", "lens_flare.position_y"};
  }
  if (effect.type == core::EffectType::corner_pin) {
    for (unsigned i = 0; i < 4; ++i) if (corner_mask(handle) & (1u << i)) {
      result.push_back(core::corner_pin_property_names[i*2]); result.push_back(core::corner_pin_property_names[i*2+1]);
    }
  } else if (const auto names = effect_center_property_names(effect, handle == TransformHandle::effect_radius))
    result.assign(names->begin(), names->end());
  return result;
}
core::Point constrain_corner_pin_delta(const std::array<core::Point, 4>& quad,
    TransformHandle handle, core::Point delta) {
  if (!is_corner_pin_handle(handle)) return delta;
  const unsigned index = static_cast<unsigned>(handle) - static_cast<unsigned>(TransformHandle::corner_pin_0);
  const unsigned corner = index % 4;
  core::Point result{};
  double best = -1.0;
  for (unsigned edge = 0; edge < (index < 4 ? 2u : 1u); ++edge) {
    const auto other = quad[(corner + (edge == 0 ? 1 : 3)) % 4];
    const core::Point axis{other.x-quad[corner].x, other.y-quad[corner].y};
    const double length = std::hypot(axis.x, axis.y);
    if (length <= 1.e-9) continue;
    const core::Point unit{axis.x/length, axis.y/length};
    const double along = delta.x*unit.x + delta.y*unit.y;
    if (std::abs(along) > best) {
      best = std::abs(along); result = {along*unit.x, along*unit.y};
    }
  }
  return result;
}
core::CornerPinPatch corner_pin_handle_patch(const core::CornerPinSettings& start,
    const core::CornerPinSettings& current, TransformHandle handle, core::Point delta, bool preserve_direction) {
  core::CornerPinPatch patch; const auto mask = corner_mask(handle);
  if (preserve_direction) {
    double scale = 1.0;
    for (unsigned i = 0; i < 8; ++i) if (mask & (1u << (i/2))) {
      const double value = start.*core::corner_pin_coordinates[i], d = i%2 ? delta.y : delta.x;
      if (d != 0.0) scale = std::min(scale, ((d > 0.0 ? 1.e6 : -1.e6)-value)/d);
    }
    delta = {delta.x*scale, delta.y*scale};
  }
  // Clamp the shared displacement, preserving the distance between paired pins.
  for (unsigned i = 0; i < 8; ++i) if (mask & (1u << (i/2))) {
    const double value = start.*core::corner_pin_coordinates[i];
    double& d = i%2 ? delta.y : delta.x; d = std::clamp(d, -1.e6-value, 1.e6-value);
  }
  for (unsigned i = 0; i < 8; ++i) if (mask & (1u << (i/2))) {
    const double value = start.*core::corner_pin_coordinates[i] + (i%2 ? delta.y : delta.x);
    if (std::abs(value-current.*core::corner_pin_coordinates[i]) > 1.e-9) patch.*core::corner_pin_patch_coordinates[i] = value;
  }
  return patch;
}
core::CornerPinPatch corner_pin_reset_patch(TransformHandle handle, core::CornerPinCoordinateMode mode, core::Rect source) {
  core::CornerPinPatch patch;
  for (unsigned i = 0; i < 8; ++i) if (corner_mask(handle) & (1u << (i/2))) {
    const auto rest = core::corner_pin_rest(mode, source, i/2);
    patch.*core::corner_pin_patch_coordinates[i] = i%2 ? rest.y : rest.x;
  }
  return patch;
}
core::EffectProperties effect_handle_reset_properties(const core::EffectEntry& effect, TransformHandle handle, core::Rect source) {
  core::EffectProperties properties;
  const bool second = handle == TransformHandle::effect_radius;
  if (is_corner_pin_handle(handle)) properties.corner_pin = corner_pin_reset_patch(handle, effect.corner_pin.coordinate_mode, source);
  else if (effect.type == core::EffectType::swirl) {
    auto& patch = properties.swirl.emplace();
    if (second) patch.distance = core::SwirlSettings{}.distance;
    else if (handle == TransformHandle::effect_strength) patch.strength = core::SwirlSettings{}.strength;
    else { patch.center_x = 0; patch.center_y = 0; }
  } else if (effect.type == core::EffectType::lens_flare) {
    auto& patch = properties.lens_flare.emplace();
    const core::LensFlareSettings value;
    if (second) {
      patch.size = value.size;
    } else if (handle == TransformHandle::effect_strength) {
      patch.center_offset_x = value.center_offset_x;
      patch.center_offset_y = value.center_offset_y;
    } else if (effect.lens_flare.source_mode != core::LensFlareSourceMode::point) {
      patch.offset_x = value.offset_x;
      patch.offset_y = value.offset_y;
    } else {
      patch.position_x = value.position_x;
      patch.position_y = value.position_y;
    }
  } else if (effect.type == core::EffectType::speed_lines) {
    auto& patch = properties.speed_lines.emplace(); const core::SpeedLinesSettings value;
    if (second) { patch.clear_width = value.clear_width; patch.clear_height = value.clear_height; }
    else { patch.center_x = value.center_x; patch.center_y = value.center_y; }
  } else if (effect.type == core::EffectType::recursive_repeat) {
    auto& patch = properties.recursive_repeat.emplace(); const core::RecursiveRepeatSettings value;
    if (second) { patch.pole_b_x = value.pole_b_x; patch.pole_b_y = value.pole_b_y; }
    else { patch.pole_a_x = value.pole_a_x; patch.pole_a_y = value.pole_a_y; }
  } else if (effect.type == core::EffectType::radial_blur) {
    properties.radial_blur_center_x = 0; properties.radial_blur_center_y = 0;
  } else if (effect.type == core::EffectType::lens_distortion) {
    auto& center = properties.lens_distortion.emplace(); center.center_x = 0; center.center_y = 0;
  } else { auto& center = properties.kaleidoscope.emplace(); center.center_x = 0; center.center_y = 0; }
  return properties;
}
std::optional<std::array<std::string_view, 2>> effect_center_property_names(
    const core::EffectEntry& effect, bool second) {
  using Names = std::array<std::string_view, 2>;
  if (effect.type == core::EffectType::recursive_repeat) {
    if (effect.recursive_repeat.mode != core::RecursiveRepeatMode::two_pole) return {};
    return second ? Names{"recursive_repeat.pole_b_x", "recursive_repeat.pole_b_y"}
                  : Names{"recursive_repeat.pole_a_x", "recursive_repeat.pole_a_y"};
  }
  if (effect.type == core::EffectType::speed_lines)
    return second ? Names{"speed_lines.clear_width", "speed_lines.clear_height"} : Names{"speed_lines.center_x", "speed_lines.center_y"};
  if (second) return {};
  if (effect.type == core::EffectType::swirl) return Names{"swirl.center_x", "swirl.center_y"};
  if (effect.type == core::EffectType::lens_distortion) return Names{"lens_distortion.center_x", "lens_distortion.center_y"};
  if (effect.type == core::EffectType::radial_blur) return Names{"radial_blur_center_x", "radial_blur_center_y"};
  return Names{"kaleidoscope.center_x", "kaleidoscope.center_y"};
}
}
