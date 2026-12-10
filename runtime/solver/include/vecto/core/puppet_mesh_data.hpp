#pragma once

#include "vecto/core/value_types.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace vecto::core {

// Where a point lies on a mesh: its triangle and barycentric weights.
struct PuppetMeshLocation final {
  std::uint32_t triangle{};
  std::array<double, 3> weights{};
};
// The nearest point of the mesh outline: boundary edge (a, b) at parameter t.
struct PuppetBoundaryPoint final {
  std::uint32_t a{}, b{};
  double t{};
  double distance{};
};

// Rest mesh of a Puppet's or Mesh binding's artwork in its own space. Vecto builds it
// (src/modifiers/puppet_mesh.hpp: a constrained Delaunay triangulation of the artwork's
// coverage, its outline following the artwork and its interior near-equilateral at the
// spacing the triangle count gives); the game reads it from the exported file.
// Disconnected islands are separate components.
struct PuppetMesh final {
  std::vector<Point> rest;
  std::vector<std::array<std::uint32_t, 3>> triangles;  // counter-clockwise (y-up sense)
  std::vector<std::array<std::uint32_t, 2>> boundary;   // outline edges
  std::vector<std::uint32_t> vertex_component;
  std::uint32_t components{};
  double spacing{};
  Rect bounds{};
  std::uint64_t fingerprint{};

  // The triangle holding p and p's barycentric weights in it. A point on an edge or vertex
  // that several triangles share goes to the lowest-index one (see the definition).
  [[nodiscard]] std::optional<PuppetMeshLocation> locate(Point p) const noexcept;
  // The nearest outline point; empty for a mesh without triangles.
  [[nodiscard]] std::optional<PuppetBoundaryPoint> nearest_boundary(Point p) const noexcept;
  // Calls visit(PuppetBoundaryPoint) once for each outline edge whose nearest point lies
  // within `outer` of p; `inner` is at most the nearest outline distance (cells closer hold no edge).
  template <class Visit>
  void boundary_near(Point p, double inner, double outer, Visit& visit) const noexcept {
    boundary_near(p, inner, outer, [](void* f, const PuppetBoundaryPoint& e) { (*static_cast<Visit*>(f))(e); }, &visit);
  }
  // Whether any triangle may overlap `r` (conservative: by the lookup grid).
  [[nodiscard]] bool touches(Rect r) const noexcept;
  [[nodiscard]] std::size_t bytes() const noexcept;
  // Builds the point and outline lookup grids and `bounds` from the rest points,
  // triangles and outline: call it once the mesh is filled in.
  void index();

private:
  double cell_{1};
  std::int32_t columns_{}, rows_{};
  std::vector<std::uint32_t> triangle_start_, triangle_cells_;
  std::vector<std::uint32_t> boundary_start_, boundary_cells_;
  [[nodiscard]] std::optional<std::array<std::int32_t, 2>> cell_of(Point p) const noexcept;
  void boundary_near(Point p, double inner, double outer, void (*call)(void*, const PuppetBoundaryPoint&),
                     void* context) const noexcept;
};

}  // namespace vecto::core
