#include "vecto/core/parametric_3d.hpp"

#include <algorithm>
#include <cmath>

namespace vecto::core {
namespace {

constexpr Parametric3DType types[]{
    {Parametric3DKind::box, "box", "Cube / Box", false},
    {Parametric3DKind::slab, "slab", "Plane / Slab", false},
    {Parametric3DKind::sphere, "sphere", "Sphere", false},
    {Parametric3DKind::ellipsoid, "ellipsoid", "Ellipsoid", false},
    {Parametric3DKind::dome, "dome", "Hemisphere / Dome", false},
    {Parametric3DKind::cylinder, "cylinder", "Cylinder", false},
    {Parametric3DKind::cone, "cone", "Cone / Frustum", false},
    {Parametric3DKind::tube, "tube", "Tube", false},
    {Parametric3DKind::disc, "disc", "Disc / Annulus", false},
    {Parametric3DKind::torus, "torus", "Torus / Ring", false},
    {Parametric3DKind::capsule, "capsule", "Capsule", false},
    {Parametric3DKind::tank, "tank", "Tank / Barrel", false},
    {Parametric3DKind::prism, "prism", "Prism", false},
    {Parametric3DKind::pyramid, "pyramid", "Pyramid", false},
    {Parametric3DKind::wedge, "wedge", "Wedge", false},
    {Parametric3DKind::platonic, "platonic", "Platonic Solid", false},
    {Parametric3DKind::star, "star", "Star Solid", false},
    {Parametric3DKind::gear, "gear", "Gear / Cog", false},
    {Parametric3DKind::arrow, "arrow", "Arrow", false},
    {Parametric3DKind::elbow, "elbow", "Pipe Elbow", false},
    {Parametric3DKind::helix, "helix", "Helix / Spring", false},
    {Parametric3DKind::spiral, "spiral", "Spiral Coil", false},
    {Parametric3DKind::knot, "knot", "Torus Knot", false},
    {Parametric3DKind::twisted, "twisted", "Twisted Solid", true},
    {Parametric3DKind::ribbed, "ribbed", "Ribbed / Fluted Form", true},
    {Parametric3DKind::wireframe, "wireframe", "Wireframe Solid", true},
    {Parametric3DKind::orbital, "orbital", "Orbital Cage", true},
    {Parametric3DKind::outline, "outline", "Outline Shape", true},
    {Parametric3DKind::inflated, "inflated", "Inflated Symbol", true},
    {Parametric3DKind::flower, "flower", "Flower / Rosette", true},
    {Parametric3DKind::crystal, "crystal", "Faceted Crystal", true},
    {Parametric3DKind::perforated, "perforated", "Perforated Block", true},
    {Parametric3DKind::beaded, "beaded", "Beaded Loop", true},
    {Parametric3DKind::stacked, "stacked", "Stacked Forms", true},
    {Parametric3DKind::wave, "wave", "Wavy Strip", true},
    {Parametric3DKind::spool, "spool", "Spool / Hourglass", true},
    {Parametric3DKind::cluster, "cluster", "Rounded Cluster", true},
};

constexpr Parametric3DNumber numbers[]{
    {"primitive3d.width", "Width", "Shape", &Parametric3DIntent::width, .1, 100000, 1, false, true,
     "Overall local X size, in document units. Object placement and scale stay in Transform."},
    {"primitive3d.height", "Height", "Shape", &Parametric3DIntent::height, .1, 100000, 1, false, true,
     "Overall local Y size, in document units."},
    {"primitive3d.depth", "Depth", "Shape", &Parametric3DIntent::depth, .1, 100000, 1, false, true,
     "Overall local Z size or extrusion depth, in document units."},
    {"primitive3d.radius", "Radius", "Shape", &Parametric3DIntent::radius, .1, 100000, 1, false, true,
     "Outer or centre-line radius, in document units. Tube thickness is controlled separately."},
    {"primitive3d.inner_radius", "Inner Radius", "Shape", &Parametric3DIntent::inner_radius, 0, 100000, 1, false, true,
     "Hole, valley or starting radius, in document units. Evaluation limits it to fit inside the outer radius."},
    {"primitive3d.top_radius", "Top Radius", "Shape", &Parametric3DIntent::top_radius, 0, 100000, 1, false, true,
     "Radius at the top of the form. Zero makes a pointed cone or pyramid."},
    {"primitive3d.tube_radius", "Tube Radius", "Shape", &Parametric3DIntent::tube_radius, .1, 100000, 1, false, true,
     "Radius of the swept tube, wire or bead, in document units."},
    {"primitive3d.thickness", "Thickness", "Shape", &Parametric3DIntent::thickness, .1, 100000, 1, false, true,
     "Wall, strip or arm thickness, in document units. Thin parts limit the effective edge radius."},
    {"primitive3d.sides", "Sides", "Shape", &Parametric3DIntent::sides, 3, 64, 1, true, false,
     "Number of polygon sides, star points or gear teeth; longitudinal winding for a knot. Knot winding counts with a shared factor reduce to one traversal. Changes use Step animation."},
    {"primitive3d.count", "Count", "Shape", &Parametric3DIntent::count, 2, 64, 1, true, false,
     "Number of ribs, hoops, petals, beads, stacked sections or lobes; meridional winding for a knot. Whole-number changes use Step animation."},
    {"primitive3d.turns", "Turns", "Shape", &Parametric3DIntent::turns, .25, 24, .1, false, false,
     "Number of revolutions along the coil. Fractional turns produce a partial final revolution."},
    {"primitive3d.pitch", "Pitch", "Shape", &Parametric3DIntent::pitch, 0, 10000, 1, false, true,
     "Axial distance per coil turn or between stacked sections, in document units."},
    {"primitive3d.taper", "Taper", "Shape", &Parametric3DIntent::taper, -1, 1, .01, false, false,
     "Radius change along the form: zero is constant, positive narrows the end and negative widens it."},
    {"primitive3d.twist", "Twist", "Shape", &Parametric3DIntent::twist, -1440, 1440, 1, false, false,
     "Total profile rotation from one end to the other, in degrees."},
    {"primitive3d.phase", "Phase", "Shape", &Parametric3DIntent::phase, -360, 360, 1, false, false,
     "Phase of the procedural pattern, in degrees. Animate it to move the pattern without moving the object."},
    {"primitive3d.amplitude", "Amplitude", "Shape", &Parametric3DIntent::amplitude, 0, 100000, 1, false, true,
     "Maximum wave displacement or radial bulge, in document units."},
    {"primitive3d.frequency", "Frequency", "Shape", &Parametric3DIntent::frequency, .25, 24, .1, false, false,
     "Number of wave cycles across the strip."},
    {"primitive3d.rib_depth", "Rib Depth", "Shape", &Parametric3DIntent::rib_depth, 0, 100000, 1, false, true,
     "Depth of the fluting, in document units. Evaluation limits it to preserve the core of the object."},
    {"primitive3d.cap_height", "Cap Height", "Shape", &Parametric3DIntent::cap_height, .1, 100000, 1, false, true,
     "Rounded-cap height, crystal tip length or arrow-head length, in document units."},
    {"primitive3d.hole_radius", "Hole Radius", "Shape", &Parametric3DIntent::hole_radius, .1, 100000, 1, false, true,
     "Radius of the through-hole, in document units. It is limited by the surrounding wall."},
    {"primitive3d.bevel_radius", "Radius / Width", "Edges", &Parametric3DIntent::bevel_radius, 0, 10000, 1, false, true,
     "Fillet radius or straight bevel width, in document units. Limited locally to prevent overlapping edges; smooth closed surfaces have no rim to round."},
    {"primitive3d.bevel_segments", "Edge Segments", "Edges", &Parametric3DIntent::bevel_segments, 1, 24, 1, true, false,
     "Segments across rounded edge profiles. More segments improve the silhouette; normals remain continuous at smooth joins."},
    {"primitive3d.segments", "Surface Segments", "Geometry", &Parametric3DIntent::segments, 12, 128, 1, true, false,
     "Resolution around curved surfaces and per coil revolution. Higher values increase geometry and memory use."},
    {"primitive3d.start_angle", "Start Angle", "Slice", &Parametric3DIntent::start_angle, -360, 360, 1, false, false,
     "Starting angle of the radial slice, in degrees."},
    {"primitive3d.sweep_angle", "Sweep", "Slice", &Parametric3DIntent::sweep_angle, 1, 360, 1, false, false,
     "Angular extent, in degrees. A full 360-degree sweep closes seamlessly; shorter sweeps have end caps."},
    {"primitive3d.latitude_start", "Latitude Start", "Slice", &Parametric3DIntent::latitude_start, 0, 179, 1, false, false,
     "Upper latitude cut in degrees from the top pole. Cuts are capped and use the edge settings."},
    {"primitive3d.latitude_end", "Latitude End", "Slice", &Parametric3DIntent::latitude_end, 1, 180, 1, false, false,
     "Lower latitude cut in degrees from the top pole. Evaluation keeps it below the upper cut."},
};

constexpr Parametric3DOption polyhedron_options[]{{"tetrahedron", "Tetrahedron"}, {"cube", "Cube"},
    {"octahedron", "Octahedron"}, {"dodecahedron", "Dodecahedron"}, {"icosahedron", "Icosahedron"}};
constexpr Parametric3DOption outline_options[]{{"polygon", "Polygon"}, {"star", "Star"},
    {"sparkle", "Sparkle"}, {"flower", "Flower"}, {"circle", "Circle"}};
constexpr Parametric3DOption coil_options[]{{"straight", "Straight"}, {"conical", "Conical"}, {"spherical", "Spherical"}};
constexpr Parametric3DOption ribbed_options[]{{"sphere", "Sphere"}, {"cylinder", "Cylinder"}, {"torus", "Torus"}};
constexpr Parametric3DOption hole_options[]{{"circle", "Circle"}, {"polygon", "Polygon"}};
constexpr Parametric3DOption stack_options[]{{"rings", "Rings"}, {"discs", "Discs"}};
constexpr Parametric3DChoice choices[]{
    {"primitive3d.polyhedron", "Solid", "Choose the regular solid. This topology choice uses Step animation.", polyhedron_options},
    {"primitive3d.outline_shape", "Outline", "Choose the loop's outline. Star and Sparkle use Inner Radius for their valleys.", outline_options},
    {"primitive3d.coil_profile", "Profile", "Choose a straight, conical or spherical coil envelope. Taper adjusts the envelope further.", coil_options},
    {"primitive3d.ribbed_shape", "Shape", "Choose a fluted sphere, cylinder or torus. Rib Count and Rib Depth shape its surface.", ribbed_options},
    {"primitive3d.hole_shape", "Hole Shape", "Choose a circular or regular polygonal through-hole. Sides applies to Polygon.", hole_options},
    {"primitive3d.stack_shape", "Shape", "Choose stacked rings or solid discs. Pitch controls their axial spacing.", stack_options},
};

bool contains(std::string_view list, std::string_view name) noexcept {
  while (!list.empty()) {
    const auto end = list.find(' ');
    if (list.substr(0, end) == name) return true;
    if (end == std::string_view::npos) break;
    list.remove_prefix(end + 1);
  }
  return false;
}

}  // namespace

std::span<const Parametric3DType> parametric_3d_types() noexcept { return types; }
std::span<const Parametric3DNumber> parametric_3d_numbers() noexcept { return numbers; }
std::span<const Parametric3DChoice> parametric_3d_choices() noexcept { return choices; }

const Parametric3DType* parametric_3d_type(Parametric3DKind kind) noexcept {
  const auto found = std::ranges::find(types, kind, &Parametric3DType::kind);
  return found == std::end(types) ? nullptr : found;
}

std::optional<Parametric3DKind> parse_parametric_3d_kind(std::string_view name) noexcept {
  const auto found = std::ranges::find(types, name, &Parametric3DType::id);
  return found == std::end(types) ? std::nullopt : std::optional(found->kind);
}

bool parametric_3d_uses(Parametric3DKind kind, std::string_view property) noexcept {
  if (!property.starts_with(kParametric3DPrefix)) return false;
  property.remove_prefix(kParametric3DPrefix.size());
  if (contains("edges bevel_radius", property)) return true;
  if (property == "bevel_segments") {
    return kind != Parametric3DKind::wireframe && kind != Parametric3DKind::orbital &&
        kind != Parametric3DKind::ribbed && kind != Parametric3DKind::inflated &&
        kind != Parametric3DKind::flower && kind != Parametric3DKind::cluster &&
        kind != Parametric3DKind::elbow;
  }
  if (property == "segments") {
    return kind != Parametric3DKind::box && kind != Parametric3DKind::slab &&
        kind != Parametric3DKind::prism && kind != Parametric3DKind::pyramid &&
        kind != Parametric3DKind::wedge && kind != Parametric3DKind::platonic &&
        kind != Parametric3DKind::crystal;
  }
  std::string_view fields;
  switch (kind) {
    case Parametric3DKind::box: fields = "width height depth"; break;
    case Parametric3DKind::slab: fields = "width height thickness"; break;
    case Parametric3DKind::sphere:
      fields = "radius latitude_start latitude_end start_angle sweep_angle"; break;
    case Parametric3DKind::ellipsoid:
      fields = "width height depth latitude_start latitude_end start_angle sweep_angle"; break;
    case Parametric3DKind::dome: fields = "radius cap_height start_angle sweep_angle"; break;
    case Parametric3DKind::cylinder: fields = "radius height start_angle sweep_angle"; break;
    case Parametric3DKind::cone: fields = "radius top_radius height start_angle sweep_angle"; break;
    case Parametric3DKind::tube: fields = "radius inner_radius height start_angle sweep_angle"; break;
    case Parametric3DKind::disc: fields = "radius inner_radius thickness start_angle sweep_angle"; break;
    case Parametric3DKind::torus: fields = "radius tube_radius start_angle sweep_angle"; break;
    case Parametric3DKind::capsule: fields = "radius height"; break;
    case Parametric3DKind::tank: fields = "radius height cap_height amplitude"; break;
    case Parametric3DKind::prism: fields = "radius height sides taper"; break;
    case Parametric3DKind::pyramid: fields = "radius top_radius height sides"; break;
    case Parametric3DKind::wedge: fields = "width height depth taper"; break;
    case Parametric3DKind::platonic: fields = "radius polyhedron"; break;
    case Parametric3DKind::star: fields = "radius inner_radius depth sides twist"; break;
    case Parametric3DKind::gear: fields = "radius inner_radius hole_radius depth sides"; break;
    case Parametric3DKind::arrow: fields = "width height depth thickness cap_height"; break;
    case Parametric3DKind::elbow: fields = "radius tube_radius thickness start_angle sweep_angle"; break;
    case Parametric3DKind::helix: fields = "radius tube_radius turns pitch taper coil_profile"; break;
    case Parametric3DKind::spiral: fields = "radius inner_radius tube_radius turns pitch"; break;
    case Parametric3DKind::knot: fields = "radius tube_radius sides count"; break;
    case Parametric3DKind::twisted: fields = "width height depth twist taper"; break;
    case Parametric3DKind::ribbed: fields = "radius height count rib_depth twist phase ribbed_shape"; break;
    case Parametric3DKind::wireframe: fields = "radius tube_radius polyhedron"; break;
    case Parametric3DKind::orbital: fields = "radius tube_radius count phase"; break;
    case Parametric3DKind::outline: fields = "radius inner_radius tube_radius sides outline_shape"; break;
    case Parametric3DKind::inflated: fields = "radius thickness depth count"; break;
    case Parametric3DKind::flower: fields = "radius thickness depth count phase"; break;
    case Parametric3DKind::crystal: fields = "radius height cap_height sides"; break;
    case Parametric3DKind::perforated: fields = "width height depth hole_radius sides hole_shape"; break;
    case Parametric3DKind::beaded: fields = "radius inner_radius tube_radius count sides outline_shape"; break;
    case Parametric3DKind::stacked: fields = "radius thickness count pitch taper stack_shape"; break;
    case Parametric3DKind::wave: fields = "width height thickness amplitude frequency phase"; break;
    case Parametric3DKind::spool: fields = "radius inner_radius height"; break;
    case Parametric3DKind::cluster: fields = "radius tube_radius count amplitude phase"; break;
  }
  return contains(fields, property);
}

bool valid_parametric_3d(const Parametric3DIntent& value) noexcept {
  if (!parametric_3d_type(value.kind) || value.edges > Parametric3DEdge::fillet) return false;
  if (!std::isfinite(value.variant) || value.variant < 0 || value.variant > 4 || value.variant != std::round(value.variant))
    return false;
  for (const auto& choice : choices)
    if (parametric_3d_uses(value.kind, choice.id) && value.variant >= double(choice.options.size())) return false;
  for (const auto& spec : numbers) {
    const double number = value.*spec.member;
    if (!std::isfinite(number) || number < spec.minimum || number > spec.maximum ||
        (spec.integral && number != std::round(number))) return false;
  }
  return true;
}

Parametric3DIntent default_parametric_3d(Parametric3DKind kind) noexcept {
  Parametric3DIntent result;
  result.kind = kind;
  if (kind == Parametric3DKind::ellipsoid) {
    result.width = 280;
    result.height = 200;
    result.depth = 160;
  }
  if (kind == Parametric3DKind::capsule) {
    result.radius = 90;
    result.height = 360;
  }
  if (kind == Parametric3DKind::beaded) {
    result.count = 28;
    result.tube_radius = 12;
  }
  if (kind == Parametric3DKind::cone || kind == Parametric3DKind::pyramid) result.top_radius = 0;
  if (kind == Parametric3DKind::star || kind == Parametric3DKind::gear ||
      kind == Parametric3DKind::arrow || kind == Parametric3DKind::perforated) result.depth = 40;
  if (kind == Parametric3DKind::elbow) {
    result.sweep_angle = 90;
    result.thickness = 6;
    result.tube_radius = 24;
  }
  if (kind == Parametric3DKind::disc) result.inner_radius = 0;
  if (kind == Parametric3DKind::star) result.twist = 0;
  if (kind == Parametric3DKind::flower) {
    result.depth = 24;
    result.thickness = 30;
  }
  if (kind == Parametric3DKind::wave) {
    result.width = 320;
    result.height = 80;
    result.thickness = 20;
  }
  if (kind == Parametric3DKind::dome) result.cap_height = 120;
  if (kind == Parametric3DKind::knot) {
    result.sides = 3;
    result.count = 2;
  }
  if (kind == Parametric3DKind::cluster) {
    result.radius = 45;
    result.tube_radius = 65;
    result.count = 4;
  }
  if (kind == Parametric3DKind::inflated) {
    result.count = 4;
    result.thickness = 60;
    result.depth = 60;
  }
  return result;
}

Parametric3DIntent parametric_3d_sampling_parameters(const Parametric3DIntent& intent) noexcept {
  auto p = intent;
  double extent{};
  switch (p.kind) {
    case Parametric3DKind::wireframe:
      extent = p.radius + p.tube_radius;
      break;
    case Parametric3DKind::outline:
    case Parametric3DKind::orbital:
      p.tube_radius = std::min(p.tube_radius, p.radius *
          (p.kind == Parametric3DKind::outline ? .15 : .2));
      extent = p.radius + p.tube_radius;
      break;
    case Parametric3DKind::elbow:
      p.tube_radius = std::min(p.tube_radius, p.radius * .6);
      extent = p.radius + p.tube_radius;
      break;
    case Parametric3DKind::flower:
      extent = std::max({p.radius, p.thickness / 2, p.depth / 2});
      break;
    case Parametric3DKind::inflated:
      p.thickness = std::min(p.thickness, p.radius * 1.4);
      extent = std::max(p.radius, p.depth / 2);
      break;
    case Parametric3DKind::cluster:
      extent = std::max(p.radius, p.amplitude) + p.tube_radius;
      break;
    case Parametric3DKind::ribbed:
      extent = p.radius;
      break;
    default:
      return p;
  }
  const double multiplier = p.kind == Parametric3DKind::elbow || p.kind == Parametric3DKind::orbital ? 2 : 1;
  // Union fields walk up to 64 lobes or 128 outline segments per sample.
  // Reserve the larger grid for the constant-cost hollow elbow field.
  const double maximum_segments = p.kind == Parametric3DKind::elbow ? 128 : 64;
  p.segments = std::clamp(p.segments * multiplier, 32., maximum_segments);
  // More than one cell diagonal of material, allowing for the enlarged feature,
  // blend support, grid padding and bounds margin. Cost never tracks 1/radius.
  const double feature = 4 * extent / (p.segments - 10);
  if (p.kind == Parametric3DKind::flower || p.kind == Parametric3DKind::inflated) {
    p.radius = std::max(p.radius, feature * 2);
    p.thickness = std::max(p.thickness, feature * 2);
    p.depth = std::max(p.depth, feature * 2);
  } else if (p.kind == Parametric3DKind::elbow) {
    p.tube_radius = std::max(p.tube_radius, feature * 2.2);
    p.thickness = std::clamp(p.thickness, feature * 2, p.tube_radius * .95);
    // A short angular cut is also a thin feature; leave room for its end bevels.
    const double minimum_sweep = std::min(180., 4 * feature /
        std::max(feature, p.radius - p.tube_radius) * 180 / std::acos(-1.));
    p.sweep_angle = std::max(p.sweep_angle, minimum_sweep);
  } else if (p.kind == Parametric3DKind::ribbed) {
    if (unsigned(p.variant) == 2) {
      p.height = std::max(p.height, feature * 4);
      const double minor = std::min(p.height / 4, p.radius * .4);
      p.rib_depth = std::min(p.rib_depth, std::max(0., minor - feature));
    }
  } else {
    p.tube_radius = std::max(p.tube_radius, feature);
  }
  return p;
}

std::array<double, 3> parametric_3d_half_extents(const Parametric3DIntent& intent) noexcept {
  const auto p = parametric_3d_sampling_parameters(intent);
  // Marching tetrahedra interpolates crossings within a cell. Reserve a cell
  // beyond the analytic support, including the 4% padded sampling domain.
  const auto implicit = [](double x, double y, double z) {
    return std::array<double, 3>{x * 1.1, y * 1.1, z * 1.1};
  };
  switch (p.kind) {
    case Parametric3DKind::box:
    case Parametric3DKind::ellipsoid:
    case Parametric3DKind::arrow:
    case Parametric3DKind::perforated: return {p.width / 2, p.height / 2, p.depth / 2};
    case Parametric3DKind::wedge:
      return {p.width * (.5 + std::abs(p.taper) / 8), p.height / 2, p.depth / 2};
    case Parametric3DKind::slab: return {p.width / 2, p.height / 2, p.thickness / 2};
    case Parametric3DKind::wave:
      return {p.width / 2, p.height / 2, p.amplitude + p.thickness / 2};
    case Parametric3DKind::twisted: {
      const double radial = std::hypot(p.width, p.depth) * (1 + std::abs(p.taper)) / 2;
      return {radial, p.height / 2, radial};
    }
    case Parametric3DKind::helix: {
      const double radial = p.radius * (1 + std::abs(p.taper)) + p.tube_radius;
      return {radial, p.turns * p.pitch / 2 + p.tube_radius, radial};
    }
    case Parametric3DKind::spiral:
      return {p.radius + p.tube_radius, p.radius + p.tube_radius,
              p.pitch * p.turns / 2 + p.tube_radius};
    case Parametric3DKind::torus: {
      const double radial = p.radius + p.tube_radius;
      return {radial, radial, radial};
    }
    case Parametric3DKind::elbow:
      return implicit(p.radius + p.tube_radius, p.radius + p.tube_radius, p.tube_radius);
    case Parametric3DKind::orbital:
    case Parametric3DKind::wireframe: {
      const double rounding = p.edges == Parametric3DEdge::none ? 0
          : std::min({p.bevel_radius, p.radius * .25, p.tube_radius * .75});
      const double radial = p.radius + p.tube_radius + rounding;
      return implicit(radial, radial, radial);
    }
    case Parametric3DKind::outline:
      return implicit(p.radius + p.tube_radius, p.radius + p.tube_radius, p.tube_radius);
    case Parametric3DKind::beaded:
      return {p.radius + p.tube_radius, p.radius + p.tube_radius, p.tube_radius};
    case Parametric3DKind::knot: {
      const double radial = p.radius * 1.5 + p.tube_radius;
      return {radial, radial, radial};
    }
    case Parametric3DKind::star:
    case Parametric3DKind::gear: return {p.radius, p.radius, p.depth / 2};
    case Parametric3DKind::disc: return {p.radius, p.radius, p.thickness / 2};
    case Parametric3DKind::inflated:
    case Parametric3DKind::flower: {
      const double rounding = p.edges == Parametric3DEdge::none ? 0
          : std::min({p.bevel_radius, p.radius * .25, p.tube_radius * .75, p.thickness * .25, p.depth * .25});
      if (p.kind == Parametric3DKind::inflated) {
        const double radius = p.thickness / 2;
        return implicit(p.radius + rounding, p.radius + rounding,
                        p.depth / 2 * (1 + rounding / radius));
      }
      const double expansion = 1 + 2 * rounding / std::min({p.radius, p.thickness, p.depth});
      const double radial = p.radius / 2 + std::max(p.radius, p.thickness) / 2 * expansion;
      return implicit(radial, radial, p.depth / 2 * expansion);
    }
    case Parametric3DKind::cluster: {
      const double rounding = p.edges == Parametric3DEdge::none ? 0
          : std::min({p.bevel_radius, p.radius * .25, p.tube_radius * .75});
      return implicit(p.radius + p.tube_radius + rounding, p.radius + p.tube_radius + rounding,
                      p.amplitude + p.tube_radius + rounding);
    }
    case Parametric3DKind::stacked: {
      const double radial = p.radius * (1 + std::abs(p.taper));
      return {radial, (p.count - 1) * p.pitch / 2 + p.thickness / 2, radial};
    }
    case Parametric3DKind::cylinder:
    case Parametric3DKind::tube:
    case Parametric3DKind::spool: return {p.radius, p.height / 2, p.radius};
    case Parametric3DKind::cone:
    case Parametric3DKind::pyramid: {
      const double radial = std::max(p.radius, p.top_radius);
      return {radial, p.height / 2, radial};
    }
    case Parametric3DKind::prism: {
      const double radial = p.radius * (1 + std::abs(p.taper));
      return {radial, p.height / 2, radial};
    }
    case Parametric3DKind::capsule:
      return {p.radius, std::max(p.height / 2, p.radius), p.radius};
    case Parametric3DKind::tank:
      return {p.radius + p.amplitude, p.height / 2 + p.cap_height, p.radius + p.amplitude};
    case Parametric3DKind::ribbed: {
      const double axial = unsigned(p.variant) == 0 ? p.radius
          : unsigned(p.variant) == 1 ? p.height / 2 : std::min(p.height / 4, p.radius * .4);
      return implicit(p.radius, axial, p.radius);
    }
    case Parametric3DKind::crystal:
      return {p.radius, p.height / 2 + p.cap_height, p.radius};
    case Parametric3DKind::dome: return {p.radius, p.cap_height / 2, p.radius};
    default: return {p.radius, p.radius, p.radius};
  }
}

}  // namespace vecto::core
