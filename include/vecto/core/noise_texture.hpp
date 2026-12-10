#pragma once
#include "vecto/core/material.hpp"
#include <algorithm>
#include <cmath>

namespace vecto::core {
// A texture overlays the current FX input; its mapping is the source's normalized
// object-local bounds. Only settings and stable ramp stops are authored intent.
struct NoiseTextureSettings final {
  bool colorize{};
  ScalarNoiseSettings noise;
  std::vector<GradientStop> stops;
  friend bool operator==(const NoiseTextureSettings&, const NoiseTextureSettings&) = default;
};

struct NoiseTextureStopProperties final {
  Uuid stop;
  std::optional<double> offset;
  std::optional<Color> color;
  std::optional<GradientStopInterpolation> interpolation;
  std::optional<double> midpoint;
  [[nodiscard]] bool empty() const noexcept { return !offset && !color && !interpolation && !midpoint; }
  void apply(GradientStop& target) const noexcept {
    if (offset) target.offset = *offset;
    if (color) target.color = *color;
    if (interpolation) target.interpolation = *interpolation;
    if (midpoint) target.midpoint = *midpoint;
  }
  friend bool operator==(const NoiseTextureStopProperties&, const NoiseTextureStopProperties&) = default;
};

inline bool valid_noise_texture_stops(const std::vector<GradientStop>& stops) {
  if (stops.size() < 2 || stops.size() > 256) return false;
  for (const auto& stop : stops)
    if (!is_uuid_v7(stop.id.text()) || !std::isfinite(stop.offset) ||
        stop.offset < 0 || stop.offset > 1 || !valid_color(stop.color) || !valid_gradient_stop_shape(stop) ||
        std::ranges::count(stops, stop.id, &GradientStop::id) != 1) return false;
  return true;
}

inline std::string noise_texture_stop_field(const Uuid& id, std::string_view field) {
  return "ramp.stop." + id.text() + "." + std::string(field);
}

inline bool valid_effect_ramp_sampling(const SampledGradientIntent& sampling) {
  const auto& samples = sampling.raw_stops;
  return samples.size() >= 2 && samples.size() <= 1024 && sampling.color_count >= 2 &&
      sampling.color_count <= std::min<std::size_t>(256, samples.size()) &&
      std::ranges::is_sorted(samples, {}, &GradientSample::offset) &&
      std::ranges::all_of(samples, [](const auto& sample) {
        return std::isfinite(sample.offset) && sample.offset >= 0 && sample.offset <= 1 &&
            valid_color(sample.color);
      });
}
} // namespace vecto::core
