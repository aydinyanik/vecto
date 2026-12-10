#include "solid/geometry/solid_geometry.hpp"
#include "solid/geometry/solid_smoothing.hpp"
#include "solid/geometry/mesh_wire_edges.hpp"
#include "vecto/core/evaluator.hpp"
#include "vecto/geometry/soft_body_mesh.hpp"
#include "geometry/constrained_delaunay.hpp"
#include <algorithm>
#include <cmath>
#include <map>
#include <stdexcept>

namespace vecto::solid {
Mesh extrude(const core::CanonicalPath& source, double depth, double tolerance, core::SolidDirection direction,
             core::SolidSmoothing smoothing, double smoothing_angle) {
  if (!std::isfinite(depth) || depth <= 0 || !std::isfinite(tolerance) || tolerance <= 0)
    throw std::runtime_error("Solid extrusion needs positive finite depth and tolerance");
  const auto normalized = core::normalize_canonical_fill(source);
  if (!normalized.path) throw std::runtime_error("Cannot normalize solid source fill");
  auto rings = geometry::flatten_collision_boundaries(*normalized.path, tolerance);
  std::vector<geometry::RegionRing> caps;
  if (!geometry::constrained_delaunay(rings, normalized.path->fill_rule, {}, caps) || caps.empty())
    throw std::runtime_error("Solid source requires a nonempty triangulatable filled region");
  // Built with +Y up and +Z toward the viewer, then mapped to the page frame.
  // Both centres the slab on the source plane; Forward rests its back on z = 0.
  const bool forward = direction == core::SolidDirection::forward;
  const float front = forward ? float(depth) : float(depth * .5);
  const float back = forward ? 0.f : -front;
  Mesh mesh;
  std::map<std::pair<double, double>, std::uint32_t> ids;
  auto vertex = [&](core::Point p) {
    const auto [it, added] = ids.emplace(std::pair{p.x, p.y}, std::uint32_t(mesh.vertices.size()));
    // Source +Y-down -> +Y-up; the front cap faces +Z.
    if (added) mesh.vertices.push_back({float(p.x), -float(p.y), front});
    return it->second;
  };
  using Edge = std::pair<std::uint32_t, std::uint32_t>;
  std::map<Edge, std::pair<Edge, int>> edges;
  for (const auto& t : caps) {
    auto a = vertex(t[0]), b = vertex(t[1]), c = vertex(t[2]);
    const auto p = mesh.vertices[a], q = mesh.vertices[b], r = mesh.vertices[c];
    if ((q.x-p.x)*(r.y-p.y)-(q.y-p.y)*(r.x-p.x) < 0) std::swap(b, c);
    mesh.triangles.push_back({a, b, c});
    for (auto edge : {Edge{a,b}, Edge{b,c}, Edge{c,a}}) {
      auto& entry = edges[std::minmax(edge.first, edge.second)];
      entry.first = edge;
      ++entry.second;
    }
  }
  const auto n = std::uint32_t(mesh.vertices.size());
  const auto top_count = mesh.triangles.size();
  for (std::uint32_t i = 0; i < n; ++i) {
    auto p = mesh.vertices[i]; p.z = back; mesh.vertices.push_back(p);
  }
  for (std::size_t i = 0; i < top_count; ++i) {
    const auto t = mesh.triangles[i]; mesh.triangles.push_back({t.c+n, t.b+n, t.a+n});
  }
  for (const auto& [key, entry] : edges) {
    (void)key;
    if (entry.second == 1) {
      const auto [a, b] = entry.first;
      mesh.triangles.push_back({b, a, a+n});
      mesh.triangles.push_back({b, a+n, b+n});
    } else if (entry.second != 2) throw std::runtime_error("Nonmanifold solid cap");
  }
  hide_slab_edges(mesh, top_count);
  smooth_normals(mesh,smoothing,smoothing_angle);
  to_page_frame(mesh);
  return mesh;
}
} // namespace vecto::solid
