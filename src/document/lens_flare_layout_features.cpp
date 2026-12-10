#include "lens_flare_layout_kinds.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

// LF-7 element improvements: the ray block, streak, hoop, glow and ghost values on the
// instances an element produced, and the two new kinds (Lens Orbs, Chroma Fan). Every
// value's default leaves the instances exactly as the earlier layout made them.
namespace vecto::core {
namespace {
constexpr double kRadians = std::numbers::pi / 180.;
constexpr double kFullCircle = 2. * std::numbers::pi;
// Streak Motion at 100 %: radians of a streak's phase per unit of the light's motion offset.
constexpr double kStreakPhaseRate = 40.;

// Stable per-orb values in [0, 1): reordering elements never reseeds them.
double hash01(std::uint32_t seed, std::uint32_t index, std::uint32_t channel) noexcept {
  std::uint32_t value = seed * 0x27d4eb2du + index * 0x165667b1u + channel * 0x9e3779b9u + 0x632be5abu;
  value ^= value >> 15;
  value *= 0x85ebca6bu;
  value ^= value >> 13;
  value *= 0xc2b2ae35u;
  value ^= value >> 16;
  return double(value) / 4294967296.;
}

Color multiply(const Color& a, const Color& b) noexcept {
  return Color{a.red * b.red, a.green * b.green, a.blue * b.blue, a.alpha * b.alpha};
}

// The light's direction around the Lens Center (Face Light), in radians.
double light_angle(const EvaluatedLensFlare& flare) noexcept {
  const double dx = flare.light.x - flare.center.x;
  const double dy = flare.light.y - flare.center.y;
  return dx == 0 && dy == 0 ? 0. : std::atan2(dy, dx);
}

// The element's colour ramp at the start, the middle and the end (empty: none).
std::vector<Color> ramp_samples(const LensFlareElement& element) {
  if (element.ramp.empty()) return {};
  return {lens_flare_ramp_color(element.ramp, 0.), lens_flare_ramp_color(element.ramp, .5),
          lens_flare_ramp_color(element.ramp, 1.)};
}

// Inner Radius / Softness, ramp, Rainbow and (except on a Glow) the cone and Ray
// Softness: the ray block shared by rays, Glow and Chroma Fan.
void apply_ray_block(LensFlareInstance& instance, const EvaluatedLensFlare& flare, const LensFlareElement& element,
                     const LensFlareLightValues& light, const std::vector<Color>& ramp) {
  instance.inner = element.inner_radius * light.size;
  instance.inner_softness = element.inner_softness * light.size;
  instance.rainbow = element.rainbow;
  instance.ramp = ramp;
  if (instance.kind == LensFlareInstanceKind::glow) return;
  if (element.cone_spread < 360.) {
    // Spread by Distance: wider with the light near the Lens Center, narrower far from it
    // (at 100 %, twice as wide at the centre and half as wide at a corner). A cone facing
    // the light also moves towards or away from the axis, so a bundle of them stays a bundle.
    const double focus = element.cone_focus > 0
        ? std::pow(2., element.cone_focus * (1. - 2. * lens_flare_off_axis(flare)))
        : 1.;
    const double direction = element.face_light ? 180. + (element.cone_direction - 180.) * focus : element.cone_direction;
    instance.cone_spread = std::min(element.cone_spread * focus, 360.) * kRadians;
    instance.cone_direction = direction * kRadians + (element.face_light ? light_angle(flare) : 0.);
    instance.cone_softness = element.cone_softness * focus * kRadians;
  }
  instance.ray_softness = element.ray_softness;
}

// A ghost's Texture inside it: the texture instance over the ghost's disc, masked to
// its aperture shape, at the ghost's Fill brightness (the ghost keeps its rim only).
LensFlareInstance ghost_texture(LensFlareInstance& ghost, const LensFlareElement& element) {
  LensFlareInstance texture = ghost;
  texture.kind = LensFlareInstanceKind::texture;
  texture.texture = element.texture;
  texture.energy = ghost.energy * ghost.fill * 1.5;
  texture.masked = true;
  texture.ramp.clear();
  ghost.fill = 0;
  return texture;
}
} // namespace

void apply_lens_flare_element_features(EvaluatedLensFlare& flare, std::size_t first, const LensFlareElement& element,
                                       const LensFlareLightValues& light) {
  const auto ramp = ramp_samples(element);
  const bool textured_ghosts = lens_flare_uses_texture(element.kind) && element.kind != LensFlareElementKind::textured &&
      (element.texture >= 0 || element.image);
  std::vector<LensFlareInstance> textures;
  for (auto i = first; i < flare.instances.size(); ++i) {
    auto& instance = flare.instances[i];
    switch (instance.kind) {
      case LensFlareInstanceKind::glow:
        apply_ray_block(instance, flare, element, light, ramp);
        if (element.aspect != 1.) instance.aspect *= element.aspect;
        instance.angle = element.angle * kRadians;
        break;
      case LensFlareInstanceKind::streak:
        apply_ray_block(instance, flare, element, light, ramp);
        // Offset and Follow move the whole element sideways from its Angle, so a
        // Multi-Streak's lines keep crossing at one point. Follow scales the light's height
        // over the Lens Center across that Angle; it belongs to the frame, not to Size.
        if (element.offset != 0 || element.follow != 1.) {
          const double across = element.angle * kRadians;
          const double normal_x = -std::sin(across);
          const double normal_y = std::cos(across);
          const double height = (flare.light.x - flare.center.x) * normal_x + (flare.light.y - flare.center.y) * normal_y;
          const double distance = element.offset * light.size + (element.follow - 1.) * height;
          instance.center.x += normal_x * distance;
          instance.center.y += normal_y * distance;
        }
        instance.asymmetry = element.asymmetry;
        instance.split = element.chromatic_split * light.size;
        instance.glow_width = element.glow_width;
        instance.dirt = std::min(element.dirt_influence * light.lens_dirt, 1.);
        instance.break_up = std::clamp(element.break_up * (1. + 2. * (light.size - 1.) * element.break_growth), 0., 1.);
        instance.break_size = std::max(element.break_size * light.size, 1.);
        instance.break_spread = element.break_spread * light.size;
        // Per artboard unit of the light's position, independent of Size, so animating Size
        // only spaces the pieces out from the light and never moves the pattern sideways.
        instance.break_slide = element.break_slide / std::max(element.break_size, 1.);
        instance.break_edge = element.break_edge;
        // Each line of a Multi-Streak breaks differently.
        instance.seed = std::fmod(element.seed * 1.37 + instance.angle * 17., 97.);
        break;
      case LensFlareInstanceKind::star:
        apply_ray_block(instance, flare, element, light, ramp);
        // The fine rays' width spread and tiers (Starburst, Shimmer).
        if (instance.rays > 0) {
          instance.thickness_jitter = element.thickness_jitter;
          instance.complexity = element.complexity;
          if (element.evolution != 0) instance.phase += element.evolution / 360.;
        }
        break;
      case LensFlareInstanceKind::fan:
        apply_ray_block(instance, flare, element, light, ramp);
        instance.fog = element.fog;
        // Independent of Size: the air stays put, so animating Size never makes it swim.
        instance.fog_size = std::max(element.fog_scale, 1.);
        instance.fog_shift = element.fog_drift * light.seconds;
        break;
      case LensFlareInstanceKind::ring:
        instance.streaks = element.streaks;
        instance.streak_count = element.streak_count;
        instance.streak_length = element.streak_length * light.size;
        instance.streak_rainbow = element.streak_rainbow;
        instance.streak_thickness = element.streak_thickness;
        if (element.streak_motion > 0) {
          // Full response early, so the control then only sets how fast they change.
          instance.streak_response = std::min(4. * element.streak_motion, 1.);
          const Point moved = lens_flare_motion_offset(flare);
          instance.streak_phase = {kStreakPhaseRate * element.streak_motion * moved.x,
                                   kStreakPhaseRate * element.streak_motion * moved.y};
        }
        instance.seed = std::fmod(element.seed * 1.37, 97.);
        if (element.kind == LensFlareElementKind::hoop) instance.arc_softness = element.arc_softness;
        break;
      case LensFlareInstanceKind::ghost:
        instance.fill_gradient = element.fill_gradient;
        if (textured_ghosts) textures.push_back(ghost_texture(instance, element));
        break;
      default:
        break;
    }
  }
  flare.instances.insert(flare.instances.end(), textures.begin(), textures.end());
}

// Lens Orbs: defocused aperture discs scattered from Seed over an ellipse (Radius,
// Aspect) around the axis point at Axis Position, lit by the light: exponentially
// brighter near it, nearly gone at Reach (of the half frame diagonal). They are ghosts
// without the lens-rim optics (no cat's eye, no side falloff, no hot core). Like a
// ghost's place on the axis, where they scatter belongs to the frame, so the Size macro
// scales the discs only; a lone orb sits at the centre of the scatter.
void add_lens_flare_orbs(EvaluatedLensFlare& flare, const LensFlareElement& element, const LensFlareLightValues& light,
                         double energy) {
  const auto count = std::uint32_t(std::max(element.count, 1));
  const auto seed = std::uint32_t(element.seed);
  const Rect& frame = flare.frame;
  const double half_diagonal = std::max(.5 * std::hypot(frame.width, frame.height), 1.);
  const double reach = std::max(element.reach, .02) * half_diagonal;
  const Point middle = lens_flare_on_axis(flare, element.axis);
  for (std::uint32_t i = 0; i < count; ++i) {
    const double rho = count > 1 ? std::sqrt(hash01(seed, i, 0)) : 0.;
    const double turn = kFullCircle * hash01(seed, i, 1);
    LensFlareInstance orb;
    orb.kind = LensFlareInstanceKind::ghost;
    orb.shimmer_index = std::int32_t(i);
    orb.element = element.id;
    orb.occlusion_response = element.occlusion_response;
    orb.center = {middle.x + std::cos(turn) * rho * element.radius * element.aspect,
                  middle.y + std::sin(turn) * rho * element.radius};
    if (element.drift > 0) {
      // Drift: each orb floats on its own smooth path at about this speed, wandering around its
      // place rather than leaving it, and always the same path, so any frame can be sought.
      const double seconds = light.seconds;
      const double slow = .25 + .35 * hash01(seed, i, 5);
      const double fast = .55 + .6 * hash01(seed, i, 6);
      const double phase_x = kFullCircle * hash01(seed, i, 7);
      const double phase_y = kFullCircle * hash01(seed, i, 8);
      orb.center.x += element.drift * (std::sin(slow * seconds + phase_x) / slow + .4 * std::sin(fast * seconds + phase_y) / fast);
      orb.center.y += element.drift * (std::cos(fast * seconds + phase_x) / fast + .4 * std::cos(slow * seconds + phase_y) / slow);
    }
    orb.follow = element.axis;
    orb.radius = (element.size_from + (element.size_to - element.size_from) * hash01(seed, i, 2)) * light.size;
    const double dx = orb.center.x - flare.center.x;
    const double dy = orb.center.y - flare.center.y;
    const double distance = std::hypot(dx, dy);
    orb.axis = distance > 1e-9 ? Point{dx / distance, dy / distance} : Point{1, 0};
    orb.edge = element.edge;
    orb.fill = element.fill;
    orb.softness = element.softness;
    orb.blades = element.blades;
    orb.shape = element.roundness;
    orb.angle = element.rotation * kRadians;
    orb.aspect = 1. / (1. + .6 * light.anamorphic);
    orb.wobble = element.edge_wobble;
    orb.phase = hash01(seed, i, 4) * 64.;
    orb.chroma = element.chromatic_spread * light.chromatic;
    const double t = count > 1 ? double(i) / double(count - 1) : .5;
    orb.color = multiply(element.color, lens_flare_ramp_color(element.ramp, t));
    orb.far_color = orb.color;
    const double lit = std::exp(-3. * std::hypot(orb.center.x - flare.light.x, orb.center.y - flare.light.y) / reach);
    orb.energy = energy * lit * std::max(1. + (hash01(seed, i, 3) - .5) * element.variation, 0.);
    const double extent = orb.radius * (1. + orb.chroma + .12 * orb.wobble + orb.softness) + 2;
    if (orb.radius > 0 && orb.energy > 1e-6 * energy && lens_flare_reaches_frame(flare, orb.center, extent))
      flare.instances.push_back(orb);
  }
}

// Chroma Fan: one spectral wedge from the axis point at Axis Position (1 at the light)
// out to Length. Its cone, fade-in, ramp and Rainbow come from the ray block
// (apply_lens_flare_element_features); Taper speeds up its fade along the length.
void add_lens_flare_fan(EvaluatedLensFlare& flare, const LensFlareElement& element, const LensFlareLightValues& light,
                        double energy) {
  const bool reflection = element.axis < 1.;
  LensFlareInstance fan;
  fan.kind = LensFlareInstanceKind::fan;
  fan.element = element.id;
  fan.color = element.color;
  fan.occlusion_response = element.occlusion_response;
  fan.energy = energy * (reflection ? light.ghosts : 1.);
  fan.center = lens_flare_on_axis(flare, element.axis);
  fan.follow = element.axis;
  fan.radius = element.length * light.size;
  fan.shape = element.taper;
  if (fan.radius > 0 && fan.energy > 0 && lens_flare_reaches_frame(flare, fan.center, fan.radius))
    flare.instances.push_back(fan);
}

bool lens_flare_instance_featured(const LensFlareInstance& instance) noexcept {
  const bool block = instance.inner > 0 || instance.rainbow != 0 || !instance.ramp.empty() ||
      instance.cone_spread < kFullCircle || instance.ray_softness > 0;
  switch (instance.kind) {
    case LensFlareInstanceKind::glow:
      return block || instance.angle != 0;
    case LensFlareInstanceKind::streak:
      return block || instance.asymmetry != 0 || instance.split > 0 || instance.glow_width != 3. ||
          instance.break_up > 0 || instance.dirt > 0;
    case LensFlareInstanceKind::star:
      return block || (instance.rays > 0 && (instance.thickness_jitter != 1. || instance.complexity > 0));
    case LensFlareInstanceKind::ring:
      return instance.streaks > 0 || (instance.arc && instance.arc_softness != instance.softness);
    case LensFlareInstanceKind::ghost:
      return instance.fill_gradient != .45 || instance.lens_distance > 0;
    case LensFlareInstanceKind::fan:
      return true;
    default:
      return false;
  }
}
} // namespace vecto::core
