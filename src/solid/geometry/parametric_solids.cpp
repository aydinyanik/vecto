#include "parametric_recipes.hpp"
#include "geometry/filled_region_triangulation.hpp"
#include "geometry/point_math.hpp"
#include "solid_geometry.hpp"
#include "mesh_wire_edges.hpp"
#include "solid_smoothing.hpp"
#include "solid_surface_refinement.hpp"
#include "vecto/core/document_intents.hpp"
#include "vecto/core/primitive_paths.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>

namespace vecto::solid::parametric {
namespace {
using Kind = core::Parametric3DKind;
constexpr double pi = std::numbers::pi;

Polyhedron prism(double bottom, double top, double height, unsigned sides) {
  Polyhedron poly;
  for (unsigned row = 0; row < 2; ++row) {
    const double radius = row ? top : bottom;
    for (unsigned i = 0; i < sides; ++i) {
      const double a = 2 * pi * i / sides;
      poly.vertices.push_back({radius * std::cos(a), row ? -height / 2 : height / 2, radius * std::sin(a)});
    }
  }
  std::vector<unsigned> base, lid;
  for (unsigned i = 0; i < sides; ++i) {
    base.push_back(i);
    lid.push_back(i + sides);
    const unsigned next = (i + 1) % sides;
    if (top > 0) poly.faces.push_back({i, next, next + sides, i + sides});
    else poly.faces.push_back({i, next, sides});
  }
  poly.faces.push_back(std::move(base));
  if (top > 0) poly.faces.push_back(std::move(lid));
  else poly.vertices.resize(sides + 1);
  return poly;
}

Mesh chamfered(const core::CanonicalPath& path, const core::SolidIntent& intent, double tolerance) {
  const auto basis = refine_surface_profile(make_surface_basis(path, tolerance), intent);
  Mesh mesh;
  const double radius = std::min(intent.bevel_radius, intent.depth * .49);
  for (const double sign : {1., -1.}) {
    for (std::size_t i = 0; i < basis.points.size(); ++i) {
      const auto point = basis.points[i];
      const double height = intent.depth / 2 - radius + std::min(radius, basis.distance[i]);
      mesh.vertices.push_back({float(point.x), float(point.y), float(sign * height)});
    }
  }
  const auto count = static_cast<std::uint32_t>(basis.points.size());
  mesh.triangles = basis.triangles;
  for (const auto t : basis.triangles) mesh.triangles.push_back({t.c + count, t.b + count, t.a + count});
  for (const auto edge : basis.rim) {
    const auto a = edge[0], b = edge[1];
    mesh.triangles.push_back({b, a, a + count});
    mesh.triangles.push_back({b, a + count, b + count});
  }
  hide_slab_edges(mesh, basis.triangles.size());
  smooth_normals(mesh, core::SolidSmoothing::angle, 40);
  to_page_frame(mesh);
  return mesh;
}

// Clip across shared axial planes before twisting. A tall extrusion side must
// follow the deformation, rather than connect its rotated end rings in one step.
Mesh axial_subdivision(const Mesh& source, double depth, unsigned steps) {
  struct Sample final { Vector point, normal; };
  const auto vector = [](Vec3 value) { return Vector{value.x, value.y, value.z}; };
  const double spacing = depth / steps;
  Builder result(depth, false);
  const auto clip = [](const std::vector<Sample>& polygon, double plane, bool above) {
    std::vector<Sample> output;
    for (std::size_t i = 0; i < polygon.size(); ++i) {
      auto a = polygon[i], b = polygon[(i + 1) % polygon.size()];
      const bool keep_a = above ? a.point.z >= plane : a.point.z <= plane;
      const bool keep_b = above ? b.point.z >= plane : b.point.z <= plane;
      if (keep_a) output.push_back(a);
      if (keep_a == keep_b) continue;
      // Use a stable order for intersections shared by adjacent triangles.
      if (a.point.z > b.point.z) std::swap(a, b);
      const double t = (plane - a.point.z) / (b.point.z - a.point.z);
      auto point = a.point * (1 - t) + b.point * t;
      point.z = plane;
      output.push_back({point, a.normal * (1 - t) + b.normal * t});
    }
    return output;
  };
  for (std::size_t i = 0; i < source.triangles.size(); ++i) {
    const auto t = source.triangles[i];
    const auto n = source.normal_triangles.empty() ? t : source.normal_triangles[i];
    const std::vector<Sample> triangle{{vector(source.vertices[t.a]), vector(source.normals[n.a])},
        {vector(source.vertices[t.b]), vector(source.normals[n.b])},
        {vector(source.vertices[t.c]), vector(source.normals[n.c])}};
    const double low = std::min({triangle[0].point.z, triangle[1].point.z, triangle[2].point.z});
    const double high = std::max({triangle[0].point.z, triangle[1].point.z, triangle[2].point.z});
    const auto slab = [&](double z) {
      return unsigned(std::clamp(std::floor((z + depth / 2) / spacing), 0., double(steps - 1)));
    };
    for (unsigned j = slab(low); j <= slab(high); ++j) {
      auto polygon = clip(triangle, -depth / 2 + j * spacing, true);
      polygon = clip(polygon, -depth / 2 + (j + 1) * spacing, false);
      if (polygon.size() < 3) continue;
      std::vector<Corner> corners;
      for (const auto& sample : polygon) corners.push_back(result.vertex(sample.point, sample.normal));
      result.polygon(corners);
    }
  }
  return result.finish();
}

void orient_shading_fans(Mesh& mesh) {
  const auto vector = [](Vec3 p) { return Vector{p.x, p.y, p.z}; };
  std::vector<std::vector<Vector>> faces(mesh.normals.size());
  for (std::size_t i = 0; i < mesh.triangles.size(); ++i) {
    const auto t = mesh.triangles[i];
    const auto n = mesh.normal_triangles.empty() ? t : mesh.normal_triangles[i];
    const auto normal = unit(cross(vector(mesh.vertices[t.b]) - vector(mesh.vertices[t.a]),
                                   vector(mesh.vertices[t.c]) - vector(mesh.vertices[t.a])));
    for (const auto index : {n.a, n.b, n.c}) faces[index].push_back(normal);
  }
  for (std::size_t i = 0; i < mesh.normals.size(); ++i) {
    const auto normal = orient_normal(vector(mesh.normals[i]), faces[i]);
    mesh.normals[i] = {float(normal.x), float(normal.y), float(normal.z)};
  }
}

struct OutlineSample final {
  Vector point, outward;
};

Mesh rounded_extrusion(const core::CanonicalPath& path, double depth, double requested_radius,
                       unsigned edge_segments, unsigned surface_segments) {
  using geometry::point_math::add;
  using geometry::point_math::sub;
  using geometry::point_math::mul;
  using geometry::point_math::cubic_point;
  using geometry::point_math::cubic_derivative;
  using geometry::point_math::cubic_second_derivative;
  const auto outline = core::editable_path_from_canonical(path, {}, {}, {}, {}, {});
  std::vector<std::vector<OutlineSample>> contours;
  double radius = std::min(requested_radius, depth * .49);
  const double extent = std::max({path.bounds.width, path.bounds.height, depth});
  const double epsilon = extent * 1e-8;
  for (const auto& contour : outline.contours) {
    double area{};
    for (std::size_t i = 0; i < contour.anchors.size(); ++i) {
      const auto a = contour.anchors[i].position;
      const auto b = contour.anchors[(i + 1) % contour.anchors.size()].position;
      area += a.x * b.y - a.y * b.x;
    }
    // These symbol paths contain an outer contour, followed by any holes.
    const double direction = (area < 0 ? -1. : 1.) * (contours.empty() ? 1. : -1.);
    std::vector<OutlineSample> samples;
    for (std::size_t i = 0; i < contour.segments.size(); ++i) {
      const auto& a = contour.anchors[i];
      const auto& b = contour.anchors[(i + 1) % contour.anchors.size()];
      const auto p0 = a.position, p3 = b.position;
      const auto p1 = a.outgoing ? add(p0, *a.outgoing) : p0;
      const auto p2 = b.incoming ? add(p3, *b.incoming) : p3;
      const auto chord = sub(p3, p0);
      if (geometry::point_math::length(chord) <= epsilon) continue;
      const bool curved = std::abs(geometry::point_math::cross(chord, sub(p1, p0))) > epsilon * epsilon ||
                          std::abs(geometry::point_math::cross(chord, sub(p2, p0))) > epsilon * epsilon;
      auto start_tangent = curved ? sub(p1, p0) : chord;
      auto end_tangent = curved ? sub(p3, p2) : chord;
      start_tangent = mul(start_tangent, 1 / geometry::point_math::length(start_tangent));
      end_tangent = mul(end_tangent, 1 / geometry::point_math::length(end_tangent));
      const core::Point start_normal{start_tangent.y, -start_tangent.x};
      const core::Point end_normal{end_tangent.y, -end_tangent.x};
      const double denominator = geometry::point_math::cross(start_normal, end_normal);
      core::Point center{};
      double circle_radius{}, arc{};
      bool circular{};
      if (curved && std::abs(denominator) > 1e-8) {
        const double distance = geometry::point_math::cross(chord, end_normal) / denominator;
        center = add(p0, mul(start_normal, distance));
        circle_radius = std::abs(distance);
        const auto first = sub(p0, center), last = sub(p3, center);
        circular = std::abs(geometry::point_math::length(last) - circle_radius) < epsilon;
        arc = std::atan2(geometry::point_math::cross(first, last), geometry::point_math::dot(first, last));
      }
      const double fraction = circular ? std::abs(arc) / (2 * pi) : .25;
      const unsigned steps = curved ? std::max(2u, unsigned(std::ceil(surface_segments * fraction))) : 1;
      for (unsigned step = 0; step < steps; ++step) {
        const double t = double(step) / steps;
        auto point = add(p0, mul(chord, t));
        auto tangent = start_tangent;
        if (circular) {
          // Primitive round corners are authored as circular cubic arcs. Use the
          // exact circle here so its inward fillet closes cleanly at the centre,
          // without the tiny cusps of an offset cubic circle approximation.
          const auto first = sub(p0, center);
          const double c = std::cos(arc * t), sine = std::sin(arc * t);
          const core::Point radial{first.x * c - first.y * sine, first.x * sine + first.y * c};
          point = add(center, radial);
          tangent = mul(core::Point{-radial.y, radial.x}, (arc < 0 ? -1. : 1.) / circle_radius);
          if (arc * direction > 0) radius = std::min(radius, circle_radius);
        } else if (curved) {
          point = cubic_point(p0, p1, p2, p3, t);
          const auto first = cubic_derivative(p0, p1, p2, p3, t);
          const auto second = cubic_second_derivative(p0, p1, p2, p3, t);
          const double speed = geometry::point_math::length(first);
          tangent = mul(first, 1 / speed);
          const double curvature = geometry::point_math::cross(first, second) * direction /
                                   (speed * speed * speed);
          if (curvature > 0) radius = std::min(radius, .99 / curvature);
        }
        samples.push_back({{point.x, point.y, 0}, {direction * tangent.y, -direction * tangent.x, 0}});
      }
    }
    contours.push_back(std::move(samples));
  }
  Builder builder(extent, false);
  std::vector<geometry::RegionRing> caps;
  const double wall = depth / 2 - radius;
  const unsigned rings = std::max(1u, edge_segments);
  for (const auto& contour : contours) {
    std::array<std::vector<Corner>, 2> rim;
    geometry::RegionRing cap;
    for (const auto& sample : contour) {
      const auto p = sample.point - sample.outward * radius;
      const core::Point point{p.x, p.y};
      if (cap.empty() || geometry::point_math::length(sub(point, cap.back())) > epsilon)
        cap.push_back(point);
      rim[0].push_back(builder.vertex(sample.point + Vector{0, 0, -wall}, sample.outward));
      rim[1].push_back(builder.vertex(sample.point + Vector{0, 0, wall}, sample.outward));
    }
    if (cap.size() > 1 && geometry::point_math::length(sub(cap.front(), cap.back())) <= epsilon)
      cap.pop_back();
    caps.push_back(std::move(cap));
    for (std::size_t i = 0; i < contour.size(); ++i) {
      const auto next = (i + 1) % contour.size();
      builder.quad(rim[0][i], rim[0][next], rim[1][next], rim[1][i]);
    }
    for (unsigned side = 0; side < 2; ++side) {
      const double sign = side == 0 ? -1. : 1.;
      auto previous = rim[side];
      for (unsigned ring = 1; ring <= rings; ++ring) {
        const double angle = pi * .5 * ring / rings;
        const double horizontal = ring == rings ? 0 : std::cos(angle);
        const double vertical = ring == rings ? 1 : std::sin(angle);
        std::vector<Corner> current;
        for (const auto& sample : contour) {
          const auto point = sample.point - sample.outward * (radius * (1 - horizontal)) +
                             Vector{0, 0, sign * (wall + radius * vertical)};
          const auto normal = sample.outward * horizontal + Vector{0, 0, sign * vertical};
          current.push_back(builder.vertex(point, normal));
        }
        for (std::size_t i = 0; i < contour.size(); ++i) {
          const auto next = (i + 1) % contour.size();
          builder.quad(previous[i], previous[next], current[next], current[i]);
        }
        previous = std::move(current);
      }
    }
  }
  std::vector<geometry::RegionRing> triangles;
  if (!geometry::triangulate_filled_rings(caps, core::FillRule::even_odd, triangles, {}))
    throw std::runtime_error("3D fillet radius does not fit the symbol outline");
  for (const double sign : {-1., 1.}) {
    for (const auto& triangle : triangles) {
      std::array<Corner, 3> corners;
      for (unsigned i = 0; i < 3; ++i)
        corners[i] = builder.vertex({triangle[i].x, triangle[i].y, sign * depth / 2}, {0, 0, sign});
      builder.triangle(corners[0], corners[1], corners[2]);
    }
  }
  return builder.finish();
}

double extrusion_outline_radius(core::PrimitiveIntent shape, double radius) {
  if (radius <= 0) {
    return 0;
  }
  shape.corner_radius = 0;
  shape.inner_corner_radius = 0;
  const auto path = core::make_primitive_path(shape);
  const auto outline = core::editable_path_from_canonical(path, {}, {}, {}, {}, {});
  for (const auto& contour : outline.contours) {
    const auto count = contour.anchors.size();
    if (count < 3) {
      continue;
    }
    for (std::size_t i = 0; i < count; ++i) {
      const auto& previous = contour.anchors[(i + count - 1) % count];
      const auto& corner = contour.anchors[i];
      const auto& next = contour.anchors[(i + 1) % count];
      // Circular holes already have a curved outline, with no corners to trim.
      if (previous.outgoing || corner.incoming || corner.outgoing || next.incoming) {
        continue;
      }
      const auto incoming = geometry::point_math::sub(previous.position, corner.position);
      const auto outgoing = geometry::point_math::sub(next.position, corner.position);
      const double before = geometry::point_math::length(incoming);
      const double after = geometry::point_math::length(outgoing);
      if (before <= 0 || after <= 0) {
        continue;
      }
      const double cosine = geometry::point_math::dot(incoming, outgoing) / (before * after);
      const double tangent = std::tan(std::acos(std::clamp(cosine, -1., 1.)) * .5);
      // Keep at least 2% of every edge between adjacent rounded corners. The
      // 2D path's near-touching limit is too small for float mesh subdivision.
      radius = std::min(radius, std::min(before, after) * .49 * tangent);
    }
  }
  return radius;
}

void extruded(Builder& builder, const core::Parametric3DIntent& p) {
  core::PrimitiveIntent shape;
  shape.radius = p.radius;
  // Star valleys and gear roots must enclose an area, even at authored zero.
  shape.inner_radius = std::clamp(p.inner_radius, p.radius * .01, p.radius * .95);
  shape.width = p.width;
  shape.height = p.height;
  shape.point_count = unsigned(p.sides);
  shape.thickness = p.thickness;
  shape.head_length = std::min(p.cap_height, p.width * .95);
  shape.hole_radius = std::min(p.hole_radius, shape.inner_radius * .8);
  core::SolidIntent solid;
  solid.direction = core::SolidDirection::both;
  solid.depth = p.depth;
  solid.bevel_radius = p.edges == core::Parametric3DEdge::none ? 0 : std::min(p.bevel_radius, p.depth * .49);
  if (p.edges == core::Parametric3DEdge::fillet) {
    double wall = std::numeric_limits<double>::max();
    if (p.kind == Kind::star) {
      wall = shape.inner_radius * 2;
    }
    if (p.kind == Kind::arrow) wall = std::min(p.thickness, p.height);
    if (p.kind == Kind::gear) {
      // The tooth roots are chords, so their midpoint is closer to the hole
      // than the authored root-circle radius.
      wall = shape.inner_radius * std::cos(pi / (4 * p.sides)) - shape.hole_radius;
    }
    if (p.kind == Kind::perforated) {
      const double half = std::min(p.width, p.height) / 2;
      wall = half - std::min(p.hole_radius, half * .88);
    }
    // Opposite profiles must fit the remaining material around a through-hole
    // or narrow shaft. Leave a positive cap strip instead of crossing the rims.
    solid.bevel_radius = std::min(solid.bevel_radius, std::max(0., wall) * .49);
  }
  // Limit the outline and depth profiles together. An oversized outline radius
  // trims both ends of an edge almost to its midpoint; twist subdivision can
  // then collapse the remaining sliver at float precision.
  if (p.kind == Kind::star) {
    shape.kind = core::PrimitiveKind::star;
  } else if (p.kind == Kind::gear) {
    shape.kind = core::PrimitiveKind::gear;
  } else if (p.kind == Kind::perforated) {
    shape.kind = core::PrimitiveKind::rectangle;
  } else {
    shape.kind = core::PrimitiveKind::arrow;
  }
  shape.corner_radius = extrusion_outline_radius(shape, solid.bevel_radius);
  shape.inner_corner_radius = shape.corner_radius;
  auto path = core::make_primitive_path(shape);
  if (p.kind == Kind::perforated) {
    core::PrimitiveIntent hole;
    const double radius = std::min(p.hole_radius, std::min(p.width, p.height) * .44);
    hole.kind = unsigned(p.variant) == 0 ? core::PrimitiveKind::circle : core::PrimitiveKind::polygon;
    hole.width = hole.height = radius * 2;
    hole.radius = radius;
    hole.point_count = unsigned(p.sides);
    hole.corner_radius = extrusion_outline_radius(hole, shape.corner_radius);
    const auto inner = core::make_primitive_path(hole);
    path.elements.insert(path.elements.end(), inner.elements.begin(), inner.elements.end());
    path.fill_rule = core::FillRule::even_odd;
  }
  solid.angle_limit = false;
  double tolerance = std::max(1e-7, std::max(path.bounds.width, path.bounds.height) /
      (p.segments * std::max(4., p.bevel_segments) * 4));
  const double twist = p.kind == Kind::star ? p.twist * pi / 180 / p.depth : 0;
  // A twisted fillet's last ring must stay around its cap tip. Axial clipping
  // cannot resolve this ring when its height is smaller than one axial slab:
  // the twist displacement otherwise overtakes the shrinking fillet radius.
  // Twist per unit depth times radius is unbounded across allowed values
  // (Radius 100000, Depth 0.1), so cap the rings to keep the mesh bounded.
  constexpr double kMaximumTwistedEdgeSegments = 128;
  const double twisted_segments = std::min(kMaximumTwistedEdgeSegments,
      std::ceil(pi * .5 * std::abs(twist) * p.radius));
  const auto edge_segments = unsigned(std::max(p.bevel_segments, twisted_segments));
  auto mesh = p.edges == core::Parametric3DEdge::fillet && solid.bevel_radius > 0
      ? rounded_extrusion(path, solid.depth, solid.bevel_radius, edge_segments, unsigned(p.segments))
      : p.edges == core::Parametric3DEdge::bevel && solid.bevel_radius > 0
          ? chamfered(path, solid, tolerance) : make_solid_mesh(path, solid, tolerance);
  if (std::abs(twist) > 1e-9) {
    mesh = axial_subdivision(mesh, p.depth, unsigned(std::max(p.segments, std::ceil(std::abs(p.twist) / 5))));
    for (auto& point : mesh.vertices) {
      const auto turned = rotate({point.x, point.y, point.z}, {0, 0, 1}, twist * point.z);
      point = {float(turned.x), float(turned.y), float(turned.z)};
    }
    // The source extrusion's normals are weighted normals of its triangulation,
    // rather than derivatives of an analytic profile. Recompute that same smooth
    // fan after deformation instead of transforming an approximate derivative.
    smooth_normals(mesh, core::SolidSmoothing::angle,
                   p.edges == core::Parametric3DEdge::fillet ? 180 : 40);
    orient_shading_fans(mesh);
  }
  append(builder, mesh, [](Vector point) { return point; },
         [](Vector, Vector normal) { return normal; });
}

}  // namespace

bool build_solids(Builder& builder, const core::Parametric3DIntent& p) {
  const unsigned edge_segments = unsigned(p.bevel_segments);
  if (p.kind == Kind::box || p.kind == Kind::slab) {
    rounded_box(builder, {p.width / 2, p.height / 2, (p.kind == Kind::slab ? p.thickness : p.depth) / 2},
                p.bevel_radius, edge_segments, p.edges);
    return true;
  }
  if (p.kind == Kind::platonic) {
    convex(builder, platonic(unsigned(p.variant), p.radius), p.bevel_radius, edge_segments, p.edges);
    return true;
  }
  if (p.kind == Kind::prism || p.kind == Kind::pyramid) {
    const double top = p.kind == Kind::pyramid ? p.top_radius : p.radius * std::max(.01, 1 - p.taper);
    convex(builder, prism(p.radius, top, p.height, unsigned(p.sides)), p.bevel_radius, edge_segments, p.edges);
    return true;
  }
  if (p.kind == Kind::wedge) {
    const double x = p.width / 2, y = p.height / 2, z = p.depth / 2;
    Polyhedron poly{{{-x, y, -z}, {x, y, -z}, {-x, -y, -z},
                     {-x, y, z}, {x, y, z}, {-x, -y, z}},
                    {{0, 1, 2}, {3, 5, 4}, {0, 3, 4, 1}, {0, 2, 5, 3}, {1, 4, 5, 2}}};
    for (auto& point : poly.vertices) point.x += p.taper * (point.y / p.height) * p.width * .25;
    convex(builder, poly, p.bevel_radius, edge_segments, p.edges);
    return true;
  }
  if (p.kind == Kind::star || p.kind == Kind::gear || p.kind == Kind::perforated || p.kind == Kind::arrow) {
    extruded(builder, p);
    return true;
  }
  if (p.kind == Kind::twisted || p.kind == Kind::wave) {
    if (p.kind == Kind::twisted) {
      const double rate = p.twist * pi / 180 / p.height;
      rounded_box(builder, {p.width / 2, p.height / 2, p.depth / 2}, p.bevel_radius,
          edge_segments, p.edges, std::max(8u, unsigned(p.segments / 2)),
          [&](Vector point) {
            const double scale = std::max(.01, 1 - p.taper * (point.y / p.height + .5));
            return rotate({point.x * scale, point.y, point.z * scale}, {0, 1, 0}, rate * point.y);
          }, [&](Vector point, Vector normal) {
            const double scale = std::max(.01, 1 - p.taper * (point.y / p.height + .5));
            const double slope = -p.taper / p.height;
            const auto n = rotate({normal.x / scale, 0, normal.z / scale}, {0, 1, 0}, rate * point.y);
            return Vector{n.x, normal.y - slope / scale * (point.x * normal.x + point.z * normal.z) -
                rate * (point.z * normal.x - point.x * normal.z), n.z};
          });
    } else {
      const double rate = 2 * pi * p.frequency / p.width, phase = p.phase * pi / 180;
      rounded_box(builder, {p.width / 2, p.height / 2, p.thickness / 2}, p.bevel_radius,
          edge_segments, p.edges, std::max(12u, unsigned(p.segments)),
          [&](Vector point) {
            point.z += p.amplitude * std::sin(rate * point.x + phase);
            return point;
          }, [&](Vector point, Vector normal) {
            return Vector{normal.x - p.amplitude * rate * std::cos(rate * point.x + phase) * normal.z,
                          normal.y, normal.z};
          });
    }
    return true;
  }
  if (p.kind == Kind::crystal) {
    auto poly = prism(p.radius, p.radius, p.height, unsigned(p.sides));
    poly.faces.resize(unsigned(p.sides));
    const auto bottom = unsigned(poly.vertices.size()), top = bottom + 1;
    poly.vertices.push_back({0, p.height / 2 + p.cap_height, 0});
    poly.vertices.push_back({0, -p.height / 2 - p.cap_height, 0});
    for (unsigned i = 0; i < unsigned(p.sides); ++i) {
      const unsigned next = (i + 1) % unsigned(p.sides);
      poly.faces.push_back({bottom, next, i});
      poly.faces.push_back({top, i + unsigned(p.sides), next + unsigned(p.sides)});
    }
    convex(builder, poly, p.bevel_radius, edge_segments, p.edges);
    return true;
  }
  return false;
}

}  // namespace vecto::solid::parametric
