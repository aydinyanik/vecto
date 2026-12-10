#pragma once

#include "vecto/core/lens_flare.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

// Building blocks of the procedural Lens Flare texture libraries (lens_flare_textures_*.cpp):
// deterministic hashes and noise, a seeded random sequence, and a float canvas with
// row-parallel per-pixel passes and serial splats. Coordinates are normalised: u and v
// run from -1 to 1 across the square canvas (v down), one pixel is `px` wide.
namespace vecto::core::lens_flare_texture {
inline constexpr double kPi = 3.14159265358979323846;

[[nodiscard]] inline double clamp01(double value) noexcept { return std::clamp(value, 0., 1.); }
[[nodiscard]] inline double mix(double a, double b, double t) noexcept { return a + (b - a) * t; }
[[nodiscard]] inline double smooth(double edge0, double edge1, double value) noexcept {
  const double t = clamp01((value - edge0) / (edge1 - edge0));
  return t * t * (3. - 2. * t);
}

// Integer hash to [0, 1) (a lowbias32 finaliser over the combined inputs).
[[nodiscard]] inline double hash(std::uint32_t a, std::uint32_t b = 0, std::uint32_t c = 0) noexcept {
  std::uint32_t x = a * 0x9e3779b9u ^ (b + 0x7f4a7c15u) * 0x85ebca6bu ^ (c + 0x165667b1u) * 0xc2b2ae35u;
  x ^= x >> 16U;
  x *= 0x7feb352du;
  x ^= x >> 15U;
  x *= 0x846ca68bu;
  x ^= x >> 16U;
  return double(x) * (1. / 4294967296.);
}

// Smooth value noise on the integer lattice, 0..1; `period` > 0 wraps x (angular noise).
[[nodiscard]] inline double noise(double x, double y, std::uint32_t seed, std::int32_t period = 0) noexcept {
  const double fx = std::floor(x);
  const double fy = std::floor(y);
  auto ix = std::int32_t(fx);
  const auto iy = std::int32_t(fy);
  const double tx = x - fx;
  const double ty = y - fy;
  const double sx = tx * tx * (3. - 2. * tx);
  const double sy = ty * ty * (3. - 2. * ty);
  const auto wrap = [period](std::int32_t i) {
    return period > 0 ? std::uint32_t(((i % period) + period) % period) : std::uint32_t(i);
  };
  const auto at = [&](std::int32_t i, std::int32_t j) { return hash(wrap(i), std::uint32_t(j), seed); };
  const double a = mix(at(ix, iy), at(ix + 1, iy), sx);
  const double b = mix(at(ix, iy + 1), at(ix + 1, iy + 1), sx);
  return mix(a, b, sy);
}

// Fractal sum of `octaves` noise layers, normalised to 0..1.
[[nodiscard]] inline double fbm(double x, double y, std::uint32_t seed, int octaves, double gain = .5) noexcept {
  double sum = 0;
  double weight = 1;
  double total = 0;
  for (int octave = 0; octave < octaves; ++octave) {
    sum += weight * noise(x, y, seed + std::uint32_t(octave) * 101u);
    total += weight;
    weight *= gain;
    x = x * 2.03 + 17.1;
    y = y * 2.03 - 9.7;
  }
  return sum / total;
}

// Distance to the nearest and second-nearest feature point of a jittered grid (Worley).
struct Cells final {
  double nearest{}, second{};
};
[[nodiscard]] inline Cells cells(double x, double y, std::uint32_t seed) noexcept {
  const double fx = std::floor(x);
  const double fy = std::floor(y);
  Cells result{9., 9.};
  for (int j = -1; j <= 1; ++j)
    for (int i = -1; i <= 1; ++i) {
      const auto cx = std::int32_t(fx) + i;
      const auto cy = std::int32_t(fy) + j;
      const double px = cx + hash(std::uint32_t(cx), std::uint32_t(cy), seed);
      const double py = cy + hash(std::uint32_t(cx), std::uint32_t(cy), seed + 1u);
      const double d = std::hypot(px - x, py - y);
      if (d < result.nearest) {
        result.second = result.nearest;
        result.nearest = d;
      } else if (d < result.second) {
        result.second = d;
      }
    }
  return result;
}

// A seeded random sequence (splitmix64) for placing splats.
class Random final {
 public:
  explicit Random(std::uint64_t seed) noexcept : state_(seed * 0x9e3779b97f4a7c15ULL + 0x632be59bd9b4e019ULL) {}
  [[nodiscard]] double next() noexcept {
    std::uint64_t z = (state_ += 0x9e3779b97f4a7c15ULL);
    z = (z ^ (z >> 30U)) * 0xbf58476d1ce4e5b9ULL;
    z = (z ^ (z >> 27U)) * 0x94d049bb133111ebULL;
    z ^= z >> 31U;
    return double(z >> 11U) * (1. / 9007199254740992.);
  }
  [[nodiscard]] double range(double low, double high) noexcept { return low + (high - low) * next(); }
  [[nodiscard]] double signed_unit() noexcept { return 2. * next() - 1.; }

