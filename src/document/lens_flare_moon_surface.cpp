#include "lens_flare_texture_canvas.hpp"
#include "vecto/core/lens_flare_textures.hpp"

#include <algorithm>
#include <cmath>
#include <vector>

// The Moon element's surface: one seeded sphere seen from the front, baked once and lit by the
// renderer every frame, so Phase never bakes again. The sun always stands on the +u side of the
// disc (Rotation turns the whole disc), which is what lets one horizon per pixel hold its shadows.
//   R  albedo, sqrt-encoded
//   GB the height's slope across the disc, companded to keep gentle plains free of banding
//   A  how high the ground blocks the sky towards +u, as a companded tangent
namespace vecto::core {
namespace {
using lens_flare_texture::Canvas;
using lens_flare_texture::hash;
using lens_flare_texture::kPi;
using lens_flare_texture::mix;
using lens_flare_texture::Random;
using lens_flare_texture::smooth;

struct V3 final {
  double x{}, y{}, z{};
};
V3 operator+(V3 a, V3 b) noexcept { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
V3 operator*(V3 a, double s) noexcept { return {a.x * s, a.y * s, a.z * s}; }
double dot(V3 a, V3 b) noexcept { return a.x * b.x + a.y * b.y + a.z * b.z; }
V3 unit(V3 a) noexcept { return a * (1. / std::sqrt(dot(a, a))); }

// The share of the canvas the disc spans, so its edge stays clear of the canvas edge.
constexpr double kDisc = lens_flare_moon_disc;

double lattice(std::int32_t a, std::int32_t b, std::int32_t c, std::uint32_t seed) noexcept {
  std::uint32_t x = std::uint32_t(a) * 0x9e3779b9u ^ std::uint32_t(b) * 0x85ebca6bu ^ std::uint32_t(c) * 0xc2b2ae35u ^
      seed * 0x165667b1u;
  x ^= x >> 16U;
  x *= 0x7feb352du;
  x ^= x >> 15U;
  x *= 0x846ca68bu;
  x ^= x >> 16U;
  return double(x) / 4294967296.;
}

double noise3(V3 p, std::uint32_t seed) noexcept {
  const double fx = std::floor(p.x);
  const double fy = std::floor(p.y);
  const double fz = std::floor(p.z);
  const auto ix = std::int32_t(fx);
  const auto iy = std::int32_t(fy);
  const auto iz = std::int32_t(fz);
  const double tx = p.x - fx;
  const double ty = p.y - fy;
  const double tz = p.z - fz;
  const double sx = tx * tx * (3 - 2 * tx);
  const double sy = ty * ty * (3 - 2 * ty);
  const double sz = tz * tz * (3 - 2 * tz);
  const auto at = [&](std::int32_t i, std::int32_t j, std::int32_t k) { return lattice(ix + i, iy + j, iz + k, seed); };
  const double a = mix(mix(at(0, 0, 0), at(1, 0, 0), sx), mix(at(0, 1, 0), at(1, 1, 0), sx), sy);
  const double b = mix(mix(at(0, 0, 1), at(1, 0, 1), sx), mix(at(0, 1, 1), at(1, 1, 1), sx), sy);
  return mix(a, b, sz);
}

double fbm3(V3 p, std::uint32_t seed, int octaves, double gain = .5) noexcept {
  double sum = 0;
  double weight = 1;
  double total = 0;
  for (int octave = 0; octave < octaves; ++octave) {
    sum += weight * noise3(p, seed + std::uint32_t(octave) * 101u);
    total += weight;
    weight *= gain;
    p = V3{p.x * 2.03 + 17.1, p.y * 2.03 - 9.7, p.z * 2.03 + 4.3};
  }
  return sum / total;
}

// Where the dark plains gather, as view coordinates. They only bias warped noise, so plains
// merge, wander and leave islands instead of showing circles.
struct Basin final {
  double x, y, radius, squash;
};
constexpr Basin kBasins[]{{-.62, -.2, .34, 1.2}, {-.12, .66, .23, .55}, {-.02, .18, .2, 1.},  {.38, .22, .12, .9},
                          {-.44, .42, .2, .9},   {-.3, -.52, .22, 1.3}, {.1, -.3, .13, 1.1},  {.62, .62, .1, .6},
                          {-.78, .2, .13, .7},   {-.05, -.05, .11, 1.2}};

// The basins of one Seed: turned, mirrored and nudged, so each Seed gets its own face.
class Plains final {
 public:
  explicit Plains(std::uint32_t seed) : seed_(seed) {
    const double turn = seed == 1 ? 0. : 2. * kPi * hash(seed, 1);
    const double mirror = seed != 1 && hash(seed, 2) < .5 ? -1. : 1.;
    const double c = std::cos(turn);
    const double s = std::sin(turn);
    std::uint32_t index = 0;
    for (const auto& basin : kBasins) {
      ++index;
      const double jitter_x = seed == 1 ? 0. : .22 * (hash(seed, 3, index) - .5);
      const double jitter_y = seed == 1 ? 0. : .22 * (hash(seed, 4, index) - .5);
      const double x = mirror * basin.x + jitter_x;
      const double y = basin.y + jitter_y;
      const double px = c * x - s * y;
      const double py = s * x + c * y;
      const double flat_z = std::sqrt(std::max(.02, 1. - px * px - py * py));
      centers_[index - 1] = unit(V3{px, py, flat_z});
    }
  }

  [[nodiscard]] double field(V3 n) const noexcept {
    const V3 warp{fbm3(n * 2.3, seed_ + 21, 4) - .5, fbm3(n * 2.3 + V3{5.2, 1.3, 8.1}, seed_ + 22, 4) - .5,
                  fbm3(n * 2.3 + V3{1.7, 9.2, 3.4}, seed_ + 23, 4) - .5};
    const V3 q = n + warp * .62;
    double sum = 0;
    for (std::size_t i = 0; i < std::size(kBasins); ++i) {
      const auto& basin = kBasins[i];
      const double dx = q.x - centers_[i].x;
      const double dy = (q.y - centers_[i].y) / basin.squash;
      const double dz = q.z - centers_[i].z;
      sum += std::exp(-.8 * (dx * dx + dy * dy + dz * dz) / (basin.radius * basin.radius));
    }
    return .78 * std::min(sum, 1.15) + 1.25 * (fbm3(q * 4.6, seed_ + 11, 6, .58) - .5);
  }

 private:
  std::uint32_t seed_;
  std::array<V3, std::size(kBasins)> centers_{};
};

struct Crater final {
  V3 center;
  double radius{}, depth{}, rim{}, peak{}, bright{};
  bool rays{};
  std::uint32_t id{};
};

// Power-law sizes, fewer on the plains, largest first so small ones land on top of them.
std::vector<Crater> scatter_craters(const Plains& plains, std::uint32_t seed) {
  constexpr double smallest = .0028;
  constexpr int attempts = 46000;
  std::vector<Crater> craters;
  craters.reserve(attempts);
  Random random(seed * 7919u + 3u);
  for (int i = 0; i < attempts; ++i) {
    Crater crater;
    const double z = 2. * random.next() - 1.;
    const double around = 2. * kPi * random.next();
    const double ring = std::sqrt(std::max(0., 1. - z * z));
    crater.center = {ring * std::cos(around), ring * std::sin(around), z};
    crater.radius = std::min(smallest / std::pow(std::max(random.next(), 1e-5), 1. / 1.92), .072);
    const double age = random.next();  // 0 fresh .. 1 worn down
    const double on_plain = crater.center.z > -.2 ? smooth(.47, .66, plains.field(crater.center)) : 0.;
    if (random.next() < on_plain * (crater.radius > .018 ? .93 : .72)) continue;
    const double depth_ratio = mix(.2, .055, smooth(.006, .06, crater.radius));
    const double wear = mix(1., .22, age * age);
    crater.depth = crater.radius * depth_ratio * wear * (1. - .45 * on_plain);
    crater.rim = crater.radius * .055 * wear;
    crater.peak = crater.radius > .022 ? crater.radius * .09 * wear * random.next() : 0.;
    crater.bright = age < .22 && crater.radius < .035 ? mix(.24, .03, age / .22) : 0.;
    crater.rays = crater.radius > .016 && age < .014;
    crater.id = std::uint32_t(i);
    craters.push_back(crater);
  }
  std::ranges::sort(craters, [](const Crater& a, const Crater& b) { return a.radius > b.radius; });
  return craters;
}

// One crater into the height (0) and albedo (1) channels of `terrain`.
void stamp_crater(Canvas& terrain, const Crater& crater, std::uint32_t seed) {
  const std::int32_t size = terrain.size();
  const double px = terrain.px() / kDisc;
  if (crater.center.z < -crater.radius || crater.radius / px < .7) return;
  const double outer = crater.radius * (crater.rays ? 9. : 2.6);
  const auto to_pixel = [&](double sphere) { return std::int32_t((sphere * kDisc + 1.) * .5 * size); };
  const std::int32_t x0 = std::max(0, to_pixel(crater.center.x - outer));
  const std::int32_t x1 = std::min(size - 1, to_pixel(crater.center.x + outer) + 1);
  const std::int32_t y0 = std::max(0, to_pixel(crater.center.y - outer));
  const std::int32_t y1 = std::min(size - 1, to_pixel(crater.center.y + outer) + 1);
  const bool detailed = crater.radius / px > 6.;
  const double key = double(crater.id % 997U);
  for (std::int32_t y = y0; y <= y1; ++y) {
    const double sy = terrain.u(y) / kDisc;
    for (std::int32_t x = x0; x <= x1; ++x) {
      const double sx = terrain.u(x) / kDisc;
      const double r2 = sx * sx + sy * sy;
      if (r2 >= 1.) continue;
      const V3 n{sx, sy, std::sqrt(1. - r2)};
      double t = std::acos(std::clamp(dot(n, crater.center), -1., 1.)) / crater.radius;
      if (t > outer / crater.radius) continue;
      const double around = detailed || crater.rays ? std::atan2(n.y - crater.center.y, n.x - crater.center.x) : 0.;
      if (detailed) t += .16 * (fbm3(V3{std::cos(around) * 2.5, std::sin(around) * 2.5, key}, 300, 3) - .5);
      double height = 0;
      if (t < 1.) {
        // A bowl that flattens to a floor on the large ones, with a central peak.
        const double bowl = mix(1. - t * t, 1. - t * t * t * t, smooth(.012, .05, crater.radius));
        height -= crater.depth * bowl;
        height += crater.peak * std::exp(-(t * t) / (.16 * .16));
      }
      if (t < 2.6) {
        const double side = t - 1.;
        height += crater.rim * std::exp(-(side * side) / (side < 0 ? .012 : .13));
      }
      double* value = terrain.at(x, y);
      value[0] += height;
      if (crater.bright > 0 && t < 2.2) {
        // A pale, uneven apron, not a clean disc.
        const double reach = std::max(t - .85, 0.) / .6;
        value[1] += crater.bright * 1.5 * smooth(.32, .68, fbm3(n * 60., seed + 95, 3)) * std::exp(-reach * reach);
      }
      if (crater.rays && t > .9) {
        // Faint, broad and patchy: a real ray system is a stain on the ground, not a star.
        const double ray = smooth(.5, .78, fbm3(V3{std::cos(around) * 3.2, std::sin(around) * 3.2, key}, 310, 3));
        value[1] += .13 * ray * fbm3(n * 34., seed + 91, 3) * std::exp(-(t - 1.) / 2.4);
      }
    }
  }
}

std::uint8_t to_byte(double value) noexcept { return std::uint8_t(std::lround(255. * std::clamp(value, 0., 1.))); }

// Slopes span orders of magnitude: this keeps the gentle ones from banding at 8 bits. The
// renderer undoes it with a = s^2, g = a / (1 - a).
double compand(double value) noexcept {
  const double magnitude = std::abs(value);
  const double squeezed = std::sqrt(magnitude / (1. + magnitude));
  return value < 0 ? -squeezed : squeezed;
}
} // namespace

LensFlareTexturePixels generate_lens_flare_moon_surface(std::int32_t size, std::int32_t seed_value,
                                                        const std::atomic<bool>* cancel) {
  size = std::clamp(size, 16, 2048);
  const auto seed = std::uint32_t(std::max(seed_value, 0));
  const auto cancelled = [cancel] { return cancel && cancel->load(std::memory_order_relaxed); };
  const Plains plains(seed);

  // Height, albedo.
  Canvas terrain(size, 3);
  terrain.each([&](double u, double v, double* value) {
    if (cancelled()) return;
    const double sx = u / kDisc;
    const double sy = v / kDisc;
    const double r2 = sx * sx + sy * sy;
    if (r2 >= 1.) return;
    const V3 n{sx, sy, std::sqrt(1. - r2)};
    const double field = plains.field(n);
    const double shore = .17 * (fbm3(n * 24., seed + 31, 4, .6) - .5);
    const double plain_amount = smooth(.42, .74, field + shore);
    const double broad = fbm3(n * 2.6, seed + 40, 4);
    const double patch = fbm3(n * 9., seed + 50, 5, .6);
    const double fine = fbm3(n * 46., seed + 60, 4, .55);
    // Highlands carry pale, patchy ground; plains are darkest in their middles, and mottled.
    const double pale = smooth(.52, .74, fbm3(n * 13., seed + 55, 5, .62));
    const double highland = .45 + .3 * (broad - .5) + .36 * (patch - .5) + .16 * (fine - .5) + .3 * pale;
    const double deep = smooth(.62, 1.05, field);
    const double plain = mix(.26, .17, deep) + .08 * (broad - .5) + .26 * (patch - .5) + .07 * (fine - .5);
    value[1] = mix(highland, plain, plain_amount);
    const double rough =
        .017 * (fbm3(n * 6., seed + 70, 5, .55) - .5) + .0032 * (fbm3(n * 42., seed + 80, 4, .55) - .5);
    value[0] = rough * (1. - .8 * plain_amount) - .0014 * smooth(.3, .95, field);
  });

  for (const auto& crater : scatter_craters(plains, seed)) {
    if (cancelled()) return {};
    stamp_crater(terrain, crater, seed);
  }

  // Slopes and the horizon towards the sun's side, marched over the height.
  const double px = terrain.px() / kDisc;
  const auto height_at = [&terrain, size](double fx, std::int32_t y) {
    const std::int32_t ix = std::clamp(std::int32_t(fx), 0, size - 2);
    return mix(terrain.at(ix, y)[0], terrain.at(ix + 1, y)[0], fx - ix);
  };
  Canvas shading(size, 3);
  shading.each([&](double u, double v, double* value) {
    if (cancelled()) return;
    const auto x = std::int32_t(std::lround((u + 1.) * .5 * size - .5));
    const auto y = std::int32_t(std::lround((v + 1.) * .5 * size - .5));
    const double sx = u / kDisc;
    const double sy = v / kDisc;
    const double r2 = sx * sx + sy * sy;
    if (r2 >= 1. || x < 1 || y < 1 || x > size - 2 || y > size - 2) return;
    const double z = std::sqrt(1. - r2);
    value[0] = (terrain.at(x + 1, y)[0] - terrain.at(x - 1, y)[0]) / (2. * px);
    value[1] = (terrain.at(x, y + 1)[0] - terrain.at(x, y - 1)[0]) / (2. * px);
    const double start = terrain.at(x, y)[0];
    double horizon = 0;
    double travelled = px * 1.2;
    for (int step = 0; step < 40 && travelled < .45; ++step) {
      const double fx = x + travelled / px;
      if (fx > size - 2) break;
      // Image distance is foreshortened near the limb: on the ground the ray has come further.
      // The ground also falls away by the curvature, so the horizon drops along the ray.
      const double ground = travelled / std::max(z, .18);
      horizon = std::max(horizon, (height_at(fx, y) - start - .5 * ground * ground) / ground);
      travelled = travelled * 1.17 + px * .6;
    }
    value[2] = horizon;
  });

  if (cancelled()) return {};
  LensFlareTexturePixels pixels{size, size, 4, std::vector<std::uint8_t>(std::size_t(size) * std::size_t(size) * 4U)};
  std::size_t out = 0;
  for (std::int32_t y = 0; y < size; ++y) {
    for (std::int32_t x = 0; x < size; ++x) {
      const double* surface = terrain.at(x, y);
      const double* slope = shading.at(x, y);
      pixels.bytes[out++] = to_byte(std::sqrt(std::clamp(surface[1], 0., 1.)));
      pixels.bytes[out++] = to_byte(.5 + .5 * compand(slope[0]));
      pixels.bytes[out++] = to_byte(.5 + .5 * compand(slope[1]));
      pixels.bytes[out++] = to_byte(compand(slope[2]));
    }
  }
  return pixels;
}
} // namespace vecto::core
