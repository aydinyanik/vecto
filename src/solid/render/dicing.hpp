#pragma once
// Adaptive dicing pattern (shader-graph.md SG-007 "Dicing"), shared by the CUDA path tracer,
// the Embree tracer and Filament. dicing_plan.hpp builds these records on the CPU; the
// functions here turn them into micro-vertices and micro-triangles on either side.
//
// Global micro-vertex array, in this order:
//   [0, corner_count)                         corners: welded base vertices, then the midpoints
//                                             created by edge splits
//   [edge_point_offset, interior_point_offset) edge points, each edge's factor - 1 points
//                                             contiguous from DicingEdge::first_point
//   [interior_point_offset, total)            patch interior lattice points, contiguous per
//                                             patch from DicingPatch::first_interior
// Micro-triangles are contiguous per patch from DicingPatch::first_triangle.
//
// Memory: no per-micro-vertex record is stored. A renderer keeps what it computes per
// micro-vertex (for example a displaced position and normal) and, per micro-triangle, only
// its patch id (4 bytes); everything else is recomputed here from the patch record
// (sizeof(DicingPatch) = 92 bytes) and the edge records (sizeof(DicingEdge) = 60 bytes).
// describe_micro_vertex() costs one binary search over the edges or patches.
//
// A patch of interior level N is a uniform lattice of N * N micro-triangles over the
// patch's three corners. Lattice points on a patch edge snap to that edge's own factor e
// (round(t * e / N) / e), so both sides of a shared edge index the same edge points and the
// micro-mesh is crack-free. Snapping can collapse a border micro-triangle to zero area
// (two equal vertex ids); renderers may keep or drop such triangles.
#ifndef GLM_FORCE_CTOR_INIT // Normally a target-wide definition (cmake/solid.cmake).
#define GLM_FORCE_CTOR_INIT
#endif
#include <glm/glm.hpp>

#include <cstdint>

#ifndef SOLID_DEVICE
#if defined(__CUDACC__)
#define SOLID_DEVICE __device__
#else
#define SOLID_DEVICE
#endif
#endif

