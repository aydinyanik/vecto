#include "parametric_recipes.hpp"

#include <algorithm>
#include <cmath>

namespace vecto::solid::parametric {
namespace {
std::vector<double> samples(double half, double radius, unsigned edges, unsigned middle) {
  if (radius <= 0) {
    std::vector<double> result;
    for (unsigned i = 0; i <= middle; ++i) result.push_back(half * (2. * i / middle - 1));
    return result;
  }
  std::vector<double> result;
  for (unsigned i = 0; i < edges; ++i) result.push_back(-half + radius * i / edges);
  for (unsigned i = 0; i <= middle; ++i) result.push_back((half - radius) * (2. * i / middle - 1));
  for (unsigned i = 1; i <= edges; ++i) result.push_back(half - radius + radius * i / edges);
  return result;
}
}

void rounded_box(Builder& builder, Vector half, double requested, unsigned edge_segments,
    core::Parametric3DEdge mode, unsigned subdivisions,
    const std::function<Vector(Vector)>& deform,
    const std::function<Vector(Vector, Vector)>& deform_normal) {
  const double radius = mode == core::Parametric3DEdge::none ? 0
      : std::min({requested, half.x * .99, half.y * .99, half.z * .99});
  const auto edges = mode == core::Parametric3DEdge::bevel ? 1u : std::max(1u, edge_segments);
  const Vector inner{half.x - radius, half.y - radius, half.z - radius};
  const std::array limits{half.x, half.y, half.z};
  for (unsigned axis = 0; axis < 3; ++axis) {
    const unsigned u = (axis + 1) % 3, v = (axis + 2) % 3;
    const auto xs = samples(limits[u], radius, edges, subdivisions);
    const auto ys = samples(limits[v], radius, edges, subdivisions);
    for (const double sign : {-1., 1.}) {
      // Each face is one chart over its undeformed square grid, so the texture
      // follows rounding, twist and wave deformations.
      std::array<double, 3> outward{};
      outward[axis] = sign;
      const auto frame = plane_frame({outward[0], outward[1], outward[2]});
      const auto extent = [&](Vector direction) {
        return 2 * (std::abs(direction.x) * half.x + std::abs(direction.y) * half.y +
                    std::abs(direction.z) * half.z);
      };
      const double width = extent(frame.u), height = extent(frame.v);
      const auto repeats = uv_repeats(width, height);
      std::vector<Corner> grid;
      std::vector<Vector> originals;
      for (const double y : ys) for (const double x : xs) {
        std::array<double, 3> values{};
        values[axis] = limits[axis] * sign;
        values[u] = x;
        values[v] = y;
        const Vector flat{values[0], values[1], values[2]};
        const double image_u = (dot(flat, frame.u) / width + .5) * repeats[0];
        const double image_v = (dot(flat, frame.v) / height + .5) * repeats[1];
        Vector point{values[0], values[1], values[2]}, normal;
        if (radius > 0) {
          const Vector center{std::clamp(point.x, -inner.x, inner.x),
                              std::clamp(point.y, -inner.y, inner.y),
                              std::clamp(point.z, -inner.z, inner.z)};
          const auto delta = point - center;
          if (mode == core::Parametric3DEdge::bevel) {
            point = center + delta * (radius / (std::abs(delta.x) + std::abs(delta.y) + std::abs(delta.z)));
            normal = {delta.x == 0 ? 0. : std::copysign(1., delta.x),
                      delta.y == 0 ? 0. : std::copysign(1., delta.y),
                      delta.z == 0 ? 0. : std::copysign(1., delta.z)};
          } else {
            normal = unit(delta);
            point = center + normal * radius;
          }
        } else {
          std::array<double, 3> n{};
          n[axis] = sign;
          normal = {n[0], n[1], n[2]};
        }
        const auto placed = deform ? deform(point) : point;
        originals.push_back(point);
        grid.push_back(mapped(
            builder.vertex(placed, deform_normal ? deform_normal(point, normal) : normal), image_u, image_v));
      }
      for (std::size_t y = 0; y + 1 < ys.size(); ++y) {
        for (std::size_t x = 0; x + 1 < xs.size(); ++x) {
          const auto a = y * xs.size() + x, b = a + xs.size();
          if (mode == core::Parametric3DEdge::bevel && radius > 0) {
            const double mx = (xs[x] + xs[x + 1]) / 2, my = (ys[y] + ys[y + 1]) / 2;
            std::array<double, 3> components{};
            components[axis] = sign;
            if (std::abs(mx) > limits[u] - radius) components[u] = std::copysign(1., mx);
            if (std::abs(my) > limits[v] - radius) components[v] = std::copysign(1., my);
            const Vector normal{components[0], components[1], components[2]};
            const auto corner = [&](std::size_t index) {
              return builder.with_normal(grid[index], deform_normal ? deform_normal(originals[index], normal) : normal);
            };
            builder.quad(corner(a), corner(a + 1), corner(b + 1), corner(b));
          } else {
            builder.quad(grid[a], grid[a + 1], grid[b + 1], grid[b]);
          }
        }
      }
    }
  }
}

}  // namespace vecto::solid::parametric
