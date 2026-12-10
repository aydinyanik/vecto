#pragma once

#include "vecto/core/blend_color_interpolation.hpp"
#include "vecto/core/color_animation.hpp"
#include "vecto/core/material.hpp"

#include <algorithm>
#include <vector>

namespace vecto::core {

// Spatial ramps interpolate stops in the gradient's authored color space
// (CPANEL-004; shortest OKLCH hue route by default). CMYK ink-space interpolation
// is specific to animation keys, not spatial gradients.
// Weight the color contribution by alpha so hidden RGB in a transparent stop
// cannot tint its visible neighbor. Compositing still receives linear premul RGBA.
[[nodiscard]] inline Color interpolate_gradient_color(
    Color from, Color to, double t, BlendColorSpace space = BlendColorSpace::oklch,
    bool longest_hue_route = false) noexcept {
  if (t <= 0.0) return from;
  if (t >= 1.0) return to;
  if (from == to && (!longest_hue_route || (space != BlendColorSpace::oklch && space != BlendColorSpace::lch))) return from;
  const double alpha = std::lerp(from.alpha, to.alpha, t);
  if (alpha <= 0.0) return {0.0, 0.0, 0.0, 0.0, ColorSpace::linear_srgb};
  if (space != BlendColorSpace::oklch) return BlendColorInterpolator{from, to, space, longest_hue_route}.sample(t);
  auto color = interpolate_oklch_color(from, to, t * to.alpha / alpha,
      longest_hue_route ? ColorHueRoute::longest : ColorHueRoute::shortest);
  color.alpha = alpha;
  return color;
}

// The ramp as linearly blended samples, for previews and formats that only blend
// encoded sRGB stops linearly: shaped sections, and linear sections whose authored
// interpolation is not a plain sRGB blend, are sampled `steps` times; a section
// into a Sharp stop ends in a coincident pair. Stops are ordered by offset first.
[[nodiscard]] inline std::vector<GradientSample> linearized_gradient_stops(
    std::vector<GradientStop> stops, int steps = 12, BlendColorSpace space = BlendColorSpace::oklch,
    bool longest_hue_route = false) {
  std::ranges::stable_sort(stops, {}, &GradientStop::offset);
  std::vector<GradientSample> samples;
  for (std::size_t index = 0; index < stops.size(); ++index) {
    const auto& stop = stops[index];
    samples.push_back({stop.offset, stop.color});
    if (index + 1 == stops.size()) break;
    const auto& next = stops[index + 1];
    if (next.interpolation == GradientStopInterpolation::sharp) {
      samples.push_back({next.offset, stop.color});
      continue;
    }
    const bool plain_srgb_blend = space == BlendColorSpace::srgb &&
        stop.color.space == ColorSpace::srgb && next.color.space == ColorSpace::srgb &&
        stop.color.alpha == next.color.alpha;
    if (next.interpolation == GradientStopInterpolation::linear && next.midpoint == 0.5 &&
        plain_srgb_blend) continue;
    for (int step = 1; step < steps; ++step) {
      const double amount = static_cast<double>(step) / steps;
      samples.push_back({std::lerp(stop.offset, next.offset, amount),
                         interpolate_gradient_color(stop.color, next.color, gradient_stop_blend(next, amount),
                                                    space, longest_hue_route)});
    }
  }
  return samples;
}

}  // namespace vecto::core
