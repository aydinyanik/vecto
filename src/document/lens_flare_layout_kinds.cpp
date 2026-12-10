#include "lens_flare_layout_kinds.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

// Draw instances of the LF-2a element kinds. Lengths scale with the Size macro;
// internal reflections (Ring, Hoop, Iris, Caustic) also follow the Ghosts macro.
namespace vecto::core {
namespace {
constexpr double kRadians = std::numbers::pi / 180.;

double hash01(std::uint32_t seed, std::uint32_t index, std::uint32_t channel) noexcept {
  std::uint32_t value = seed * 2654435761u + index * 2246822519u + channel * 3266489917u + 374761393u;
  value ^= value >> 15;
  value *= 0x2c1b3c6du;
  value ^= value >> 12;
  value *= 0x297a2d39u;
  value ^= value >> 15;
  return double(value) / 4294967296.;
}

Point on_axis(const EvaluatedLensFlare& flare, double d) noexcept { return lens_flare_on_axis(flare, d); }

bool reaches_frame(const EvaluatedLensFlare& flare, Point center, double reach) noexcept {
  return lens_flare_reaches_frame(flare, center, reach);
}

LensFlareInstance base(const LensFlareElement& element, LensFlareInstanceKind kind, double energy) {
  LensFlareInstance instance;
  instance.kind = kind;
  instance.element = element.id;
  instance.color = element.color;
  instance.occlusion_response = element.occlusion_response;
  instance.energy = energy;
  return instance;
}

// Ring and Hoop: a thin, chromatic circle around an axis point. A Hoop keeps only
// the arc from Arc Start to Arc End, around the direction to the light with Face
// Light (it sweeps around the Lens Center with the light), else around the frame's
// right. Side Falloff fades the side away from the light; a ring centred on the
// light fades its side away from the Lens Center. It grows from half-way to a frame
// corner (the lens rim clips the ring as the light moves out), so a light nearer the
// centre keeps the ring whole.
void add_ring(EvaluatedLensFlare& flare, const LensFlareElement& element, const LensFlareLightValues& light,
              double energy) {
  auto ring = base(element, LensFlareInstanceKind::ring, energy * light.ghosts);
  ring.center = on_axis(flare, element.axis);
  ring.follow = element.axis;
  ring.radius = element.radius * light.size;
  ring.extent = element.ring_width * light.size;
  ring.softness = element.softness;
  ring.chroma = element.chromatic_spread * light.chromatic;
  if (element.chromatic_growth > 0) ring.chroma *= lens_flare_off_axis_factor(flare, element.chromatic_growth);
  ring.aspect = 1. / (1. + .6 * light.anamorphic);
  const double dx = flare.light.x - ring.center.x;
  const double dy = flare.light.y - ring.center.y;
  const double length = std::hypot(dx, dy);
  ring.axis = length > 1e-9 ? Point{dx / length, dy / length} : Point{1, 0};
  if (element.kind == LensFlareElementKind::hoop) {
    ring.arc = true;
    ring.arc_start = std::min(element.arc_start, element.arc_end) * kRadians;
    ring.arc_end = std::max(element.arc_start, element.arc_end) * kRadians;
    if (!element.face_light) ring.axis = Point{1, 0};
  }
  if (element.ring_side_falloff > 0) {
    const double ax = flare.light.x - flare.center.x;
    const double ay = flare.light.y - flare.center.y;
    const double off_axis = std::hypot(ax, ay);
    // Like the Off-Axis values it pivots half-way to a corner: none up to there,
    // full at the corner, so the light moving out clips the ring progressively.
    const double ramp = std::clamp(2. * lens_flare_off_axis(flare) - 1., 0., 1.);
    if (off_axis > 1e-9 && ramp > 0) {
      // Along the optical axis: away from the light for a ring short of it, outwards
      // for a ring at (or past) the light.
      const double sign = element.axis >= 1. ? 1. : -1.;
      ring.side_axis = {sign * ax / off_axis, sign * ay / off_axis};
      ring.side = element.ring_side_falloff * ramp * ramp * (3. - 2. * ramp);
    }
  }
  const double reach = ring.radius * (1. + .08 * ring.chroma) + ring.extent * 8. * (1. + 8. * ring.softness);
  if (ring.radius > 0 && ring.extent > 0 && ring.energy > 0 && reaches_frame(flare, ring.center, reach))
    flare.instances.push_back(ring);
}

// Thickness Jitter (LF-7) of a Multi-Streak's streak or a Sparkle's point: a width
// factor from 0.3 to 1.7 at 100 %, picked by Seed.
double thickness_factor(const LensFlareElement& element, std::uint32_t seed, std::uint32_t index) noexcept {
  return std::max(1. + .7 * element.thickness_jitter * (2. * hash01(seed, index, 8) - 1.), .1);
}

// Multi-Streak: Count streaks through the light, evenly turned from Angle, their
// lengths varied by Variation from Seed.
void add_multi_streak(EvaluatedLensFlare& flare, const LensFlareElement& element, const LensFlareLightValues& light,
                      double energy) {
  const auto count = std::max(element.count, 1);
  const auto seed = std::uint32_t(element.seed);
  const double growth = element.length_growth > 0 ? lens_flare_off_axis_factor(flare, element.length_growth) : 1.;
  for (std::int32_t i = 0; i < count; ++i) {
    auto streak = base(element, LensFlareInstanceKind::streak, energy * (1. + .5 * light.anamorphic * element.stretch));
    const double jitter = 1. + (hash01(seed, std::uint32_t(i), 0) - .5) * element.variation;
    streak.center = flare.light;
    streak.radius = .5 * element.length * jitter * light.size * (1. + 2.5 * light.anamorphic * element.stretch);
    streak.extent = .5 * element.thickness * light.size;
    streak.shape = element.taper;
    streak.angle = (element.angle + 180. * double(i) / double(count)) * kRadians;
    streak.chroma = .08 * light.chromatic;
    streak.energy *= 1. - .3 * element.variation * hash01(seed, std::uint32_t(i), 1);
    if (element.length_growth > 0) streak.radius *= growth;
    // Thickness Jitter (LF-7): each streak's own width.
    if (element.thickness_jitter > 0) streak.extent *= thickness_factor(element, seed, std::uint32_t(i));
    if (streak.radius > 0 && streak.extent > 0) flare.instances.push_back(streak);
  }
}

// Iris: one ghost at Axis Position with the Ghost Chain's optics.
void add_iris(EvaluatedLensFlare& flare, const LensFlareElement& element, const LensFlareLightValues& light,
              double energy) {
  auto chain = element;
  chain.count = 1;
  chain.axis_from = element.axis;
  chain.axis_to = element.axis;
  chain.size_from = element.radius;
  chain.size_to = element.radius;
  chain.ramp.clear();
  chain.coating_shift = 0;
  chain.size_dims = 0;
  chain.variation = 0;
  add_lens_flare_ghosts(flare, chain, light, energy * light.ghosts);
}

// Ray Motion: the light's offset from its neutral position, scaled so the full amount
// turns each fine ray's length over about five times across a half-diagonal. The
// renderer gives every ray its own direction through this offset.
Point ray_motion(const EvaluatedLensFlare& flare, const LensFlareElement& element) noexcept {
  if (element.ray_motion <= 0) return {};
  const Point offset = lens_flare_motion_offset(flare);
  const double scale = 5. * element.ray_motion;
  return {offset.x * scale, offset.y * scale};
}

// Starburst: fine rays of varied length plus the aperture's diffraction spikes (one
// per blade for an even count, two for an odd one; rounder blades spike less).
void add_starburst(EvaluatedLensFlare& flare, const LensFlareElement& element, const LensFlareLightValues& light,
                   double energy) {
  auto burst = base(element, LensFlareInstanceKind::star, energy);
  burst.center = flare.light;
  burst.radius = element.length * light.size;
  burst.extent = .5 * element.thickness * light.size;
  burst.aspect = 1. + .6 * light.anamorphic;
  burst.shape = .5;
  burst.angle = element.rotation * kRadians;
  burst.rays = element.rays;
  const auto blades = element.blades;
  burst.spikes = blades == 0 ? 0 : blades % 2 == 0 ? blades : 2 * blades;
  burst.spike_gain = 1.6 * (1. - .8 * element.roundness);
  burst.jitter = element.variation;
  burst.seed = double(element.seed % 65536);
  burst.motion = ray_motion(flare, element);
  if (burst.radius > 0 && burst.extent > 0) flare.instances.push_back(burst);
}

// Glint: a crisp star of Count tapered points around a tiny core.
LensFlareInstance glint(const LensFlareElement& element, Point center, double length, double width, double core,
                        double energy) {
  auto point = base(element, LensFlareInstanceKind::star, energy);
  point.center = center;
  point.radius = length;
  point.extent = width;
  point.halo = core;
  point.shape = element.taper;
  point.angle = element.angle * kRadians;
  point.spikes = std::max(element.count, 2);
  point.spike_gain = 1.8;
  return point;
}

// Motion Twinkle of one sparkle: as the light moves along the sparkle's own direction
// its phase runs through cycles; in each cycle the sparkle fades in, drifts a little
// and fades out, then shows up at a new place. Phase 0 (the neutral light position)
// is the middle of cycle 0: the static sparkle, fully on, not moved.
struct SparkleMotion final {
  std::uint32_t seed{};  // the hash stream of the sparkle's place (the element seed in cycle 0)
  double gain{1.};
  double drift{};        // -1 .. 1 across the cycle, 0 in its middle
  double turn{};         // drift direction
};
SparkleMotion sparkle_motion(std::uint32_t seed, std::uint32_t index, double amount, Point offset) noexcept {
  SparkleMotion motion;
  motion.seed = seed;
  if (amount <= 0) return motion;
  const double direction = 2. * std::numbers::pi * hash01(seed, index, 5);
  const double rate = 3. + 5. * hash01(seed, index, 6);  // cycles per half-diagonal at full amount
  const double phase = amount * rate * (offset.x * std::cos(direction) + offset.y * std::sin(direction)) + .5;
  const double cycle = std::floor(phase);
  const double across = 2. * (phase - cycle) - 1.;
  const double fade = 1. - across * across;
  motion.gain = fade * fade;
  motion.drift = across;
  motion.turn = direction + .5 * std::numbers::pi;
  if (cycle != 0.) motion.seed = seed ^ (std::uint32_t(std::int64_t(cycle)) * 0x9E3779B1u + 0x7F4A7C15u);
  return motion;
}

// Sparkle: Count small glints scattered within Radius of the light, each twinkling
// at Speed with its own phase (steady but varied at Speed 0), and with Motion Twinkle
// as the light moves.
void add_sparkle(EvaluatedLensFlare& flare, const LensFlareElement& element, const LensFlareLightValues& light,
                 double energy) {
  const auto seed = std::uint32_t(element.seed);
  const double scatter = element.radius * light.size;
  const Point offset = element.motion_twinkle > 0 ? lens_flare_motion_offset(flare) : Point{};
  for (std::int32_t i = 0; i < element.count; ++i) {
    const auto index = std::uint32_t(i);
    const auto motion = sparkle_motion(seed, index, element.motion_twinkle, offset);
    const auto place = motion.seed;
    const double distance = scatter * std::sqrt(hash01(place, index, 0));
    const double turn = 2. * std::numbers::pi * hash01(place, index, 1);
    Point center{flare.light.x + distance * std::cos(turn), flare.light.y + distance * std::sin(turn)};
    if (motion.drift != 0) {
      const double slide = .12 * scatter * motion.drift;
      center = {center.x + slide * std::cos(motion.turn), center.y + slide * std::sin(motion.turn)};
    }
    const double size = element.length * light.size * (1. + (hash01(place, index, 2) - .5) * element.variation);
    const double twinkle = lens_flare_shimmer_gain(1., element.speed, seed * 31u + index, light.seconds);
    double gain = .08 + .92 * twinkle * twinkle;
    if (element.motion_twinkle > 0) gain *= motion.gain;
    auto point = glint(element, center, size, .5 * element.thickness * light.size, .1 * size, energy * gain);
    point.spikes = 4;
    point.spike_gain = 1;
    point.shape = .85;
    point.angle += (hash01(place, index, 3) - .5) * .4 * element.variation;
    if (element.thickness_jitter > 0) point.extent *= thickness_factor(element, seed, index);
    if (size > 0 && point.extent > 0 && point.energy > 0 && reaches_frame(flare, center, size))
      flare.instances.push_back(point);
  }
}

// Shimmer: fine radial rays around the light whose lengths drift at Speed.
void add_shimmer(EvaluatedLensFlare& flare, const LensFlareElement& element, const LensFlareLightValues& light,
                 double energy) {
  auto rays = base(element, LensFlareInstanceKind::star, energy);
  rays.center = flare.light;
  rays.radius = element.length * light.size;
  rays.extent = .5 * element.thickness * light.size;
  rays.aspect = 1. + .6 * light.anamorphic;
  rays.shape = .3;
  rays.rays = element.rays;
  rays.jitter = element.variation;
  rays.seed = double(element.seed % 65536);
  rays.phase = light.seconds * element.speed;
  rays.motion = ray_motion(flare, element);
  if (rays.radius > 0 && rays.extent > 0) flare.instances.push_back(rays);
}

// Caustic: a bright folded line (Folds lobes, Depth deep) with a soft fill, on the
// axis and turned to face the light.
void add_caustic(EvaluatedLensFlare& flare, const LensFlareElement& element, const LensFlareLightValues& light,
                 double energy) {
  auto caustic = base(element, LensFlareInstanceKind::caustic, energy * light.ghosts);
  caustic.center = on_axis(flare, element.axis);
  caustic.follow = element.axis;
  caustic.radius = element.radius * light.size;
  caustic.extent = .5 * element.thickness * light.size;
  caustic.shape = element.depth;
  caustic.fill = element.fill;
  caustic.softness = element.softness;
  caustic.chroma = element.chromatic_spread * light.chromatic;
  if (element.chromatic_growth > 0) caustic.chroma *= lens_flare_off_axis_factor(flare, element.chromatic_growth);
  caustic.aspect = 1. / (1. + .6 * light.anamorphic);
  caustic.rays = element.folds;
  const double toward = std::atan2(flare.light.y - caustic.center.y, flare.light.x - caustic.center.x);
  caustic.angle = toward + element.rotation * kRadians;
  const double reach = caustic.radius * (1. + .08 * caustic.chroma + .3 * caustic.softness) + caustic.extent * 12.;
  if (caustic.radius > 0 && caustic.energy > 0 && reaches_frame(flare, caustic.center, reach))
    flare.instances.push_back(caustic);
}

// Textured (LF-5): one image on the axis at Axis Position (1 at the light), Radius
// half its height, Aspect its width over its height (the Anamorphic macro widens it
// like a streak), turned by Rotation plus, with Face Light, the light's direction
// around the Lens Center. Elements on the axis are internal reflections, so the
// Ghosts macro scales them; one at the light is not.
} // namespace

void lens_flare_apply_lens_sweep(LensFlareInstance& instance, double amount, double d, double distance, double off_axis) noexcept {
  // Grows away from the Lens Center: squashed across the line through the centre on the light's
  // side, and beyond the centre swept along circles around it, like a spin blur with a clean shape.
  const double sweep = 3. * amount * off_axis;
  if (sweep <= 0) return;
  const double reach = d >= 0 ? 1. / (1. + sweep) : 1. + sweep;
  // The circles start nearly flat and tighten to the Lens Center as the sweep grows, or a slight
  // sweep would already bend a round ghost into an egg. Their centre stays out of the shape, and
  // the sweep stops short of the shape reaching around to meet itself.
  const double ramp = std::clamp(std::abs(std::log(reach)) / .5, 0., 1.);
  const double tighten = std::max(ramp * ramp * (3. - 2. * ramp), .05);
  instance.lens_distance = std::max(distance, 2.5 * instance.radius) / tighten;
  instance.lens_sweep = std::min(reach, 1.3 * instance.lens_distance / std::max(instance.radius, 1e-6));
}

namespace {
void add_textured(EvaluatedLensFlare& flare, const LensFlareElement& element, const LensFlareLightValues& light,
                  double energy) {
  // Texture None (LF-7) draws only a document image.
  if (element.texture < 0 && !element.image) return;
  const bool reflection = element.axis < 1.;
  auto texture = base(element, LensFlareInstanceKind::texture, energy * (reflection ? light.ghosts : 1.));
  texture.center = on_axis(flare, element.axis);
  texture.follow = element.axis;
  texture.radius = element.radius * light.size;
  texture.aspect = element.aspect * (1. + 1.5 * light.anamorphic);
  texture.chroma = element.chromatic_spread * light.chromatic;
  if (element.chromatic_growth > 0) texture.chroma *= lens_flare_off_axis_factor(flare, element.chromatic_growth);
  texture.angle = element.rotation * kRadians;
  if (element.face_light)
    texture.angle += std::atan2(flare.light.y - flare.center.y, flare.light.x - flare.center.x);
  texture.texture = element.texture;
  const double from_center = std::hypot(texture.center.x - flare.center.x, texture.center.y - flare.center.y);
  if (from_center > 1e-9)
    texture.axis = {(texture.center.x - flare.center.x) / from_center, (texture.center.y - flare.center.y) / from_center};
  const double half_diagonal = std::max(.5 * std::hypot(flare.frame.width, flare.frame.height), 1.);
  lens_flare_apply_lens_sweep(texture, element.lens_sweep, element.axis, from_center, std::min(from_center / half_diagonal, 1.5));
  const double reach = lens_flare_ghost_shape_reach(texture) * texture.radius * std::max(1., texture.aspect) * 1.42 * (1. + texture.chroma);
  if (texture.radius > 0 && texture.energy > 0 && reaches_frame(flare, texture.center, reach))
    flare.instances.push_back(texture);
}

// Moon: one lit body on the axis. It stays round: the Anamorphic macro does not squash it.
void add_moon(EvaluatedLensFlare& flare, const LensFlareElement& element, const LensFlareLightValues& light,
              double energy) {
  auto moon = base(element, LensFlareInstanceKind::moon, energy);
  moon.center = on_axis(flare, element.axis);
  moon.radius = element.radius * light.size;
  moon.angle = element.rotation * std::numbers::pi / 180.;
  if (element.face_light) moon.angle += std::atan2(flare.light.y - flare.center.y, flare.light.x - flare.center.x);
  moon.moon_phase = element.moon_phase;
  moon.seed = element.seed;
  if (moon.radius > 0 && moon.energy > 0 && moon.moon_phase > 0 && reaches_frame(flare, moon.center, 1.5 * moon.radius))
    flare.instances.push_back(moon);
}
} // namespace

Point lens_flare_on_axis(const EvaluatedLensFlare& flare, double d) noexcept {
  return {flare.center.x + d * (flare.light.x - flare.center.x), flare.center.y + d * (flare.light.y - flare.center.y)};
}

bool lens_flare_reaches_frame(const EvaluatedLensFlare& flare, Point center, double reach) noexcept {
  const Rect& frame = flare.frame;
  return center.x + reach >= frame.x && center.y + reach >= frame.y && center.x - reach <= frame.x + frame.width &&
      center.y - reach <= frame.y + frame.height;
}

void add_lens_flare_lf2_element(EvaluatedLensFlare& flare, const LensFlareElement& element,
                                const LensFlareLightValues& light, double energy) {
  switch (element.kind) {
    case LensFlareElementKind::textured:
      add_textured(flare, element, light, energy);
      return;
    case LensFlareElementKind::ring:
    case LensFlareElementKind::hoop:
      add_ring(flare, element, light, energy);
      return;
    case LensFlareElementKind::multi_streak:
      add_multi_streak(flare, element, light, energy);
      return;
    case LensFlareElementKind::iris:
      add_iris(flare, element, light, energy);
      return;
    case LensFlareElementKind::starburst:
      add_starburst(flare, element, light, energy);
      return;
    case LensFlareElementKind::glint: {
      auto point = glint(element, flare.light, element.length * light.size, .5 * element.thickness * light.size,
                         element.core_radius * light.size, energy);
      point.aspect = 1. + .6 * light.anamorphic;
      if (point.radius > 0 && point.extent > 0) flare.instances.push_back(point);
      return;
    }
    case LensFlareElementKind::sparkle:
      add_sparkle(flare, element, light, energy);
      return;
    case LensFlareElementKind::shimmer:
      add_shimmer(flare, element, light, energy);
      return;
    case LensFlareElementKind::caustic:
      add_caustic(flare, element, light, energy);
      return;
    case LensFlareElementKind::lens_orbs:
      add_lens_flare_orbs(flare, element, light, energy);
      return;
    case LensFlareElementKind::chroma_fan:
      add_lens_flare_fan(flare, element, light, energy);
      return;
    case LensFlareElementKind::moon:
      add_moon(flare, element, light, energy);
      return;
    default:
      return;
  }
}
} // namespace vecto::core
