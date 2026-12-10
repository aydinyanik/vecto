#include "lens_flare_look_builders.hpp"

#include <cstdio>

#include <array>
#include <utility>

namespace vecto::core::lens_flare_build {
StableIds::StableIds(std::string_view name) noexcept {
  std::uint64_t hash = 1469598103934665603ULL;
  for (const char c : name) hash = (hash ^ std::uint8_t(c)) * 1099511628211ULL;
  hash_ = hash;
}

Uuid StableIds::next() {
  // splitmix64 over the name's hash and the counter: two independent 64-bit words.
  const auto mix = [](std::uint64_t value) {
    value += 0x9e3779b97f4a7c15ULL;
    value = (value ^ (value >> 30U)) * 0xbf58476d1ce4e5b9ULL;
    value = (value ^ (value >> 27U)) * 0x94d049bb133111ebULL;
    return value ^ (value >> 31U);
  };
  const std::uint64_t first = mix(hash_ + 2 * count_);
  const std::uint64_t second = mix(hash_ + 2 * count_ + 1);
  ++count_;
  // A fixed v7 timestamp (2026-11-03), version 7 and the RFC 4122 variant.
  constexpr std::uint64_t kMilliseconds = 1762128000000ULL;
  char text[37];
  std::snprintf(text, sizeof text, "%08x-%04x-7%03x-%04x-%012llx", unsigned(kMilliseconds >> 16U),
                unsigned(kMilliseconds & 0xffffU), unsigned(first & 0xfffU),
                unsigned(0x8000U | ((first >> 12U) & 0x3fffU)), (unsigned long long)(second & 0xffffffffffffULL));
  return Uuid{text};
}

Uuid next_id(StableIds* ids) { return ids ? ids->next() : make_uuid_v7(); }

namespace {
LensFlareElement fresh(LensFlareElementKind family, StableIds* ids) {
  if (!ids) return make_lens_flare_element(family);
  return make_lens_flare_element_with(family, [ids] { return ids->next(); });
}
} // namespace

LensFlareElement glow(std::string name, double amount, double core, double halo_radius, double halo,
                      double falloff, Color color, StableIds* ids) {
  auto element = fresh(LensFlareElementKind::glow, ids);
  element.name = std::move(name);
  element.amount = amount;
  element.core_radius = core;
  element.halo_radius = halo_radius;
  element.halo = halo;
  element.falloff = falloff;
  element.color = color;
  return element;
}

LensFlareElement streak(std::string name, double amount, double length, double thickness, double taper,
                        double angle, double stretch, Color color, StableIds* ids) {
  auto element = fresh(LensFlareElementKind::streak, ids);
  element.name = std::move(name);
  element.amount = amount;
  element.length = length;
  element.thickness = thickness;
  element.taper = taper;
  element.angle = angle;
  element.stretch = stretch;
  element.color = color;
  return element;
}

LensFlareElement lens_dirt(std::string name, double amount, double reveal, double contrast, Color tint,
                           StableIds* ids) {
  auto element = fresh(LensFlareElementKind::lens_dirt, ids);
  element.name = std::move(name);
  element.amount = amount;
  element.reveal = reveal;
  element.contrast = contrast;
  element.color = tint;
  return element;
}

// The Lens Surface mask a look ships with (Generated source values).
void surface(LensFlarePatch& patch, double dust, double smudges, double fingerprints, double scratches,
             double density, double seed) {
  patch.dirt_dust = dust;
  patch.dirt_smudges = smudges;
  patch.dirt_fingerprints = fingerprints;
  patch.dirt_scratches = scratches;
  patch.dirt_density = density;
  patch.dirt_seed = seed;
}

LensFlarePatch macros(double intensity, double size, double anamorphic, double ghost_amount, double chromatic) {
  LensFlarePatch patch;
  patch.intensity = intensity;
  patch.size = size;
  patch.anamorphic = anamorphic;
  patch.ghosts = ghost_amount;
  patch.chromatic = chromatic;
  return patch;
}

std::vector<SplineProfilePoint> response_curve(std::initializer_list<std::array<double, 2>> points,
                                               StableIds* ids) {
  std::vector<SplineProfilePoint> curve;
  const std::vector<std::array<double, 2>> list(points);
  for (std::size_t i = 0; i < list.size(); ++i) {
    SplineProfilePoint point;
    point.id = next_id(ids);
    point.position = list[i][0];
    point.value = list[i][1];
    // Flat handles a third of the way to each neighbour: smooth, overshoot-free easing.
    if (i > 0) point.in_handle = {-(list[i][0] - list[i - 1][0]) / 3., 0.};
    if (i + 1 < list.size()) point.out_handle = {(list[i + 1][0] - list[i][0]) / 3., 0.};
    curve.push_back(point);
  }
  return curve;
}

std::vector<SplineProfilePoint> response(Response kind, StableIds* ids) {
  switch (kind) {
    // Every response stays level only around the default position, half-way to a corner, so a
    // look keeps its look there and always changes as the light moves anywhere else.
    // Glow and core: dimmer as the light nears the optical axis and towards the frame edge.
    case Response::core: return response_curve({{0., .76}, {.25, .9}, {.44, 1.}, {.56, 1.}, {.75, .88}, {1., .68}}, ids);
    // Streaks: the same, gentler (they also grow longer with Off-Axis Length).
    case Response::streak: return response_curve({{0., .82}, {.25, .92}, {.44, 1.}, {.56, 1.}, {.75, .9}, {1., .74}}, ids);
    // Ghosts and inner reflections collapse onto the light on the optical axis: weak
    // with the light at dead centre, strongest moderately off-axis, a little dimmer
    // (rim-vignetted) near the corners.
    case Response::ghost: return response_curve({{0., .25}, {.2, .6}, {.44, 1.}, {.56, 1.}, {.75, .82}, {1., .6}}, ids);
    // Hoops and caustics belong to strongly off-axis light: mostly gone near the centre.
    case Response::edge: return response_curve({{0., .12}, {.18, .4}, {.44, 1.}, {.56, 1.}, {.75, .9}, {1., .75}}, ids);
    case Response::none: break;
  }
  return {};
}

LensFlareElement kind(LensFlareElementKind family, std::string name, double amount, Color color,
                      StableIds* ids) {
  auto element = fresh(family, ids);
  element.name = std::move(name);
  element.amount = amount;
  element.color = color;
  return element;
}

LensFlareElement ring(std::string name, double amount, double axis, double radius, double width, double softness,
                      double spread, Color color, StableIds* ids) {
  auto element = kind(LensFlareElementKind::ring, std::move(name), amount, color, ids);
  element.axis = axis;
  element.radius = radius;
  element.ring_width = width;
  element.softness = softness;
  element.chromatic_spread = spread;
  return element;
}

LensFlareElement hoop(std::string name, double amount, double radius, double arc, Color color, StableIds* ids) {
  auto element = kind(LensFlareElementKind::hoop, std::move(name), amount, color, ids);
  element.radius = radius;
  element.arc_start = -arc;
  element.arc_end = arc;
  // LF-7: the arc's ends keep the feather they had from the Softness.
  element.arc_softness = element.softness;
  return element;
}

LensFlareElement iris(std::string name, double amount, double axis, double radius, Color color, StableIds* ids) {
  auto element = kind(LensFlareElementKind::iris, std::move(name), amount, color, ids);
  element.axis = axis;
  element.radius = radius;
  return element;
}

LensFlareElement caustic(std::string name, double amount, double axis, double radius, std::int32_t folds,
                         double depth, Color color, StableIds* ids) {
  auto element = kind(LensFlareElementKind::caustic, std::move(name), amount, color, ids);
  element.axis = axis;
  element.radius = radius;
  element.folds = folds;
  element.depth = depth;
  return element;
}

LensFlareElement textured(std::string name, double amount, std::int32_t texture, double axis, double radius,
                          Color color, StableIds* ids) {
  auto element = kind(LensFlareElementKind::textured, std::move(name), amount, color, ids);
  element.texture = texture;
  element.axis = axis;
  element.radius = radius;
  return element;
}
} // namespace vecto::core::lens_flare_build
