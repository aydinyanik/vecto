#include "material_preview_mesh.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <numbers>
#include <string>

namespace vecto::ui::windows {

namespace {

using Vec = std::array<double, 3>;

constexpr double pi = std::numbers::pi;

Vec sub(const Vec& a, const Vec& b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
Vec cross(const Vec& a, const Vec& b) {
  return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
}
double dot(const Vec& a, const Vec& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }

// A point of a parametric patch at (u, v) in [0, 1]: its position, outward normal, the
// directions in which texture u (tangent) and texture v (down) grow, and the texture
// coordinates (v grows downward in the texture).
struct Sample final {
  Vec position, normal, tangent, down;
  std::array<double, 2> uv;
};
using Patch = std::function<Sample(double u, double v)>;

// Appends a `columns` x `rows` grid of `patch`. Each triangle faces along the patch normal and
// each tangent's handedness makes cross(normal, tangent) point toward growing texture v, as
// glTF expects.
void add_patch(core::GltfPrimitive& out, unsigned columns, unsigned rows, const Patch& patch) {
  const auto first = std::uint32_t(out.vertices.size());
  // Orientation from the patch's middle, away from poles where an edge can collapse.
  const auto middle = patch(.5, .5);
  const auto along_u = sub(patch(.5 + 1e-3, .5).position, middle.position);
  const auto along_v = sub(patch(.5, .5 + 1e-3).position, middle.position);
  const bool counter_clockwise = dot(cross(along_u, along_v), middle.normal) > 0;
  const double handedness = dot(cross(middle.normal, middle.tangent), middle.down) >= 0 ? 1 : -1;
  for (unsigned row = 0; row <= rows; ++row) {
    for (unsigned column = 0; column <= columns; ++column) {
      const auto sample = patch(double(column) / columns, double(row) / rows);
      core::GltfVertex vertex;
      for (unsigned axis = 0; axis < 3; ++axis) {
        vertex.position[axis] = float(sample.position[axis]);
        vertex.normal[axis] = float(sample.normal[axis]);
        vertex.tangent[axis] = float(sample.tangent[axis]);
      }
      vertex.tangent[3] = float(handedness);
      vertex.uv[0] = vertex.uv[1] = {float(sample.uv[0]), float(sample.uv[1])};
      out.vertices.push_back(vertex);
    }
  }
  for (unsigned row = 0; row < rows; ++row) {
    for (unsigned column = 0; column < columns; ++column) {
      const auto a = first + row * (columns + 1) + column;
      const auto b = a + columns + 1;
      if (counter_clockwise) {
        out.indices.insert(out.indices.end(), {a, a + 1, b, a + 1, b + 1, b});
      } else {
        out.indices.insert(out.indices.end(), {a, b, a + 1, a + 1, b, b + 1});
      }
    }
  }
}

// A flat 2 x 2 square around `centre` facing `normal`: texture u along `right`, v along `down`.
Patch face(Vec centre, Vec normal, Vec right, Vec down) {
  return [=](double u, double v) {
    Sample sample;
    for (unsigned axis = 0; axis < 3; ++axis)
      sample.position[axis] = centre[axis] + (2 * u - 1) * right[axis] + (2 * v - 1) * down[axis];
    sample.normal = normal;
    sample.tangent = right;
    sample.down = down;
    sample.uv = {u, v};
    return sample;
  };
}

Patch sphere() {
  return [](double u, double v) {
    const double around = u * 2 * pi, down = v * pi;
    Sample sample;
    sample.position = {std::sin(down) * std::cos(around), std::cos(down), std::sin(down) * std::sin(around)};
    sample.normal = sample.position;
    sample.tangent = {-std::sin(around), 0, std::cos(around)};
    sample.down = {std::cos(down) * std::cos(around), -std::sin(down), std::cos(down) * std::sin(around)};
    sample.uv = {u, v};
    return sample;
  };
}

Patch cylinder_side() {
  return [](double u, double v) {
    const double around = u * 2 * pi;
    Sample sample;
    sample.position = {std::cos(around), 1 - 2 * v, std::sin(around)};
    sample.normal = {std::cos(around), 0, std::sin(around)};
    sample.tangent = {-std::sin(around), 0, std::cos(around)};
    sample.down = {0, -1, 0};
    sample.uv = {u, v};
    return sample;
  };
}

// A cylinder cap: u runs around, v from the centre to the rim; the texture is projected
// straight down onto the cap (x right, z down for the top, z up for the bottom).
Patch cylinder_cap(bool top) {
  return [top](double u, double v) {
    const double around = u * 2 * pi;
    const double x = v * std::cos(around), z = v * std::sin(around);
    Sample sample;
    sample.position = {x, top ? 1. : -1., z};
    sample.normal = {0, top ? 1. : -1., 0};
    sample.tangent = {1, 0, 0};
    sample.down = {0, 0, top ? 1. : -1.};
    sample.uv = {(x + 1) / 2, top ? (z + 1) / 2 : (1 - z) / 2};
    return sample;
  };
}

}  // namespace

core::GltfPrimitive material_preview_primitive(MaterialPreviewMesh mesh, unsigned segments, unsigned rings,
                                               unsigned grid) {
  segments = std::max(segments, 3U);
  rings = std::max(rings, 2U);
  grid = std::max(grid, 1U);
  const auto cap_rings = std::max(grid / 2, 1U);
  core::GltfPrimitive out;
  out.material = 0;
  out.uv_sets = 3;  // a bit per set: UV0 and UV1
  out.has_tangents = true;
  out.bounds = {{-1, -1, -1}, {1, 1, 1}, true};
  switch (mesh) {
    case MaterialPreviewMesh::plane:
      out.bounds = {{-1, -1, 0}, {1, 1, 0}, true};
      add_patch(out, grid, grid, face({0, 0, 0}, {0, 0, 1}, {1, 0, 0}, {0, -1, 0}));
      break;
    case MaterialPreviewMesh::cube:
      add_patch(out, grid, grid, face({0, 0, 1}, {0, 0, 1}, {1, 0, 0}, {0, -1, 0}));
      add_patch(out, grid, grid, face({0, 0, -1}, {0, 0, -1}, {-1, 0, 0}, {0, -1, 0}));
      add_patch(out, grid, grid, face({1, 0, 0}, {1, 0, 0}, {0, 0, -1}, {0, -1, 0}));
      add_patch(out, grid, grid, face({-1, 0, 0}, {-1, 0, 0}, {0, 0, 1}, {0, -1, 0}));
      add_patch(out, grid, grid, face({0, 1, 0}, {0, 1, 0}, {1, 0, 0}, {0, 0, 1}));
      add_patch(out, grid, grid, face({0, -1, 0}, {0, -1, 0}, {1, 0, 0}, {0, 0, -1}));
      break;
    case MaterialPreviewMesh::sphere:
      add_patch(out, segments, rings, sphere());
      break;
    case MaterialPreviewMesh::cylinder:
      add_patch(out, segments, grid, cylinder_side());
      add_patch(out, segments, cap_rings, cylinder_cap(true));
      add_patch(out, segments, cap_rings, cylinder_cap(false));
      break;
  }
  return out;
}

std::shared_ptr<core::GltfSource> material_preview_source(MaterialPreviewMesh mesh, unsigned segments,
                                                          unsigned rings, unsigned grid) {
  auto source = std::make_shared<core::GltfSource>();
  source->fingerprint = "material-preview:" + std::to_string(int(mesh)) + ":" + std::to_string(segments) + ":" +
                        std::to_string(rings) + ":" + std::to_string(grid);
  source->materials.emplace_back();
  auto primitive = material_preview_primitive(mesh, segments, rings, grid);
  source->vertices = primitive.vertices.size();
  source->triangles = primitive.indices.size() / 3;
  source->meshes.push_back({"Material preview", {std::move(primitive)}, {}});
  core::GltfNode node;
  node.mesh = 0;
  source->nodes.push_back(node);
  source->scenes.push_back({"Preview", {0}});
  return source;
}

}  // namespace vecto::ui::windows
