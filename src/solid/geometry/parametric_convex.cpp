#include "parametric_surface.hpp"

#include <algorithm>
#include <cmath>
#include <set>

namespace vecto::solid::parametric {
namespace {

Vector face_normal(const Polyhedron& poly, const std::vector<unsigned>& face) {
  Vector center;
  for (const auto vertex : poly.vertices) center = center + vertex;
  center = center / double(poly.vertices.size());
  const auto a = poly.vertices[face[0]], b = poly.vertices[face[1]], c = poly.vertices[face[2]];
  auto normal = unit(cross(b - a, c - a));
  if (dot(a - center, normal) < 0) normal = normal * -1;
  return normal;
}

Polyhedron hull(std::vector<Vector> points) {
  Polyhedron result;
  result.vertices = std::move(points);
  const auto& v = result.vertices;
  std::set<std::vector<unsigned>> seen;
  const double epsilon = length(v.front()) * 1e-7;
  for (unsigned a = 0; a < v.size(); ++a) {
    for (unsigned b = a + 1; b < v.size(); ++b) {
      for (unsigned c = b + 1; c < v.size(); ++c) {
        const auto axis = cross(v[b] - v[a], v[c] - v[a]);
        if (length(axis) < epsilon) continue;
        auto normal = unit(axis);
        if (dot(normal, v[a]) < 0) normal = normal * -1;
        const double plane = dot(normal, v[a]);
        std::vector<unsigned> face;
        bool outside = false;
        for (unsigned i = 0; i < v.size(); ++i) {
          const double distance = dot(normal, v[i]) - plane;
          if (distance > epsilon) { outside = true; break; }
          if (std::abs(distance) <= epsilon) face.push_back(i);
        }
        if (outside || !seen.insert(face).second) continue;
        Vector center;
        for (const auto i : face) center = center + v[i];
        center = center / double(face.size());
        const auto u = unit(v[face.front()] - center), w = cross(normal, u);
        std::ranges::sort(face, [&](unsigned x, unsigned y) {
          return std::atan2(dot(v[x] - center, w), dot(v[x] - center, u)) <
                 std::atan2(dot(v[y] - center, w), dot(v[y] - center, u));
        });
        result.faces.push_back(std::move(face));
      }
    }
  }
  return result;
}

Vector inset_vertex(Vector point, std::span<const Vector> normals, double radius) {
  // Least-squares intersection of its incident inward-offset face planes.
  Vector rows[3], rhs;
  for (const auto n : normals) {
    rows[0] = rows[0] + n * n.x;
    rows[1] = rows[1] + n * n.y;
    rows[2] = rows[2] + n * n.z;
    rhs = rhs + n * radius;
  }
  const double determinant = dot(rows[0], cross(rows[1], rows[2]));
  if (std::abs(determinant) < 1e-12) return point;
  const auto delta = (cross(rows[1], rows[2]) * rhs.x + cross(rows[2], rows[0]) * rhs.y +
                      cross(rows[0], rows[1]) * rhs.z) / determinant;
  return point - delta;
}

void sphere_triangle(Builder& builder, Vector center, Vector a, Vector b, Vector c,
                     double radius, unsigned segments, bool rounded) {
  std::vector<std::vector<Corner>> rows;
  const auto flat_normal = unit(cross(b - a, c - a));
  for (unsigned i = 0; i <= segments; ++i) {
    std::vector<Corner> row;
    for (unsigned j = 0; j <= segments - i; ++j) {
      const auto direction = a * (double(segments - i - j) / segments) +
                             b * (double(i) / segments) + c * (double(j) / segments);
      const auto normal = rounded ? unit(direction) : flat_normal;
      row.push_back(builder.vertex(center + (rounded ? unit(direction) : direction) * radius, normal));
    }
    rows.push_back(std::move(row));
  }
  for (unsigned i = 0; i < segments; ++i) {
    for (unsigned j = 0; j < segments - i; ++j) {
      builder.triangle(rows[i][j], rows[i + 1][j], rows[i][j + 1]);
      if (j + 1 < segments - i)
        builder.triangle(rows[i][j + 1], rows[i + 1][j], rows[i + 1][j + 1]);
    }
  }
}

}  // namespace

Polyhedron platonic(unsigned variant, double radius) {
  std::vector<Vector> points;
  const double phi = (1 + std::sqrt(5.)) / 2;
  if (variant == 0) {
    points = {{1, 1, 1}, {-1, -1, 1}, {-1, 1, -1}, {1, -1, -1}};
  } else if (variant == 2) {
    points = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
  } else if (variant == 1 || variant == 3) {
    for (double x : {-1., 1.}) for (double y : {-1., 1.}) for (double z : {-1., 1.})
      points.push_back({x, y, z});
    if (variant == 3) {
      for (double a : {-1., 1.}) for (double b : {-1., 1.}) {
        points.push_back({0, a / phi, b * phi});
        points.push_back({a / phi, b * phi, 0});
        points.push_back({a * phi, 0, b / phi});
      }
    }
  } else {
    for (double a : {-1., 1.}) for (double b : {-1., 1.}) {
      points.push_back({0, a, b * phi});
      points.push_back({a, b * phi, 0});
      points.push_back({a * phi, 0, b});
    }
  }
  for (auto& point : points) point = unit(point) * radius;
  return hull(std::move(points));
}

void convex(Builder& builder, const Polyhedron& poly, double bevel, unsigned segments,
            core::Parametric3DEdge mode) {
  std::vector<Vector> normals;
  std::vector<std::vector<Vector>> incident(poly.vertices.size());
  std::map<std::pair<unsigned, unsigned>, std::vector<unsigned>> edges;
  double limit = bevel;
  Vector center;
  for (const auto point : poly.vertices) center = center + point;
  center = center / double(poly.vertices.size());
  for (unsigned f = 0; f < poly.faces.size(); ++f) {
    const auto& face = poly.faces[f];
    const auto normal = face_normal(poly, face);
    normals.push_back(normal);
    limit = std::min(limit, dot(normal, poly.vertices[face.front()] - center) * .45);
    for (unsigned i = 0; i < face.size(); ++i) {
      const auto a = face[i], b = face[(i + 1) % face.size()];
      incident[a].push_back(normal);
      edges[std::minmax(a, b)].push_back(f);
      limit = std::min(limit, length(poly.vertices[a] - poly.vertices[b]) * .24);
    }
  }
  const double radius = mode == core::Parametric3DEdge::none ? 0 : std::max(0., limit);
  std::vector<Vector> inner;
  for (unsigned i = 0; i < poly.vertices.size(); ++i)
    inner.push_back(inset_vertex(poly.vertices[i], incident[i], radius));
  for (unsigned f = 0; f < poly.faces.size(); ++f) {
    std::vector<Corner> face;
    for (const auto vertex : poly.faces[f])
      face.push_back(builder.vertex(inner[vertex] + normals[f] * radius, normals[f]));
    // One planar chart per face; bevel strips and corners take the box projection.
    builder.map_face(face, normals[f]);
    builder.polygon(face);
  }
  if (radius <= 0) return;
  const bool rounded = mode == core::Parametric3DEdge::fillet;
  const unsigned steps = rounded ? std::max(1u, segments) : 1;
  for (const auto& [edge, faces] : edges) {
    if (faces.size() != 2) continue;
    const auto a = normals[faces[0]], b = normals[faces[1]];
    std::vector<std::array<Corner, 2>> strip;
    for (unsigned i = 0; i <= steps; ++i) {
      const auto direction = a * (1 - double(i) / steps) + b * (double(i) / steps);
      const auto offset = (rounded ? unit(direction) : direction) * radius;
      const auto normal = rounded ? unit(direction) : unit(a + b);
      strip.push_back({builder.vertex(inner[edge.first] + offset, normal),
                       builder.vertex(inner[edge.second] + offset, normal)});
    }
    for (unsigned i = 0; i < steps; ++i)
      builder.quad(strip[i][0], strip[i][1], strip[i + 1][1], strip[i + 1][0]);
  }
  for (unsigned i = 0; i < inner.size(); ++i) {
    auto cone = incident[i];
    Vector middle;
    for (const auto n : cone) middle = middle + n;
    middle = unit(middle);
    const auto u = unit(cone.front() - middle * dot(cone.front(), middle));
    const auto v = cross(middle, u);
    std::ranges::sort(cone, [&](Vector a, Vector b) {
      return std::atan2(dot(a, v), dot(a, u)) < std::atan2(dot(b, v), dot(b, u));
    });
    if (rounded) {
      for (unsigned j = 0; j < cone.size(); ++j)
        sphere_triangle(builder, inner[i], cone[j], cone[(j + 1) % cone.size()], middle,
                        radius, steps, true);
    } else {
      for (unsigned j = 1; j + 1 < cone.size(); ++j)
        sphere_triangle(builder, inner[i], cone[0], cone[j], cone[j + 1], radius, 1, false);
    }
  }
}

}  // namespace vecto::solid::parametric
