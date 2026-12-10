#pragma once

#include "lens_flare_texture_canvas.hpp"

#include <array>
#include <cstdint>

// The marks the lens-surface textures are drawn with (specks, broken hairlines, tapered
// strokes, cloth swirls), and the generators of the textures split out of
// lens_flare_textures_surface.cpp. Values are the mask, 0 clean .. 1 fully dirty.
namespace vecto::core::lens_flare_texture {
inline void screen(double* out, double value) noexcept { out[0] = 1. - (1. - out[0]) * (1. - clamp01(value)); }
inline void lighten(double* out, double value) noexcept { out[0] = std::max(out[0], value); }
[[nodiscard]] inline double log_range(Random& random, double low, double high) {
  return low * std::pow(high / low, random.next());
}

// Moves a hand-placed value for any seed but the first, so seed 1 keeps its drawing.
class Nudge final {
 public:
  explicit Nudge(const Canvas& canvas) noexcept : random_(canvas.variant() + 977u), moved_(canvas.variant() != 0) {}
  [[nodiscard]] double operator()(double value, double reach) noexcept {
    const double offset = random_.signed_unit() * reach;
    return moved_ ? value + offset : value;
  }

 private:
  Random random_;
  bool moved_;
};

// A soft speck: a disc of `radius` (at least `minimum`, energy kept) with a rim when
// out of focus (`rim` > 0).
void speck(Canvas& canvas, double u, double v, double radius, double strength, double rim);

// A grain of dust: a speck with its own squashed, uneven outline, so no two read as the
// same round dot.
void dust_grain(Canvas& canvas, double u, double v, double radius, double strength, Random& random);

// Dust out of focus: a faint soft blur with no rim, because rims read as bubbles.
void dust_blur(Canvas& canvas, double u, double v, double radius, double strength);

// A few thin curved fibres scattered over the surface.
void dust_fibres(Canvas& canvas, Random& random, int count);
// A thin, slightly curved line (a quadratic curve a..c..b) broken into dashes by
// noise, splatted as small Gaussians, `lighten` blended.
void hairline(Canvas& canvas, const std::array<double, 6>& curve, double width, double strength, std::uint32_t seed);

// A continuous straight line from a to b, its width and strength running from the first
// to the second value; a width below a pixel keeps its energy.
struct Stroke final {
  double from_u, from_v, to_u, to_v;
  double width_from, width_to;
  double strength_from, strength_to;
};
void stroke(Canvas& canvas, const Stroke& line);

// Streaks a cloth leaves along the circles of a cleaning motion, for a pixel `r` from the
// swirl's centre at angle `turn` (in turns). Angles run along the periodic axis of the
// noise, so no seam shows at +-180 degrees.
[[nodiscard]] inline double swirl_streaks(double r, double turn, double radius, std::uint32_t seed) noexcept {
  const double warp = 9. * noise(turn * 4., r * 2., seed, 4) + 3. * noise(turn * 9., r * 5., seed + 1u, 9);
  const double streak = noise(turn * 6., r * 220. + warp, seed + 3u, 6);
  // Arcs broken into pieces, as a cloth leaves them.
  const double pieces = smooth(.45, .7, noise(turn * 18., r * 9., seed + 5u, 18));
  const double mask = smooth(radius, radius * .3, r) * smooth(.02, .15, r);
  return mask * pieces * std::pow(streak, 3.);
}

// lens_flare_textures_surface_wear.cpp: variations of the everyday surfaces.
void fine_dust(Canvas&);
void heavy_dust(Canvas&);
void thumb_smudge(Canvas&);
void hairline_scratches(Canvas&);
void deep_gouges(Canvas&);
void wipe_streaks(Canvas&);
void breath_fog(Canvas&);
void tight_swirls(Canvas&);
void pollen_clumps(Canvas&);
void stray_hairs(Canvas&);
void oil_slick(Canvas&);
void peeling_coating(Canvas&);
void lens_fungus(Canvas&);

// lens_flare_textures_surface_frost.cpp: a frozen front element.
void frost_ferns(Canvas&);
void hoarfrost(Canvas&);
void cracked_ice(Canvas&);
void frozen_over(Canvas&);
} // namespace vecto::core::lens_flare_texture
