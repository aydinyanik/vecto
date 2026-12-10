#include "vecto/core/evaluated_lens_flare.hpp"
#include "lens_flare_layout_kinds.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

// Lens Flare draw instances from resolved (sampled, Field-applied) values.
namespace vecto::core {
namespace {
constexpr double kRadians = std::numbers::pi / 180.;

// Stable per-ghost variation in [0, 1): reordering elements never reseeds it.
double hash01(std::uint32_t seed, std::uint32_t index, std::uint32_t channel) noexcept {
  std::uint32_t value = seed * 747796405u + index * 2891336453u + channel * 1181783497u + 12345u;
  value ^= value >> 16;
  value *= 0x7feb352du;
  value ^= value >> 15;
  value *= 0x846ca68bu;
  value ^= value >> 16;
  return double(value) / 4294967296.;
}

double mix(double a, double b, double t) noexcept { return a + (b - a) * t; }

} // namespace

Color lens_flare_ramp_color(std::vector<GradientStop> stops, double t) {
  if (stops.empty()) return Color{255, 255, 255, 255};
  std::ranges::stable_sort(stops, {}, &GradientStop::offset);
  if (t <= stops.front().offset) return stops.front().color;
  if (t >= stops.back().offset) return stops.back().color;
  for (std::size_t i = 1; i < stops.size(); ++i) {
    if (t > stops[i].offset) continue;
    const auto& a = stops[i - 1];
    const auto& b = stops[i];
    const double span = b.offset - a.offset;
    const double f = span > 1e-9 ? gradient_stop_blend(b, (t - a.offset) / span) : 1.;
    return Color{mix(a.color.red, b.color.red, f), mix(a.color.green, b.color.green, f),
                 mix(a.color.blue, b.color.blue, f), mix(a.color.alpha, b.color.alpha, f)};
  }
  return stops.back().color;
}

namespace {

Color multiply(const Color& a, const Color& b) noexcept {
  return Color{a.red * b.red, a.green * b.green, a.blue * b.blue, a.alpha * b.alpha};
}

double smoothstep(double edge0, double edge1, double x) noexcept {
  const double t = std::clamp((x - edge0) / (edge1 - edge0), 0., 1.);
  return t * t * (3. - 2. * t);
}

// Scales a colour's distance from its own grey: above 1 saturates, below 1 pales.
Color saturate(const Color& color, double amount) noexcept {
  const double grey = .2126 * color.red + .7152 * color.green + .0722 * color.blue;
  const auto channel = [&](double value) { return std::clamp(grey + (value - grey) * amount, 0., 255.); };
  return Color{channel(color.red), channel(color.green), channel(color.blue), color.alpha};
}

// One Ghost Chain: ghosts on the light-centre axis, P = C + d(S - C). Optics that
// make them read as lens reflections rather than drawn discs:
// - off-axis ghosts are clipped by the lens rim (cat's eye) and fade on the side
//   facing the Lens Center (owner reference photo); both grow with the ghost's distance from the Lens Center, so a
//   ghost on the optical axis stays symmetric;
// - the coating colour shifts across each ghost along the axis;
// - small ghosts are brighter, more saturated and have a hot core, large ones are
//   dimmer, paler and softer (Size Dims Brightness);
// - Variation jitters size, brightness, axis position and a small sideways offset
//   per ghost from Seed, so reordering elements never reshuffles them.
} // namespace

void add_lens_flare_ghosts(EvaluatedLensFlare& flare, const LensFlareElement& element, const LensFlareLightValues& light,
                           double chain_energy) {
  if (chain_energy <= 0) return;
  const Point source = flare.light;
  const Point center = flare.center;
  const Rect frame = flare.frame;
  const auto count = std::uint32_t(std::max(element.count, 1));
  const auto seed = std::uint32_t(element.seed);
  const double half_diagonal = std::max(.5 * std::hypot(frame.width, frame.height), 1.);
  const double axis_length = std::hypot(source.x - center.x, source.y - center.y);
  const Point axis = axis_length > 1e-9
      ? Point{(source.x - center.x) / axis_length, (source.y - center.y) / axis_length} : Point{1, 0};
  const Point across{-axis.y, axis.x};
  // The chain's reference size: ghosts smaller than it brighten, larger ones dim.
  const double reference = std::max(std::sqrt(std::max(element.size_from, 1.) * std::max(element.size_to, 1.)) *
      light.size, 1e-6);
  const double variation = element.variation;
  // Off-Axis Chromatic: lateral colour grows with the light's distance from the centre.
  const double chroma_growth = element.chromatic_growth > 0 ? lens_flare_off_axis_factor(flare, element.chromatic_growth) : 1.;
  for (std::uint32_t i = 0; i < count; ++i) {
    const double t = count > 1 ? double(i) / double(count - 1) : .5;
    const double d = mix(element.axis_from, element.axis_to, t) + (hash01(seed, i, 0) - .5) * .1 * variation;
    LensFlareInstance ghost;
    ghost.element = element.id;
    ghost.occlusion_response = element.occlusion_response;
    ghost.kind = LensFlareInstanceKind::ghost;
    ghost.shimmer_index = std::int32_t(i);
    ghost.radius = mix(element.size_from, element.size_to, t) * light.size * (1. + (hash01(seed, i, 1) - .5) * .6 * variation);
    const double sideways = (hash01(seed, i, 3) - .5) * .3 * variation * ghost.radius;
    ghost.center = {center.x + d * (source.x - center.x) + across.x * sideways,
                    center.y + d * (source.y - center.y) + across.y * sideways};
    ghost.follow = d;
    const double radial_x = ghost.center.x - center.x;
    const double radial_y = ghost.center.y - center.y;
    const double distance = std::hypot(radial_x, radial_y);
    ghost.axis = distance > 1e-9 ? Point{radial_x / distance, radial_y / distance} : (d >= 0 ? axis : Point{-axis.x, -axis.y});
    // 0 on the optical axis, 1 at the frame corner.
    const double off_axis = std::min(distance / half_diagonal, 1.5);
    const double ramp_in = smoothstep(0., .35, off_axis);
    ghost.clip = element.clip * 2.8 * off_axis;
    ghost.clip_softness = element.clip_softness;
    ghost.side = element.side_falloff * ramp_in;
    lens_flare_apply_lens_sweep(ghost, element.lens_sweep, d, distance, off_axis);
    ghost.chroma = element.chromatic_spread * light.chromatic;
    if (element.chromatic_growth > 0) ghost.chroma *= chroma_growth;

    const double relative = ghost.radius / reference;
    const double dims = element.size_dims;
    const double small = smoothstep(1., .3, relative);
    const double large = smoothstep(1., 3., relative);
    ghost.core = dims * small;
    ghost.softness = std::min(element.softness + dims * .2 * large, 1.);
    ghost.blades = element.blades;
    ghost.shape = element.roundness;
    ghost.angle = element.rotation * kRadians;
    ghost.edge = element.edge;
    ghost.fill = element.fill;
    ghost.aspect = 1. / (1. + .6 * light.anamorphic);
    ghost.wobble = element.edge_wobble;
    ghost.phase = hash01(seed, i, 4) * 64.;
    ghost.dirt = std::min(element.dirt_influence * light.lens_dirt, 1.);

    const double shift = .5 * element.coating_shift * ramp_in;
    const double saturation = 1. + dims * (.45 * small - .4 * large);
    ghost.color = saturate(multiply(element.color, lens_flare_ramp_color(element.ramp, std::clamp(t - shift, 0., 1.))), saturation);
    ghost.far_color = saturate(multiply(element.color, lens_flare_ramp_color(element.ramp, std::clamp(t + shift, 0., 1.))), saturation);
    const double size_energy = std::clamp(std::pow(std::max(relative, 1e-3), -1.3 * dims), .2, 5.);
    ghost.energy = chain_energy * size_energy * (1. + (hash01(seed, i, 2) - .5) * variation);
    const double reach = lens_flare_ghost_shape_reach(ghost) * ghost.radius *
        (1. + ghost.chroma + .12 * ghost.wobble + ghost.softness) + 2;
    if (ghost.radius <= 0 || ghost.energy <= 0 || ghost.center.x + reach < frame.x || ghost.center.y + reach < frame.y ||
        ghost.center.x - reach > frame.x + frame.width || ghost.center.y - reach > frame.y + frame.height) continue;
    flare.instances.push_back(ghost);
  }
}

namespace {
// Image Ghost: every ghost and each of its further bounces is one reflection of the frame's
// highlights. A bounce compounds the magnification, widens the aperture, walks on along the
// colour ramp and loses light; Variation tilts and decenters the glass a little more each time,
// so repeated reflections stop lining up as they do in a real lens.
void add_image_ghosts(EvaluatedLensFlare& flare, const LensFlareElement& element, const LensFlareLightValues& light,
                      double chain_energy) {
  if (chain_energy <= 0 || element.color.alpha <= 0) return;
  const auto count = std::uint32_t(std::max(element.count, 1));
  const auto bounces = std::uint32_t(std::clamp(element.bounces, 1, 4));
  const auto seed = std::uint32_t(element.seed);
  const double half_diagonal = std::max(.5 * std::hypot(flare.frame.width, flare.frame.height), 1.);
  const double variation = element.variation;
  const double reference =
      std::sqrt(std::max(std::abs(element.axis_from), .02) * std::max(std::abs(element.axis_to), .02));
  const std::uint32_t pairs = count * bounces;
  std::int32_t index = 0;
  bool first = true;
  for (std::uint32_t i = 0; i < count; ++i) {
    const double t = count > 1 ? double(i) / double(count - 1) : .5;
    const double along = element.axis_from + (element.axis_to - element.axis_from) * t;
    // Uneven runs: glass surfaces are not evenly spaced, and a regular ladder reads as CG.
    const double base = along * (1. + (hash01(seed, i, 0) - .5) * 1.1 * variation);
    double magnification = base;
    double energy = chain_energy;
    for (std::uint32_t bounce = 0; bounce < bounces; ++bounce, ++index) {
      if (bounce > 0) {
        magnification *= element.bounce_scale;
        energy *= element.bounce_energy;
      }
      const double size = std::abs(magnification);
      if (size < .02 || energy <= 0) continue;
      const std::uint32_t slot = i + pairs * (bounce + 1);
      const double reach = double(bounce + 1) * variation;
      LensFlareInstance ghost;
      ghost.kind = LensFlareInstanceKind::image_ghost;
      ghost.element = element.id;
      ghost.magnification = magnification;
      ghost.center = {flare.center.x + (hash01(seed, slot, 1) - .5) * .05 * half_diagonal * reach,
                      flare.center.y + (hash01(seed, slot, 2) - .5) * .05 * half_diagonal * reach};
      ghost.tilt = (hash01(seed, slot, 3) - .5) * .14 * reach;
      // A tilted element foreshortens what it reflects, so no reflection is a rigid copy.
      ghost.anisotropy = 1. + (hash01(seed, slot, 7) - .5) * .5 * variation;
      // Even bounces bend one way, odd ones back, as they meet opposite faces of the glass.
      ghost.curvature = element.curvature * (bounce % 2 ? -.6 : 1.) * (1. + (hash01(seed, slot, 4) - .5) * .7 * variation);
      // Each reflection focuses differently: some stay fairly crisp, others are wide pools.
      // That spread of softness is most of what separates them into depth.
      ghost.radius = element.ghost_blur * light.size * (.45 + .55 * size / reference) * (1. + .75 * double(bounce)) *
          std::pow(3., (hash01(seed, slot, 5) - .4) * 2. * variation);
      ghost.aspect = 1. / (1. + .6 * light.anamorphic);
      ghost.blades = element.blades;
      ghost.shape = element.roundness;
      ghost.angle = element.rotation * kRadians;
      ghost.edge = element.edge;
      ghost.fill = element.fill;
      ghost.clip = element.clip;
      ghost.clip_softness = element.clip_softness;
      ghost.side = element.side_falloff;
      ghost.chroma = element.chromatic_spread * light.chromatic;
      ghost.chroma_growth = element.chromatic_growth;
      ghost.dirt = std::min(element.dirt_influence * light.lens_dirt, 1.);
      const double place = t + .31 * double(bounce);
      const double wrapped = place > 1. ? place - std::floor(place) : place;
      const double shift = .5 * element.coating_shift;
      const double saturation = 1. + .3 * double(bounce);
      ghost.color = saturate(multiply(element.color, lens_flare_ramp_color(element.ramp, std::clamp(wrapped - shift, 0., 1.))), saturation);
      ghost.far_color = saturate(multiply(element.color, lens_flare_ramp_color(element.ramp, std::clamp(wrapped + shift, 0., 1.))), saturation);
      // The same light spread over a wider image: larger reflections are paler and dimmer.
      // Bounded above, or reflections shrunk near the centre pile into one hot spot.
      const double size_energy = std::clamp(std::pow(size / reference, -2. * element.size_dims), .1, 1.6);
      ghost.energy = energy * size_energy * (1. + (hash01(seed, slot, 6) - .5) * .6 * variation);
      ghost.threshold = element.ghost_threshold;
      ghost.knee = element.ghost_knee;
      ghost.recovery = element.highlight_recovery;
      ghost.source_color = element.source_color;
      ghost.flare_lights = element.flare_lights;
      ghost.source_mask = std::min(element.occlusion_response, 1.);
      // Its highlights are masked directly; only a light it adds asks for the light's visibility.
      ghost.occlusion_response = element.flare_lights > 0 ? element.occlusion_response : 0.;
      if (first) ghost.veil = element.veil;
      first = false;
      ghost.shimmer_index = index;
      flare.instances.push_back(ghost);
    }
  }
}

void add_element(EvaluatedLensFlare& flare, const LensFlareElement& element, const LensFlareLightValues& light) {
  const Point source = flare.light;
  const double energy = light.strength * light.intensity * element.amount;
  if (energy <= 0 || element.color.alpha <= 0) return;
  LensFlareInstance instance;
  instance.element = element.id;
  instance.color = element.color;
  instance.occlusion_response = element.occlusion_response;
  switch (element.kind) {
    case LensFlareElementKind::glow:
      instance.kind = LensFlareInstanceKind::glow;
      instance.center = source;
      instance.radius = element.core_radius * light.size;
      instance.extent = element.halo_radius * light.size;
      instance.halo = element.halo;
      instance.shape = element.falloff;
      instance.aspect = 1. + 1.5 * light.anamorphic;
      instance.energy = energy;
      instance.dirt = std::min(element.dirt_influence * light.lens_dirt, 1.);
      if (instance.radius > 0 || instance.extent > 0) flare.instances.push_back(instance);
      return;
    case LensFlareElementKind::streak:
      instance.kind = LensFlareInstanceKind::streak;
      instance.center = source;
      instance.radius = .5 * element.length * light.size * (1. + 2.5 * light.anamorphic * element.stretch);
      instance.extent = .5 * element.thickness * light.size;
      instance.shape = element.taper;
      instance.angle = element.angle * kRadians;
      instance.chroma = .08 * light.chromatic;
      instance.energy = energy * (1. + .5 * light.anamorphic * element.stretch);
      // Off-Axis Length: a little longer towards the frame edge, shorter at the centre.
      if (element.length_growth > 0) instance.radius *= lens_flare_off_axis_factor(flare, element.length_growth);
      if (instance.radius > 0 && instance.extent > 0) flare.instances.push_back(instance);
      return;
    case LensFlareElementKind::ghost_chain:
      add_lens_flare_ghosts(flare, element, light, energy * light.ghosts);
      return;
    case LensFlareElementKind::image_ghost:
      add_image_ghosts(flare, element, light, energy * light.ghosts);
      return;
    case LensFlareElementKind::lens_dirt:
      // Lit by the light falling on the lens in the renderer; no geometry here.
      instance.kind = LensFlareInstanceKind::dirt;
      instance.center = source;
      instance.energy = energy * light.lens_dirt;
      instance.reveal = element.reveal;
      instance.contrast = element.contrast;
      instance.spread = element.spread;
      instance.veil = element.veil;
      instance.highlights = element.highlights;
      instance.sharpness = element.sharpness;
      instance.reach = element.reach;
      instance.chroma = element.chromatic_spread * light.chromatic;
      flare.instances.push_back(instance);
      return;
    default:
      add_lens_flare_lf2_element(flare, element, light, energy);
      return;
  }
}

// The element with its kind's Use Lens Aperture applied: Blades, Roundness and
// Rotation from the FX's shared Aperture.
LensFlareElement with_aperture(const LensFlareElement& element, const LensFlareLightValues& light) {
  auto shaped = element;
  const auto blades = std::int32_t(std::lround(std::clamp(light.aperture_blades, 0., 16.)));
  shaped.blades = blades > 0 && blades < 3 ? 3 : blades;
  shaped.roundness = light.aperture_roundness;
  shaped.rotation = light.aperture_rotation;
  return shaped;
}

// One seed per element ID, so Shimmer phases survive reordering.
std::uint32_t element_seed(const Uuid& id) noexcept {
  std::uint32_t hash = 2166136261u;
  for (const char c : id.text()) hash = (hash ^ std::uint8_t(c)) * 16777619u;
  return hash;
}
} // namespace

LensFlareDirtMask lens_flare_dirt_mask(const LensFlareSettings& settings) {
  LensFlareDirtMask mask;
  mask.source = settings.dirt_source;
  mask.dust = settings.dirt_dust;
  mask.smudges = settings.dirt_smudges;
  mask.fingerprints = settings.dirt_fingerprints;
  mask.scratches = settings.dirt_scratches;
  mask.density = settings.dirt_density;
  mask.scale = settings.dirt_scale;
  mask.seed = std::int32_t(std::lround(settings.dirt_seed));
  mask.surface = settings.dirt_surface;
  mask.surface_seed = settings.surface_seed;
  mask.surface_scale = settings.surface_scale;
  mask.used = std::ranges::any_of(settings.elements, [](const LensFlareElement& element) {
    if (!element.enabled || element.amount <= 0) return false;
    if (element.kind == LensFlareElementKind::lens_dirt) return true;
    return lens_flare_family_applies(LensFlareFamily::dirt_kinds, element.kind) && element.dirt_influence > 0;
  });
  return mask;
}

LensFlareLightValues lens_flare_light_values(const LensFlareSettings& settings, double seconds) noexcept {
  LensFlareLightValues values{settings.strength, settings.source_size, settings.intensity, settings.size,
                              settings.anamorphic, settings.ghosts, settings.chromatic};
  if (settings.flicker > 0) values.strength *= lens_flare_flicker_gain(settings, seconds);
  values.seconds = seconds;
  values.lens_dirt = settings.lens_dirt;
  values.aperture_blades = settings.aperture_blades;
  values.aperture_roundness = settings.aperture_roundness;
  values.aperture_rotation = settings.aperture_rotation;
  return values;
}

bool lens_flare_moon_is_light(const std::vector<LensFlareElement>& elements) noexcept {
  return std::ranges::any_of(elements, [](const LensFlareElement& element) {
    return element.kind == LensFlareElementKind::moon && element.enabled && element.amount > 0 &&
        std::abs(element.axis - 1.) < 1e-3;
  });
}

bool lens_flare_hides_disc(const std::vector<LensFlareElement>& elements) noexcept {
  if (lens_flare_moon_is_light(elements)) return true;
  bool reflects = false;
  for (const auto& element : elements) {
    if (!element.enabled) continue;
    if (element.kind != LensFlareElementKind::image_ghost || element.flare_lights > 0) return false;
    reflects = true;
  }
  return reflects;
}

void append_lens_flare_disc(EvaluatedLensFlare& flare, const LensFlareLightValues& light, bool moon_is_light) {
  if (light.strength <= 0 || light.intensity <= 0 || light.source_size <= 0) return;
  if (moon_is_light) return;
  LensFlareInstance disc;
  disc.kind = LensFlareInstanceKind::disc;
  disc.center = flare.light;
  disc.radius = light.source_size * light.size;
  disc.energy = light.strength * light.intensity;
  disc.occlusion_response = 1;
  flare.instances.push_back(disc);
}

Point lens_flare_occlusion_sample(std::size_t index) noexcept {
  // Vogel's golden-angle spiral: area-uniform without clumping, the same pattern
  // every frame so a still occluder gives a still visibility.
  const double radius = std::sqrt((double(index) + .5) / double(kLensFlareOcclusionSamples));
  const double angle = double(index) * 2.39996322972865332;
  return {radius * std::cos(angle), radius * std::sin(angle)};
}

double lens_flare_occlusion_radius(double source_size, double size) noexcept {
  return std::max(source_size * size, 1.);
}

bool lens_flare_reacts_to_occlusion(const EvaluatedLensFlare& flare) noexcept {
  return std::ranges::any_of(flare.instances, [](const LensFlareInstance& instance) {
    return instance.occlusion_response > 0;
  });
}

void append_lens_flare_element(EvaluatedLensFlare& flare, const LensFlareElement& element, const LensFlareLightValues& light) {
  if (!element.enabled || light.strength <= 0 || light.intensity <= 0) return;
  const auto first = flare.instances.size();
  if (element.use_aperture && lens_flare_uses_aperture(element.kind)) add_element(flare, with_aperture(element, light), light);
  else add_element(flare, element, light);
  // LF-7 values (neutral by default) before the curves and Shimmer scale the result.
  apply_lens_flare_element_features(flare, first, element, light);
  // Response curves and Shimmer scale what the element produced; flat curves and no
  // Shimmer leave its instances untouched.
  const bool curved = std::ranges::any_of(lens_flare_curves(), [&](const LensFlareCurve& curve) {
    return !(element.*curve.member).empty();
  });
  if (curved) {
    const double gain = lens_flare_curve_gain(element, lens_flare_curve_inputs(flare.light, flare.center, flare.frame));
    for (auto i = first; i < flare.instances.size(); ++i) flare.instances[i].energy *= gain;
  }
  if (element.shimmer > 0) {
    const auto seed = element_seed(element.id);
    for (auto i = first; i < flare.instances.size(); ++i) {
      auto& instance = flare.instances[i];
      const auto index = instance.shimmer_index >= 0 ? std::uint32_t(instance.shimmer_index) : std::uint32_t(i - first);
      instance.energy *= lens_flare_shimmer_gain(element.shimmer, element.shimmer_speed, seed + index * 7919u, light.seconds);
    }
  }
}

void append_lens_flare_member(EvaluatedLensFlare& flare, const LensFlareSettings& settings,
                              const LensFlareElement& element, const LensFlareLightValues& light) {
  const auto* group = element.group ? find_lens_flare_group(settings, *element.group) : nullptr;
  if (group && !group->enabled) return;
  const auto first = flare.instances.size();
  append_lens_flare_element(flare, element, light);
  if (group) apply_lens_flare_group(flare, first, *group);
}

void apply_lens_flare_group(EvaluatedLensFlare& flare, std::size_t first, const LensFlareGroup& group) noexcept {
  const auto tint = [&](Color& color) {
    color.red *= group.tint.red;
    color.green *= group.tint.green;
    color.blue *= group.tint.blue;
  };
  for (auto i = first; i < flare.instances.size(); ++i) {
    auto& instance = flare.instances[i];
    instance.energy *= group.strength;
    tint(instance.color);
    tint(instance.far_color);
    instance.center = {flare.light.x + (instance.center.x - flare.light.x) * group.stretch + group.offset_x,
                       flare.light.y + (instance.center.y - flare.light.y) * group.stretch + group.offset_y};
    if (group.stretch != 1.) instance.follow = 1. + (instance.follow - 1.) * group.stretch;
  }
}

double lens_flare_off_axis(const EvaluatedLensFlare& flare) noexcept {
  // Squared lengths keep the half-way point exact (0.5 for the default Position on a
  // 1920x1080 frame), so a look's light-motion behaviours are neutral there.
  const double dx = flare.light.x - flare.center.x;
  const double dy = flare.light.y - flare.center.y;
  const double diagonal = .25 * (flare.frame.width * flare.frame.width + flare.frame.height * flare.frame.height);
  if (!(diagonal > 0)) return 0;
  return std::min(std::sqrt((dx * dx + dy * dy) / diagonal), 1.5);
}

double lens_flare_off_axis_factor(const EvaluatedLensFlare& flare, double growth) noexcept {
  if (growth == 0) return 1;
  return std::max(1. + growth * (2. * lens_flare_off_axis(flare) - 1.), 0.);
}

Point lens_flare_motion_offset(const EvaluatedLensFlare& flare) noexcept {
  // The FX's default Position (480, 270) relative to the 1920x1080 frame's centre.
  constexpr Point neutral{480. - 960., 270. - 540.};
  const double half_diagonal = std::max(.5 * std::hypot(flare.frame.width, flare.frame.height), 1.);
  return {(flare.light.x - flare.center.x - neutral.x) / half_diagonal,
          (flare.light.y - flare.center.y - neutral.y) / half_diagonal};
}

EvaluatedLensFlare layout_lens_flare(const LensFlareSettings& settings, Point light, Rect frame, double seconds) {
  EvaluatedLensFlare flare;
  flare.frame = frame;
  flare.owner_frame = frame;
  flare.light = light;
  flare.center = {frame.x + frame.width * .5 + settings.center_offset_x, frame.y + frame.height * .5 + settings.center_offset_y};
  const auto values = lens_flare_light_values(settings, seconds);
  append_lens_flare_disc(flare, values, lens_flare_hides_disc(settings.elements));
  for (const auto& element : settings.elements) append_lens_flare_member(flare, settings, element, values);
  flare.dirt = lens_flare_dirt_mask(settings);
  return flare;
}
} // namespace vecto::core
