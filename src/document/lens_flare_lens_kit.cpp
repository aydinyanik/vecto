#include "lens_flare_lens_kit.hpp"

#include <algorithm>
#include <cmath>

namespace vecto::core::lens_flare_build {
namespace {
std::int32_t texture_index(std::string_view name) {
  const auto found = std::ranges::find(lens_flare_optical_texture_names, name);
  return std::int32_t(found - lens_flare_optical_texture_names.begin());
}
} // namespace

LensKit::LensKit(LensFlareLookValues& look, StableIds* ids, std::int32_t seed) : look_(look), ids_(ids), seed_(seed) {
  aperture(0, .6);
}

void LensKit::aperture(double blades, double roundness, double rotation) {
  look_.look.aperture_blades = blades;
  look_.look.aperture_roundness = roundness;
  look_.look.aperture_rotation = rotation;
}

void LensKit::flicker(double amount, double speed, LensFlareFlickerStyle style) {
  look_.look.flicker = amount;
  look_.look.flicker_speed = speed;
  look_.look.flicker_style = style;
}

void LensKit::surface_texture(LensFlareSurface surface) {
  look_.look.dirt_source = LensFlareDirtSource::library;
  look_.look.dirt_surface = surface;
}

void LensKit::surface_mix(double dust, double smudges, double fingerprints, double scratches, double density) {
  surface(look_.look, dust, smudges, fingerprints, scratches, density, seed_);
}

LensFlareElement& LensKit::add(LensFlareElement element) {
  look_.elements.push_back(std::move(element));
  return look_.elements.back();
}

std::int32_t LensKit::next_seed() {
  seed_ = seed_ * 31 % 9973 + 7;
  return seed_;
}

void LensKit::respond(LensFlareElement& element, Response response_kind) {
  element.center_response = response(response_kind, ids_);
}

void LensKit::fill_with(LensFlareElement& ghost_element, std::string_view texture) {
  ghost_element.texture = texture_index(texture);
}

void LensKit::ramp(LensFlareElement& element, ColorStops stops) {
  element.ramp.clear();
  for (const auto& [offset, color] : stops) element.ramp.push_back(GradientStop{next_id(ids_), offset, color});
}

LensFlareElement& LensKit::bloom(std::string name, double amount, double core, double radius, double halo,
                                 double falloff, Color color) {
  auto& element = add(lens_flare_build::glow(std::move(name), amount, core, radius, halo, falloff, color, ids_));
  respond(element, Response::core);
  return element;
}

LensFlareElement& LensKit::veil(std::string name, double amount, double radius, Color color, double aspect,
                                double angle) {
  // Steep over twice the radius, so it melts away well before the glow's window ends it.
  auto& element = add(lens_flare_build::glow(std::move(name), amount, radius * .1, radius * 2, .3, 2.4, color, ids_));
  element.aspect = aspect;
  element.angle = angle;
  element.dirt_influence = .4;
  respond(element, Response::core);
  return element;
}

LensFlareElement& LensKit::line(std::string name, double amount, double length, double thickness, Color color,
                                double angle) {
  auto& element = add(lens_flare_build::streak(std::move(name), amount, length, thickness, .55, angle, 1, color, ids_));
  element.ray_softness = .55;
  element.glow_width = 5;
  element.seed = next_seed();
  element.asymmetry = element.seed % 2 ? .1 : -.1;
  element.inner_softness = 80;
  element.length_growth = .25;
  respond(element, Response::streak);
  return element;
}

LensFlareElement& LensKit::spikes(std::string name, double amount, std::int32_t count, double length, double thickness,
                                  Color color, double angle) {
  auto& element = add(kind(LensFlareElementKind::multi_streak, std::move(name), amount, color, ids_));
  element.count = count;
  element.length = length;
  element.thickness = thickness;
  element.angle = angle;
  element.taper = .8;
  element.ray_softness = .45;
  element.variation = .55;
  element.thickness_jitter = .7;
  element.seed = next_seed();
  element.length_growth = .2;
  respond(element, Response::streak);
  return element;
}

LensFlareElement& LensKit::burst(std::string name, double amount, std::int32_t rays, double length, double thickness,
                                 Color color) {
  auto& element = add(kind(LensFlareElementKind::starburst, std::move(name), amount, color, ids_));
  element.rays = rays;
  element.length = length;
  element.thickness = thickness;
  element.variation = .85;
  element.thickness_jitter = 1.3;
  element.complexity = .6;
  element.ray_softness = .5;
  element.ray_motion = .5;
  element.use_aperture = true;
  element.seed = next_seed();
  return element;
}

LensFlareElement& LensKit::glint(std::string name, double amount, std::int32_t points, double length, double thickness,
                                 Color color, double angle) {
  auto& element = add(kind(LensFlareElementKind::glint, std::move(name), amount, color, ids_));
  element.count = points;
  element.length = length;
  element.thickness = thickness;
  element.angle = angle;
  element.ray_softness = .4;
  element.variation = .4;
  respond(element, Response::streak);
  return element;
}

LensFlareElement& LensKit::sparkle(std::string name, double amount, std::int32_t count, double radius, double length,
                                   Color color) {
  auto& element = add(kind(LensFlareElementKind::sparkle, std::move(name), amount, color, ids_));
  element.count = count;
  element.radius = radius;
  element.length = length;
  element.seed = next_seed();
  element.motion_twinkle = .8;
  return element;
}

LensFlareElement& LensKit::shimmer(std::string name, double amount, std::int32_t rays, double length, Color color) {
  auto& element = add(kind(LensFlareElementKind::shimmer, std::move(name), amount, color, ids_));
  element.rays = rays;
  element.length = length;
  element.complexity = .5;
  element.ray_softness = .6;
  element.ray_motion = .5;
  element.seed = next_seed();
  return element;
}

// A real ring or arc is not a drawn circle, but the streaks are a faint grain on its soft
// body, not the ring itself: few, thick enough to leave no wide gaps, each carrying its own
// part of the spectrum (red towards the outside).
void LensKit::streak_ring(LensFlareElement& element, double radius, double width) {
  element.streaks = .06;
  element.streak_count = std::clamp(std::int32_t(radius * .25), 24, 240);
  element.streak_length = std::max(width * 2.2, 36.);
  element.streak_thickness = 1.8;
  element.streak_motion = .5;
  element.streak_rainbow = -.6;
  element.seed = next_seed();
}

void LensKit::soften_ghost(LensFlareElement& element) {
  element.roundness = .55;
  element.edge = .22;
  element.fill = .2;
  element.softness = .55;
  element.chromatic_spread = .22;
  element.clip = .72;
  element.clip_softness = .65;
  element.side_falloff = .72;
  element.lens_sweep = .3;
  element.edge_wobble = .3;
  element.fill_gradient = .55;
  element.dirt_influence = .35;
  element.use_aperture = true;
  element.chromatic_growth = .4;
  respond(element, Response::ghost);
}

LensFlareElement& LensKit::ghosts(std::string name, double amount, std::int32_t count, double from, double to,
                                  double small, double large, ColorStops coating) {
  auto& element = add(kind(LensFlareElementKind::ghost_chain, std::move(name), amount, Color{255, 255, 255, 255}, ids_));
  element.count = count;
  element.axis_from = from;
  element.axis_to = to;
  element.size_from = small;
  element.size_to = large;
  element.coating_shift = .55;
  element.size_dims = .8;
  element.variation = 1;
  element.seed = next_seed();
  soften_ghost(element);
  ramp(element, coating);
  return element;
}

LensFlareElement& LensKit::ghost(std::string name, double amount, double axis, double radius, Color color) {
  auto& element = add(lens_flare_build::iris(std::move(name), amount, axis, radius, color, ids_));
  soften_ghost(element);
  return element;
}

LensFlareElement& LensKit::ring(std::string name, double amount, double axis, double radius, double width, Color color) {
  // Thin rings read as drawn circles, so they widen with the radius; the brightness eases
  // off as they widen, so the ring keeps roughly the presence it was tuned to.
  const double wide = std::max(width, radius * .09);
  auto& element = add(lens_flare_build::ring(std::move(name), amount * std::sqrt(width / wide), axis, radius, wide, .95,
                                             .35, color, ids_));
  element.edge_wobble = .3;
  element.ring_side_falloff = .8;
  element.chromatic_growth = .4;
  respond(element, Response::ghost);
  streak_ring(element, radius, wide);
  return element;
}

LensFlareElement& LensKit::arc(std::string name, double amount, double radius, double half_angle, double width,
                               Color color) {
  auto& element = add(lens_flare_build::hoop(std::move(name), amount, radius, half_angle, color, ids_));
  element.ring_width = width;
  element.softness = .9;
  element.arc_softness = 1;
  element.chromatic_spread = .25;
  element.edge_wobble = .25;
  element.ring_side_falloff = .6;
  respond(element, Response::edge);
  streak_ring(element, radius, width);
  return element;
}

LensFlareElement& LensKit::caustic(std::string name, double amount, double axis, double radius, std::int32_t folds,
                                   double depth, Color color) {
  auto& element = add(lens_flare_build::caustic(std::move(name), amount, axis, radius, folds, depth, color, ids_));
  element.softness = .7;
  element.chromatic_growth = .4;
  respond(element, Response::edge);
  return element;
}

LensFlareElement& LensKit::textured(std::string name, double amount, std::string_view texture, double axis,
                                    double radius, Color color) {
  auto& element = add(lens_flare_build::textured(std::move(name), amount, texture_index(texture), axis, radius, color,
                                                 ids_));
  element.chromatic_spread = .15;
  element.occlusion_response = 2;
  // Only a reflection bends: a texture at the light is the light's own shape, such as a streak.
  if (axis < 1) element.lens_sweep = .3;
  respond(element, Response::ghost);
  return element;
}

LensFlareElement& LensKit::orbs(std::string name, double amount, std::int32_t count, double small, double large,
                                double scatter, Color color) {
  auto& element = add(kind(LensFlareElementKind::lens_orbs, std::move(name), amount, color, ids_));
  element.count = count;
  element.size_from = small;
  element.size_to = large;
  element.radius = scatter;
  element.reach = .45;
  element.edge = .3;
  element.softness = .7;
  element.seed = next_seed();
  return element;
}

LensFlareElement& LensKit::image_ghost(std::string name, double amount) {
  auto& element = add(kind(LensFlareElementKind::image_ghost, std::move(name), amount, Color{255, 255, 255, 255}, ids_));
  return element;
}

LensFlareElement& LensKit::moon(std::string name, double amount, double radius, double phase, Color color) {
  auto& element = add(kind(LensFlareElementKind::moon, std::move(name), amount, color, ids_));
  element.radius = radius;
  element.moon_phase = phase;
  element.face_light = false;
  element.rotation = 140;
  element.seed = next_seed();
  return element;
}

LensFlareElement& LensKit::fan(std::string name, double amount, double length, double spread, Color color) {
  auto& element = add(kind(LensFlareElementKind::chroma_fan, std::move(name), amount, color, ids_));
  element.length = length;
  element.cone_spread = spread;
  element.cone_softness = spread * .4;
  element.rainbow = .7;
  return element;
}

LensFlareElement& LensKit::dirt(std::string name, double amount, double reveal, Color tint) {
  auto& element = add(lens_flare_build::lens_dirt(std::move(name), amount, reveal, .3, tint, ids_));
  element.spread = .6;
  element.veil = .3;
  element.highlights = .8;
  return element;
}
} // namespace vecto::core::lens_flare_build