 private:
  std::uint64_t state_;
};

// Linear RGB of a spectral position, 0 red .. 1 violet, roughly equal in luminance
// (a smooth piecewise fit; not a colorimetric spectrum).
struct Rgb final {
  double r{}, g{}, b{};
};
[[nodiscard]] inline Rgb spectrum(double t) noexcept {
  t = clamp01(t);
  const auto bump = [](double x, double centre, double width) {
    const double d = (x - centre) / width;
    return std::max(0., 1. - d * d);
  };
  return {bump(t, .1, .38) + .35 * bump(t, .95, .18), bump(t, .5, .32), bump(t, .82, .3)};
}

// A float canvas of `channels` (1 or 3) per pixel over the square [-1, 1]^2.
class Canvas final {
 public:
  // `seed` picks the variant a lens-surface generator draws; seed 1 is variant 0.
  Canvas(std::int32_t size, std::int32_t channels, std::int32_t seed = 1);
  [[nodiscard]] std::int32_t size() const noexcept { return size_; }
  [[nodiscard]] std::int32_t channels() const noexcept { return channels_; }
  [[nodiscard]] double px() const noexcept { return 2. / size_; }
  // Added to a generator's fixed noise and random seeds: 0 keeps the first drawing.
  [[nodiscard]] std::uint32_t variant() const noexcept { return variant_; }
  [[nodiscard]] double* at(std::int32_t x, std::int32_t y) noexcept {
    return values_.data() + (std::size_t(y) * std::size_t(size_) + std::size_t(x)) * std::size_t(channels_);
  }
  [[nodiscard]] double u(std::int32_t x) const noexcept { return (x + .5) * px() - 1.; }

  // Every pixel through `shade(u, v, value*)` (adds to or overwrites the pixel's values),
  // rows split across up to eight threads.
  template <class Shade>
  void each(const Shade& shade);
  // Pixels within `radius` of (cu, cv) through `shade(du, dv, value*)`, serially.
  template <class Shade>
  void splat(double cu, double cv, double radius, const Shade& shade);

  // RGBA8 with sqrt-encoded channels, scaled so the brightest channel reaches 1.
  [[nodiscard]] std::vector<std::uint8_t> encode_radiance() const;
  // One byte per pixel, the value clamped to 0..1.
  [[nodiscard]] std::vector<std::uint8_t> encode_mask() const;

 private:
  void rows(std::int32_t count, const void* context, void (*run)(const void*, std::int32_t, std::int32_t));
  std::int32_t size_, channels_;
  std::uint32_t variant_;
  std::vector<double> values_;
};

template <class Shade>
void Canvas::each(const Shade& shade) {
  struct Context final {
    Canvas* canvas;
    const Shade* shade;
  } context{this, &shade};
  rows(size_, &context, [](const void* raw, std::int32_t first, std::int32_t end) {
    const auto& c = *static_cast<const Context*>(raw);
    for (std::int32_t y = first; y < end; ++y) {
      const double v = c.canvas->u(y);
      for (std::int32_t x = 0; x < c.canvas->size_; ++x) (*c.shade)(c.canvas->u(x), v, c.canvas->at(x, y));
    }
  });
}

template <class Shade>
void Canvas::splat(double cu, double cv, double radius, const Shade& shade) {
  const double scale = .5 * size_;
  const auto first_x = std::max(0, std::int32_t(std::floor((cu - radius + 1.) * scale)));
  const auto end_x = std::min(size_, std::int32_t(std::ceil((cu + radius + 1.) * scale)) + 1);
  const auto first_y = std::max(0, std::int32_t(std::floor((cv - radius + 1.) * scale)));
  const auto end_y = std::min(size_, std::int32_t(std::ceil((cv + radius + 1.) * scale)) + 1);
  for (std::int32_t y = first_y; y < end_y; ++y)
    for (std::int32_t x = first_x; x < end_x; ++x) shade(u(x) - cu, u(y) - cv, at(x, y));
}

// Distance from (x, y) to the segment a..b.
[[nodiscard]] inline double segment_distance(double x, double y, double ax, double ay, double bx, double by) noexcept {
  const double dx = bx - ax;
  const double dy = by - ay;
  const double length = dx * dx + dy * dy;
  const double t = length > 0 ? clamp01(((x - ax) * dx + (y - ay) * dy) / length) : 0.;
  return std::hypot(x - ax - t * dx, y - ay - t * dy);
}

// A regular aperture's edge radius at angle `a` (1 at the blade midpoints' circle
// scaled so the corners touch 1): `blades` 0 is a circle; `curve` 0..1 bows the
// blades out towards the circle.
[[nodiscard]] inline double aperture_edge(double a, int blades, double rotation, double curve) noexcept {
  if (blades < 3) return 1.;
  const double sector = 2. * kPi / blades;
  double local = std::fmod(a - rotation, sector);
  if (local < 0) local += sector;
  const double polygon = std::cos(kPi / blades) / std::cos(local - .5 * sector);
  return mix(polygon, 1., curve);
}

// The generators (lens_flare_textures_optical.cpp, lens_flare_textures_surface.cpp)
// draw into a cleared canvas: 3 channels of linear radiance, or 1 channel of mask.
void draw_optical_texture(std::size_t index, Canvas&);
void draw_surface_texture(LensFlareSurface, Canvas&);
} // namespace vecto::core::lens_flare_texture
