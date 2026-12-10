#include "parametric_recipes.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <set>
#include <unordered_map>

namespace vecto::solid::parametric {
namespace {
using Kind = core::Parametric3DKind;
using Field = std::function<double(Vector)>;
constexpr double pi = std::numbers::pi;

double blend(double a, double b, double radius, core::Parametric3DEdge mode) {
  if (radius <= 0 || mode == core::Parametric3DEdge::none) return std::min(a, b);
  if (mode == core::Parametric3DEdge::bevel)
    return std::min({a, b, (a + b - radius) / std::sqrt(2.)});
  const double h = std::clamp(.5 + .5 * (b - a) / radius, 0., 1.);
  return b * (1 - h) + a * h - radius * h * (1 - h);
}

double intersection(double a, double b, double radius, core::Parametric3DEdge mode) {
  if (radius <= 0 || mode == core::Parametric3DEdge::none) return std::max(a, b);
  if (mode == core::Parametric3DEdge::bevel) return std::max({a, b, (a + b + radius) / std::sqrt(2.)});
  const double x = a + radius, y = b + radius;
  return std::hypot(std::max(x, 0.), std::max(y, 0.)) + std::min(std::max(x, y), 0.) - radius;
}

double capsule_distance(Vector p, Vector a, Vector b, double radius) {
  const auto axis = b - a;
  const double t = std::clamp(dot(p - a, axis) / std::max(1e-12, dot(axis, axis)), 0., 1.);
  return length(p - (a + axis * t)) - radius;
}

// Bounded implicit evaluation is used only for fused junctions and cut pipes.
// Globally shared lattice edges and field gradients give identical positions and
// normals on adjoining cells; marching tetrahedra avoids ambiguous cube faces.
void iso_surface(Builder& output, const Field& field, Vector half, unsigned resolution) {
  // Intermediate welded lattice surface; `output` adds the texture coordinates.
  Builder builder(std::max({half.x, half.y, half.z}), false);
  const unsigned n = std::clamp(resolution, 32u, 128u), side = n + 1;
  const double padding = 1.04;
  half = half * padding;
  const auto position = [&](unsigned x, unsigned y, unsigned z) {
    // Keep exact symmetry planes away from grid corners, where floating-point
    // zero crossings otherwise collapse whole fans of tetrahedra into slivers.
    return Vector{half.x * (2. * (x + .173) / n - 1), half.y * (2. * (y + .317) / n - 1),
                  half.z * (2. * (z + .419) / n - 1)};
  };
  const auto index = [=](unsigned x, unsigned y, unsigned z) { return (z * side + y) * side + x; };
  std::vector<double> values(std::size_t(side) * side * side);
  for (unsigned z = 0; z <= n; ++z) for (unsigned y = 0; y <= n; ++y) for (unsigned x = 0; x <= n; ++x)
    values[index(x, y, z)] = field(position(x, y, z));
  // Differentiate the cached lattice and interpolate its gradients at shared
  // crossings. Expensive union fields are evaluated exactly (n + 1)^3 times,
  // with no additional field walks for normals or the shading correction pass.
  const auto gradient = [&](unsigned id) {
    const unsigned x = id % side;
    const unsigned y = (id / side) % side;
    const unsigned z = id / (side * side);
    const unsigned x0 = x == 0 ? 0 : x - 1;
    const unsigned x1 = std::min(x + 1, n);
    const unsigned y0 = y == 0 ? 0 : y - 1;
    const unsigned y1 = std::min(y + 1, n);
    const unsigned z0 = z == 0 ? 0 : z - 1;
    const unsigned z1 = std::min(z + 1, n);
    return Vector{
        (values[index(x1, y, z)] - values[index(x0, y, z)]) * n / (2 * half.x * (x1 - x0)),
        (values[index(x, y1, z)] - values[index(x, y0, z)]) * n / (2 * half.y * (y1 - y0)),
        (values[index(x, y, z1)] - values[index(x, y, z0)]) * n / (2 * half.z * (z1 - z0))};
  };
  constexpr unsigned tetrahedra[6][4]{{0, 1, 3, 7}, {0, 3, 2, 7}, {0, 2, 6, 7},
                                     {0, 6, 4, 7}, {0, 4, 5, 7}, {0, 5, 1, 7}};
  struct Cut final { Corner vertex; Vector point; };
  std::unordered_map<std::uint64_t, Cut> crossings;
  std::vector<Vector> shading_normals;
  for (unsigned z = 0; z < n; ++z) for (unsigned y = 0; y < n; ++y) for (unsigned x = 0; x < n; ++x) {
    std::array<unsigned, 8> ids;
    std::array<Vector, 8> points;
    unsigned negative{};
    for (unsigned i = 0; i < 8; ++i) {
      const unsigned dx = i & 1, dy = (i >> 1) & 1, dz = (i >> 2) & 1;
      ids[i] = index(x + dx, y + dy, z + dz);
      points[i] = position(x + dx, y + dy, z + dz);
      negative += values[ids[i]] < 0;
    }
    if (negative == 0 || negative == 8) continue;
    const auto edge = [&](unsigned a, unsigned b) {
      if (ids[a] > ids[b]) std::swap(a, b);
      const std::uint64_t key = (std::uint64_t(ids[a]) << 32) | ids[b];
      if (const auto found = crossings.find(key); found != crossings.end()) return found->second;
      // Linear interpolation preserves the tetrahedron's oriented planar cut.
      // Independently projecting its corners onto a curved field can fold a
      // thin triangle, even when every edge intersection is individually exact.
      double t = std::clamp(values[ids[a]] / (values[ids[a]] - values[ids[b]]), 0., 1.);
      // Collapse cuts indistinguishable from a lattice corner consistently on
      // every incident tetrahedron. This removes sliver triangles at symmetries.
      if (t < 1e-4) t = 0;
      else if (t > 1 - 1e-4) t = 1;
      const auto p = points[a] * (1 - t) + points[b] * t;
      const auto shading = unit(gradient(ids[a]) * (1 - t) + gradient(ids[b]) * t);
      const Cut vertex{builder.vertex(p, shading), p};
      if (vertex.vertex.position == shading_normals.size()) {
        shading_normals.push_back(shading);
      }
      crossings.emplace(key, vertex);
      return vertex;
    };
    for (const auto& tetrahedron : tetrahedra) {
      std::vector<unsigned> inside, outside;
      for (const auto i : tetrahedron) (values[ids[i]] < 0 ? inside : outside).push_back(i);
      if (inside.empty() || outside.empty()) continue;
      Vector inside_center, outside_center;
      for (const auto i : inside) inside_center = inside_center + points[i];
      for (const auto i : outside) outside_center = outside_center + points[i];
      const auto outward = outside_center / double(outside.size()) - inside_center / double(inside.size());
      const auto emit = [&](Cut a, Cut b, Cut c) {
        if (dot(cross(b.point - a.point, c.point - a.point), outward) < 0) std::swap(b, c);
        builder.triangle(a.vertex, b.vertex, c.vertex, false);
      };
      if (inside.size() == 1 || outside.size() == 1) {
        if (outside.size() == 1) std::swap(inside, outside);
        emit(edge(inside[0], outside[0]), edge(inside[0], outside[1]), edge(inside[0], outside[2]));
      } else {
        const auto a = edge(inside[0], outside[0]), b = edge(inside[0], outside[1]);
        const auto c = edge(inside[1], outside[1]), d = edge(inside[1], outside[0]);
        emit(a, b, c);
        emit(a, c, d);
      }
    }
  }
  auto mesh = builder.finish();
  const auto vector = [](Vec3 p) { return Vector{p.x, p.y, p.z}; };
  std::vector<std::vector<Vector>> adjacent(mesh.vertices.size());
  for (const auto t : mesh.triangles) {
    const auto face = unit(cross(vector(mesh.vertices[t.b]) - vector(mesh.vertices[t.a]),
                                 vector(mesh.vertices[t.c]) - vector(mesh.vertices[t.a])));
    for (const auto corner : {t.a, t.b, t.c}) adjacent[corner].push_back(face);
  }
  std::vector<Corner> corners;
  corners.reserve(mesh.vertices.size());
  for (std::size_t i = 0; i < mesh.vertices.size(); ++i) {
    const auto point = vector(mesh.vertices[i]);
    // At a narrow fused junction, the interpolated field normal can leave the
    // hemisphere of a coarse triangle. Project it into the incident faces'
    // common hemisphere once per welded vertex, retaining seam-free shading.
    const auto shading = orient_normal(shading_normals[i], adjacent[i]);
    corners.push_back(output.vertex(point, shading));
  }
  for (const auto t : mesh.triangles) output.triangle(corners[t.a], corners[t.b], corners[t.c], false);
}

}  // namespace

void build_cluster(Builder& builder, const core::Parametric3DIntent& intent) {
  const auto p = core::parametric_3d_sampling_parameters(intent);
  double rounding = p.edges == core::Parametric3DEdge::none ? 0
      : std::min({p.bevel_radius, p.radius * .25, p.tube_radius * .75});
  if (p.kind == Kind::inflated || p.kind == Kind::flower)
    rounding = std::min({rounding, p.thickness * .25, p.depth * .25});
  Field field;
  const auto bounds = core::parametric_3d_half_extents(intent);
  Vector half{bounds[0], bounds[1], bounds[2]};
  if (p.kind == Kind::outline) {
    const auto curve = outline_curve(p);
    const unsigned steps = std::max(64u, unsigned(p.segments * 2));
    std::vector<std::pair<Vector, Vector>> edges;
    for (unsigned i = 0; i < steps; ++i) edges.emplace_back(curve(double(i) / steps), curve(double(i + 1) / steps));
    field = [edges = std::move(edges), p](Vector at) {
      double distance = std::numeric_limits<double>::max();
      for (const auto& [a, b] : edges)
        distance = std::min(distance, capsule_distance(at, a, b, p.tube_radius));
      return distance;
    };
  } else if (p.kind == Kind::wireframe) {
    auto poly = platonic(unsigned(p.variant), p.radius);
    std::set<std::pair<unsigned, unsigned>> unique;
    for (const auto& face : poly.faces) for (unsigned i = 0; i < face.size(); ++i)
      unique.insert(std::minmax(face[i], face[(i + 1) % face.size()]));
    std::vector<std::pair<Vector, Vector>> edges;
    for (const auto& [a, b] : unique) edges.emplace_back(poly.vertices[a], poly.vertices[b]);
    field = [edges = std::move(edges), p, rounding](Vector at) {
      double distance = std::numeric_limits<double>::max();
      for (const auto& [a, b] : edges)
        distance = blend(distance, capsule_distance(at, a, b, p.tube_radius), rounding, p.edges);
      return distance;
    };
  } else if (p.kind == Kind::orbital) {
    field = [=](Vector at) {
      double distance = std::numeric_limits<double>::max();
      for (unsigned i = 0; i < unsigned(p.count); ++i) {
        const double angle = pi * i / p.count + p.phase * pi / 180;
        const auto local = rotate(at, {1, 0, 0}, -angle);
        const double ring = std::hypot(std::hypot(local.x, local.y) - p.radius, local.z)
            - p.tube_radius;
        distance = blend(distance, ring, rounding, p.edges);
      }
      return distance;
    };
  } else if (p.kind == Kind::flower) {
    field = [=](Vector at) {
      const Vector radii{p.radius / 2, p.thickness / 2, p.depth / 2};
      double distance = std::numeric_limits<double>::max();
      for (unsigned i = 0; i < unsigned(p.count); ++i) {
        const double angle = 2 * pi * i / p.count + p.phase * pi / 180;
        const auto local = rotate(at, {0, 0, 1}, -angle) - Vector{radii.x, 0, 0};
        const double ellipsoid = (length({local.x / radii.x, local.y / radii.y, local.z / radii.z}) - 1)
            * std::min({radii.x, radii.y, radii.z});
        distance = blend(distance, ellipsoid, rounding, p.edges);
      }
      return distance;
    };
  } else if (p.kind == Kind::inflated) {
    const double radius = p.thickness / 2;
    field = [=](Vector at) {
      at.z *= radius / std::max(.05, p.depth / 2);
      double distance = std::numeric_limits<double>::max();
      for (unsigned i = 0; i < unsigned(p.count); ++i) {
        const double a = 2 * pi * i / p.count;
        const Vector end{(p.radius - radius) * std::cos(a), (p.radius - radius) * std::sin(a), 0};
        distance = blend(distance, capsule_distance(at, {}, end, radius), rounding, p.edges);
      }
      return distance;
    };
  } else if (p.kind == Kind::elbow) {
    const double outer = p.tube_radius;
    const double wall = p.thickness, middle = outer - wall / 2;
    const double start = p.start_angle * pi / 180, end = start + p.sweep_angle * pi / 180;
    field = [=](Vector at) {
      const double cross_section = std::hypot(std::hypot(at.x, at.y) - p.radius, at.z);
      const double shell = std::abs(cross_section - middle) - wall / 2;
      if (p.sweep_angle == 360) return shell;
      const double a = at.x * std::sin(start) - at.y * std::cos(start);
      const double b = -at.x * std::sin(end) + at.y * std::cos(end);
      const double cut = p.sweep_angle <= 180 ? std::max(a, b) : std::min(a, b);
      return intersection(shell, cut, std::min(rounding, wall * .45), p.edges);
    };
  } else if (p.kind == Kind::ribbed) {
    const double depth = std::min(p.rib_depth, p.radius * .8);
    const unsigned variant = unsigned(p.variant);
    field = [=](Vector at) {
      const double theta = std::atan2(at.z, at.x);
      const double phase = p.count * theta + p.phase * pi / 180 + p.twist * pi / 180 * at.y / p.height;
      const double ribs = depth * (.5 - .5 * std::cos(phase));
      if (variant == 0) {
        const double radial = std::hypot(at.x, at.z), distance = length(at);
        const double weight = distance > 0 ? radial * radial / (distance * distance) : 0;
        return distance - p.radius + ribs * weight;
      }
      if (variant == 1) {
        const double side = std::hypot(at.x, at.z) - p.radius + ribs;
        return intersection(side, std::abs(at.y) - p.height / 2,
                            std::min({rounding, p.radius * .2, p.height * .2}), p.edges);
      }
      const double minor = std::min(p.height / 4, p.radius * .4);
      return std::hypot(std::hypot(at.x, at.z) - (p.radius - minor), at.y) - minor + std::min(ribs, minor * .7);
    };
  } else {
    std::vector<Vector> centers;
    for (unsigned i = 0; i < unsigned(p.count); ++i) {
      const double a = 2 * pi * i / p.count + p.phase * pi / 180;
      centers.push_back({p.radius * std::cos(a), p.radius * std::sin(a), p.amplitude * std::sin(a * 2)});
    }
    field = [centers = std::move(centers), p, rounding](Vector at) {
      double distance = std::numeric_limits<double>::max();
      for (const auto center : centers)
        distance = blend(distance, length(at - center) - p.tube_radius, rounding, p.edges);
      return distance;
    };
  }
  iso_surface(builder, field, half, unsigned(p.segments));
}

}  // namespace vecto::solid::parametric