namespace vecto::solid {

inline constexpr std::uint32_t kDicingNoTriangle = 0xffffffffu;
inline constexpr std::uint32_t kDicingMaxFactor = 4096u;
// DicingEdge::local_edge of an edge created by a split inside one base triangle.
inline constexpr std::uint32_t kDicingInternalEdge = 3u;

// One base triangle that touches a corner or an edge, for averaging displacement
// directions across hard edges and UV seams. The point's barycentric in `triangle` is
// mix(start, end, t), where t is the point's position along its edge (0 for a corner,
// whose start equals end).
struct DicingSide {
  std::uint32_t triangle{kDicingNoTriangle};
  glm::vec3 start{0.0f};
  glm::vec3 end{0.0f};
};

// A corner: a welded base vertex or a split midpoint. Sides list one triangle per distinct
// base vertex index at the position (so a cube corner with three hard faces has three).
struct DicingCorner {
  std::uint32_t triangle{kDicingNoTriangle}; // canonical: lowest base triangle using it
  glm::vec3 barycentric{0.0f};               // in `triangle`
  std::uint32_t side_first{0};
  std::uint32_t side_count{0};
};

// An edge between two corners: a base edge, a part of a split base edge, or an edge a split
// created inside one base triangle. Its points are generated once and indexed by every patch
// that uses it, so they are bit-identical on both sides.
struct DicingEdge {
  std::uint32_t factor{1};         // segments, 1..kDicingMaxFactor
  std::uint32_t first_point{0};    // global id of the first of factor - 1 edge points
  std::uint32_t start_vertex{0};   // global corner ids; the edge runs start -> end
  std::uint32_t end_vertex{0};
  std::uint32_t triangle{0};       // canonical: lowest-index base triangle on the edge
  std::uint32_t local_edge{0};     // its local edge (corner k -> k + 1), or kDicingInternalEdge
  std::uint32_t second_triangle{kDicingNoTriangle}; // the other side, if any
  std::uint32_t side_first{0};
  std::uint32_t side_count{0};
  glm::vec3 start_barycentric{0.0f}; // end points in `triangle`
  glm::vec3 end_barycentric{0.0f};
};

// A patch: a base triangle, or a part of one after splits. Patch edge k runs from corner k
// to corner k + 1; bit k of reversed_mask is set when that runs against the edge's
// start -> end direction.
struct DicingPatch {
  std::uint32_t triangle{0};
  std::uint32_t level{1}; // interior level N = largest edge factor
  std::uint32_t edges[3]{0, 0, 0};
  std::uint32_t edge_factors[3]{1, 1, 1};
  std::uint32_t reversed_mask{0};
  std::uint32_t corners[3]{0, 0, 0}; // global corner ids
  std::uint32_t first_interior{0};   // global id of the first interior lattice point
  std::uint32_t first_triangle{0};   // global id of the first micro-triangle
  glm::vec3 corner_barycentrics[3]{glm::vec3(0.0f), glm::vec3(0.0f), glm::vec3(0.0f)};
};

// Borrowed device or host arrays of a plan (DicingPlan::view()). The owner of the arrays
// keeps them alive and unchanged while the view is used.
struct DicingView {
  const DicingCorner* corners{};
  const DicingSide* sides{};
  const DicingEdge* edges{};
  const DicingPatch* patches{};
  std::uint32_t corner_count{0};
  std::uint32_t edge_count{0};
  std::uint32_t patch_count{0};
  std::uint32_t edge_point_offset{0};
  std::uint32_t interior_point_offset{0};
};

enum class DicingVertexKind : std::uint32_t { corner = 0, edge = 1, interior = 2 };

// What the displacement kernel needs for one global micro-vertex: where it sits on the
// base mesh, and which base triangles to average its displacement direction over (none for
// an interior point: it uses `triangle` alone).
struct MicroVertexSource {
  DicingVertexKind kind{DicingVertexKind::interior};
  std::uint32_t owner{0};    // corner, edge or patch index
  std::uint32_t triangle{0}; // canonical base triangle
  glm::vec3 barycentric{0.0f};
  float side_t{0.0f};        // position along the edge for DicingSide
  std::uint32_t side_first{0};
  std::uint32_t side_count{0};
};

// The three lattice points (a, b) of a micro-triangle; see lattice_barycentric_local.
struct MicroTriangleLattice {
  glm::uvec2 points[3];
};

// Micro-vertices a patch owns: its interior lattice points.
SOLID_DEVICE inline std::uint32_t micro_vertex_count(const DicingPatch& patch) {
  const std::uint32_t n = patch.level;
  return n < 3u ? 0u : (n - 1u) * (n - 2u) / 2u;
}

SOLID_DEVICE inline std::uint32_t micro_triangle_count(const DicingPatch& patch) {
  return patch.level * patch.level;
}

// Lattice point (a, b), a + b <= N, has weights (N - a - b, a, b) / N on the patch corners.
// Patch edge 0 is b == 0, edge 1 is a + b == N, edge 2 is a == 0. Returns the edge and the
// lattice step along it (0..N, from corner k toward corner k + 1), or edge 3 for an
// interior point.
struct DicingLatticeEdge {
  std::uint32_t edge{3};
  std::uint32_t step{0};
};

SOLID_DEVICE inline DicingLatticeEdge dicing_lattice_edge(std::uint32_t n, glm::uvec2 point) {
  if (point.y == 0u) {
    return {0u, point.x};
  }
  if (point.x + point.y == n) {
    return {1u, point.y};
  }
  if (point.x == 0u) {
    return {2u, n - point.y};
  }
  return {3u, 0u};
}

// round(step * factor / level), halves rounded up.
SOLID_DEVICE inline std::uint32_t dicing_snap(std::uint32_t step, std::uint32_t factor,
                                              std::uint32_t level) {
  const std::uint64_t scaled = 2ull * step * factor + level;
  return static_cast<std::uint32_t>(scaled / (2ull * level));
}

// Global id of point `index` (0..factor) of an edge in its start -> end direction.
SOLID_DEVICE inline std::uint32_t dicing_edge_vertex(const DicingEdge& edge, std::uint32_t index) {
  if (index == 0u) {
    return edge.start_vertex;
  }
  if (index >= edge.factor) {
    return edge.end_vertex;
  }
  return edge.first_point + index - 1u;
}

// Position of interior lattice point (a, b) among the patch's interior points; rows b = 1..
// N - 2 hold N - 1 - b points each.
SOLID_DEVICE inline std::uint32_t dicing_interior_index(std::uint32_t n, glm::uvec2 point) {
  const std::uint32_t row = point.y - 1u;
  return row * (n - 1u) - row * (row + 1u) / 2u + point.x - 1u;
}

// Global micro-vertex id of a patch lattice point.
SOLID_DEVICE inline std::uint32_t lattice_vertex(const DicingView& view, const DicingPatch& patch,
                                                 glm::uvec2 point) {
  const std::uint32_t n = patch.level;
  const DicingLatticeEdge on = dicing_lattice_edge(n, point);
  if (on.edge == 3u) {
    return patch.first_interior + dicing_interior_index(n, point);
  }
  const DicingEdge& edge = view.edges[patch.edges[on.edge]];
  const std::uint32_t factor = patch.edge_factors[on.edge];
  std::uint32_t index = dicing_snap(on.step, factor, n);
  if ((patch.reversed_mask >> on.edge) & 1u) {
    index = factor - index;
  }
  return dicing_edge_vertex(edge, index);
}

// Barycentric of a lattice point in the patch's base triangle, with edge snapping. It is
// the same base-surface point as the micro-vertex lattice_vertex() names.
SOLID_DEVICE inline glm::vec3 lattice_barycentric_local(const DicingPatch& patch, glm::uvec2 point) {
  const std::uint32_t n = patch.level;
  const DicingLatticeEdge on = dicing_lattice_edge(n, point);
  if (on.edge == 3u) {
    const float inverse = 1.0f / static_cast<float>(n);
    const float a = static_cast<float>(point.x) * inverse;
    const float b = static_cast<float>(point.y) * inverse;
    return patch.corner_barycentrics[0] * (1.0f - a - b) + patch.corner_barycentrics[1] * a +
           patch.corner_barycentrics[2] * b;
  }
  const std::uint32_t factor = patch.edge_factors[on.edge];
  const std::uint32_t index = dicing_snap(on.step, factor, n);
  const glm::vec3 from = patch.corner_barycentrics[on.edge];
  const glm::vec3 to = patch.corner_barycentrics[(on.edge + 1u) % 3u];
  if (index == 0u) {
    return from;
  }
  if (index == factor) {
    return to;
  }
  const float t = static_cast<float>(index) / static_cast<float>(factor);
  return from + (to - from) * t;
}

// Lattice points of micro-triangle `local_index` (0..N*N-1). Row b holds N - b upward
// triangles and N - b - 1 downward ones, interleaved; both wind like the patch corners.
SOLID_DEVICE inline MicroTriangleLattice micro_triangle_lattice(const DicingPatch& patch,
                                                                std::uint32_t local_index) {
  const std::uint32_t n = patch.level;
  // Row b starts at b * (2N - b); take b = floor(N - sqrt(N^2 - L)) and correct rounding.
  const float root = glm::sqrt(static_cast<float>(n * n - local_index));
  std::uint32_t row = static_cast<std::uint32_t>(glm::max(static_cast<float>(n) - root, 0.0f));
  while (row > 0u && row * (2u * n - row) > local_index) {
    --row;
  }
  while (row + 1u < n && (row + 1u) * (2u * n - row - 1u) <= local_index) {
    ++row;
  }
  const std::uint32_t in_row = local_index - row * (2u * n - row);
  const std::uint32_t column = in_row / 2u;
  MicroTriangleLattice lattice{};
  if ((in_row & 1u) == 0u) {
    lattice.points[0] = glm::uvec2(column, row);
    lattice.points[1] = glm::uvec2(column + 1u, row);
    lattice.points[2] = glm::uvec2(column, row + 1u);
  } else {
    lattice.points[0] = glm::uvec2(column + 1u, row);
    lattice.points[1] = glm::uvec2(column + 1u, row + 1u);
    lattice.points[2] = glm::uvec2(column, row + 1u);
  }
  return lattice;
}

// Global micro-vertex ids of a micro-triangle.
SOLID_DEVICE inline glm::uvec3 micro_triangle(const DicingView& view, const DicingPatch& patch,
                                              std::uint32_t local_index) {
  const MicroTriangleLattice lattice = micro_triangle_lattice(patch, local_index);
  return glm::uvec3(lattice_vertex(view, patch, lattice.points[0]),
                    lattice_vertex(view, patch, lattice.points[1]),
                    lattice_vertex(view, patch, lattice.points[2]));
}

// Base-triangle barycentric of a hit on micro-triangle `local_index` of `patch`, where the
// hit is (1 - u - v) * v0 + u * v1 + v * v2 (OptiX/Embree convention).
SOLID_DEVICE inline glm::vec3 hit_base_barycentric(const DicingPatch& patch, std::uint32_t local_index,
                                                   glm::vec2 hit) {
  const MicroTriangleLattice lattice = micro_triangle_lattice(patch, local_index);
  return lattice_barycentric_local(patch, lattice.points[0]) * (1.0f - hit.x - hit.y) +
         lattice_barycentric_local(patch, lattice.points[1]) * hit.x +
         lattice_barycentric_local(patch, lattice.points[2]) * hit.y;
}

// Interior lattice point (a, b) of a patch from its index among the patch's interior points.
SOLID_DEVICE inline glm::uvec2 dicing_interior_point(std::uint32_t n, std::uint32_t index) {
  std::uint32_t low = 1u;
  std::uint32_t high = n - 2u;
  while (low < high) { // last row whose first index is <= index
    const std::uint32_t middle = (low + high + 1u) / 2u;
    if (dicing_interior_index(n, glm::uvec2(1u, middle)) <= index) {
      low = middle;
    } else {
      high = middle - 1u;
    }
  }
  const std::uint32_t first = dicing_interior_index(n, glm::uvec2(1u, low));
  return glm::uvec2(index - first + 1u, low);
}

// Describes any global micro-vertex id below the plan's micro-vertex count.
SOLID_DEVICE inline MicroVertexSource describe_micro_vertex(const DicingView& view, std::uint32_t id) {
  MicroVertexSource source{};
  if (id < view.edge_point_offset) {
    const DicingCorner& corner = view.corners[id];
    source.kind = DicingVertexKind::corner;
    source.owner = id;
    source.triangle = corner.triangle;
    source.barycentric = corner.barycentric;
    source.side_first = corner.side_first;
    source.side_count = corner.side_count;
    return source;
  }
  if (id < view.interior_point_offset) {
    std::uint32_t low = 0u;
    std::uint32_t high = view.edge_count - 1u;
    while (low < high) { // last edge whose first point is <= id
      const std::uint32_t middle = (low + high + 1u) / 2u;
      if (view.edges[middle].first_point <= id) {
        low = middle;
      } else {
        high = middle - 1u;
      }
    }
    const DicingEdge& edge = view.edges[low];
    const float t = static_cast<float>(id - edge.first_point + 1u) / static_cast<float>(edge.factor);
    source.kind = DicingVertexKind::edge;
    source.owner = low;
    source.triangle = edge.triangle;
    source.barycentric = edge.start_barycentric + (edge.end_barycentric - edge.start_barycentric) * t;
    source.side_t = t;
    source.side_first = edge.side_first;
    source.side_count = edge.side_count;
    return source;
  }
  std::uint32_t low = 0u;
  std::uint32_t high = view.patch_count - 1u;
  while (low < high) { // last patch whose first interior point is <= id
    const std::uint32_t middle = (low + high + 1u) / 2u;
    if (view.patches[middle].first_interior <= id) {
      low = middle;
    } else {
      high = middle - 1u;
    }
  }
  const DicingPatch& patch = view.patches[low];
  const glm::uvec2 point = dicing_interior_point(patch.level, id - patch.first_interior);
  source.kind = DicingVertexKind::interior;
  source.owner = low;
  source.triangle = patch.triangle;
  source.barycentric = lattice_barycentric_local(patch, point);
  return source;
}

// Barycentric of a micro-vertex in one of its sides' triangles.
SOLID_DEVICE inline glm::vec3 dicing_side_barycentric(const DicingSide& side, float t) {
  return side.start + (side.end - side.start) * t;
}

} // namespace vecto::solid
