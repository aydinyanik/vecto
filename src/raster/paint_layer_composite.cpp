#include "paint_layer_composite.hpp"
#include "vecto/core/color.hpp"

#include <algorithm>
#include <cmath>
#include <initializer_list>

namespace vecto::core::paint_composite {
namespace {

enum class Kind { normal, add, separable };

Kind kind_of(BlendMode mode) noexcept {
  using enum BlendMode;
  switch (mode) {
    case add: return Kind::add;
    case pigment: case darken: case multiply: case color_burn: case linear_burn: case lighten: case screen:
    case color_dodge: case overlay: case soft_light: case hard_light: case vivid_light: case linear_light:
    case pin_light: case hard_mix: case difference: case exclusion: case subtract: case divide: case average:
    case negation: case reflect: case glow: case contrast_negate: return Kind::separable;
    default: return Kind::normal;
  }
}

float burn(float d, float s) noexcept { return std::abs(d - 1.F) <= 1e-5F ? 1.F : std::abs(s) <= 1e-5F ? 0.F : 1.F - std::min(1.F, (1.F - d) / s); }
float dodge(float d, float s) noexcept { return std::abs(d) <= 1e-5F ? 0.F : std::abs(s - 1.F) <= 1e-5F ? 1.F : std::min(1.F, d / (1.F - s)); }
float hard(float control, float other) noexcept {
  const float t = 2 * control;
  return control <= .5F ? other * t : other + (t - 1) - other * (t - 1);
}
float vivid(float s, float d) noexcept { return s < .5F ? burn(d, 2 * s) : dodge(d, 2 * (s - .5F)); }

// B(s, d) of straight source and backdrop colors, as the renderer blends them.
float blend(BlendMode mode, float s, float d) noexcept {
  using enum BlendMode;
  switch (mode) {
    case pigment: return std::sqrt(std::max(0.F, s * d));
    case darken: return std::min(s, d);
    case multiply: return s * d;
    case color_burn: return d >= 1.F ? 1.F : s <= 0.F ? 0.F : 1.F - std::min(1.F, (1.F - d) / s);
    case linear_burn: return std::max(0.F, s + d - 1);
    case lighten: return std::max(s, d);
    case screen: return s + d - s * d;
    case color_dodge: return d <= 0.F ? 0.F : s >= 1.F ? 1.F : std::min(1.F, d / (1 - s));
    case overlay: return hard(d, s);
    case soft_light: {
      if (s <= .5F) return d - (1 - 2 * s) * d * (1 - d);
      const float lifted = d <= .25F ? ((16 * d - 12) * d + 4) * d : std::sqrt(d);
      return d + (2 * s - 1) * (lifted - d);
    }
    case hard_light: return hard(s, d);
    case vivid_light: return vivid(s, d);
    case linear_light: return std::clamp(d + 2 * s - 1, 0.F, 1.F);
    case pin_light: return s < .5F ? std::min(d, 2 * s) : std::max(d, 2 * s - 1);
    case hard_mix: return s + d >= .99999F ? 1.F : 0.F;
    case difference: return std::abs(s - d);
    case exclusion: return s + d - 2 * s * d;
    case subtract: return std::max(0.F, d - s);
    case divide: return s <= 1e-5F ? 1.F : std::min(1.F, d / s);
    case average: return .5F * (s + d);
    case negation: return 1 - std::abs(1 - s - d);
    case reflect: return s >= .99999F ? 1.F : std::min(1.F, d * d / (1 - s));
    case glow: return d >= .99999F ? 1.F : std::min(1.F, s * s / (1 - d));
    case contrast_negate: return std::clamp(.5F - 2 * (s - .5F) * (d - .5F), 0.F, 1.F);
    default: return s;
  }
}

float blend(BlendMode mode, BlendModeSpace space, float s, float d) noexcept {
  if (space == BlendModeSpace::linear) return blend(mode, s, d);
  const auto encode = [](float v) { return static_cast<float>(working_to_srgb(v)); };
  return static_cast<float>(srgb_to_working(blend(mode, encode(s), encode(d))));
}

// One premultiplied channel of a separable mode.
float channel(BlendMode mode, BlendModeSpace space, float sc, float sa, float dc, float da) noexcept {
  const float s = sa > 0.F ? sc / sa : 0.F, d = da > 0.F ? dc / da : 0.F;
  return sc * (1 - da) + dc * (1 - sa) + sa * da * blend(mode, space, s, d);
}

// The straight source color nearest `start` whose channel lands nearest
// `target`. Every mode is monotonic in s on each side of `start` except
// Difference and Negation, which turn at one kink; the search stops there.
float solve_channel(BlendMode mode, BlendModeSpace space, float target, float start, float sa, float dc, float da,
                    float& error) noexcept {
  const auto miss = [&](float s) { return channel(mode, space, s * sa, sa, dc, da) - target; };
  const float d = da > 0.F ? dc / da : 0.F;
  const float kink = mode == BlendMode::difference ? d
      : mode == BlendMode::negation
          ? (space == BlendModeSpace::linear ? 1.F - d
              : static_cast<float>(srgb_to_working(1.0 - working_to_srgb(d))))
          : -1.F;
  float best = start;
  error = std::abs(miss(start));
  if (error <= 1e-6F) return best;
  for (const float end : {0.F, 1.F}) {
    float lo = start;
    float hi = kink > std::min(start, end) && kink < std::max(start, end) ? kink : end;
    const float at_lo = miss(lo), at_hi = miss(hi);
    float s = std::abs(at_hi) < std::abs(at_lo) ? hi : lo;
    if ((at_lo < 0.F) != (at_hi < 0.F)) {
      for (int i = 0; i < 16; ++i) {
        const float mid = .5F * (lo + hi);
        ((miss(mid) < 0.F) == (at_lo < 0.F) ? lo : hi) = mid;
      }
      s = .5F * (lo + hi);
    }
    if (const float e = std::abs(miss(s)); e < error - 1e-7F) { best = s; error = e; }
  }
  return best;
}

// Alpha follows the target unless the backdrop is opaque, where it is free and
// the layer keeps its own unless the colors need more.
constexpr float kOpaque = 1.F - 1.F / 1024;

PaintPixel solve_normal(const PaintPixel& target, float sa, float opacity, const PaintPixel& under) noexcept {
  if (under[3] < kOpaque) {
    sa = (target[3] - under[3]) / (1 - under[3]);
  } else {
    for (std::size_t c = 0; c < 3; ++c) {
      if (under[c] > 0.F) sa = std::max(sa, 1 - target[c] / under[c]);
      if (under[c] < 1.F) sa = std::max(sa, (target[c] - under[c]) / (1 - under[c]));
    }
  }
  sa = std::clamp(sa, 0.F, opacity);
  PaintPixel out{0, 0, 0, sa};
  for (std::size_t c = 0; c < 3; ++c) out[c] = std::clamp(target[c] - under[c] * (1 - sa), 0.F, sa);
  return out;
}

PaintPixel solve_add(const PaintPixel& target, float sa, float opacity, const PaintPixel& under) noexcept {
  if (under[3] < kOpaque && target[3] < 1.F) sa = target[3] - under[3];
  else
    for (std::size_t c = 0; c < 3; ++c) sa = std::max(sa, target[c] - under[c]);
  sa = std::clamp(sa, 0.F, opacity);
  PaintPixel out{0, 0, 0, sa};
  for (std::size_t c = 0; c < 3; ++c) out[c] = std::clamp(target[c] - under[c], 0.F, sa);
  return out;
}

PaintPixel solve_separable(BlendMode mode, BlendModeSpace space, const PaintPixel& target, const PaintPixel& pixel, float sa,
                           float opacity, const PaintPixel& under) noexcept {
  const bool opaque = under[3] >= kOpaque;
  sa = std::clamp(opaque ? sa : (target[3] - under[3]) / (1 - under[3]), 0.F, opacity);
  PaintPixel out{};
  const auto attempt = [&] {
    float worst = 0;
    for (std::size_t c = 0; c < 3; ++c) {
      const float start = pixel[3] > 0.F ? std::clamp(pixel[c] / pixel[3], 0.F, 1.F)
          : under[3] > 0.F ? std::clamp(under[c] / under[3], 0.F, 1.F) : 0.F;
      float error = 0;
      out[c] = sa * solve_channel(mode, space, target[c], start, sa, under[c], under[3], error);
      worst = std::max(worst, error);
    }
    out[3] = sa;
    return worst;
  };
  // Over an opaque backdrop a layer too faint to reach the target is given its
  // full opacity rather than leave the effect undone.
  if (attempt() > 1.F / 1024 && opaque && sa < opacity) {
    sa = opacity;
    (void)attempt();
  }
  return out;
}

}  // namespace

PaintPixel visible(const Layer& layer, const PaintPixel& pixel, const PaintPixel& under) noexcept {
  PaintPixel s{};
  for (std::size_t c = 0; c < 4; ++c) s[c] = pixel[c] * layer.opacity;
  PaintPixel out{};
  switch (kind_of(layer.mode)) {
    case Kind::normal:
      for (std::size_t c = 0; c < 4; ++c) out[c] = s[c] + under[c] * (1 - s[3]);
      break;
    case Kind::add:
      for (std::size_t c = 0; c < 4; ++c) out[c] = std::min(1.F, s[c] + under[c]);
      break;
    case Kind::separable:
      for (std::size_t c = 0; c < 3; ++c) out[c] = channel(layer.mode, layer.space, s[c], s[3], under[c], under[3]);
      out[3] = s[3] + under[3] - s[3] * under[3];
      break;
  }
  return out;
}

PaintPixel solve(const Layer& layer, const PaintPixel& target, const PaintPixel& pixel, const PaintPixel& under) noexcept {
  const float opacity = layer.opacity;
  if (opacity <= 1e-6F) return pixel;
  const float sa = pixel[3] * opacity;
  PaintPixel s{};
  switch (kind_of(layer.mode)) {
    case Kind::normal: s = solve_normal(target, sa, opacity, under); break;
    case Kind::add: s = solve_add(target, sa, opacity, under); break;
    case Kind::separable: s = solve_separable(layer.mode, layer.space, target, pixel, sa, opacity, under); break;
  }
  PaintPixel out{};
  out[3] = std::min(1.F, s[3] / opacity);
  for (std::size_t c = 0; c < 3; ++c) out[c] = std::clamp(s[c] / opacity, 0.F, out[3]);
  return out;
}

}  // namespace vecto::core::paint_composite
