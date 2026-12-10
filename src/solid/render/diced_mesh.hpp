#pragma once
// A mesh diced for Displacement (shader-graph.md SG-007 "Dicing"), as the CUDA and Embree
// tracers see it. The diced MeshView holds the displaced micro-mesh: its vertices, micro-
// triangles and displaced vertex normals, so traversal, hit normals and positions need nothing
// else. Texture coordinates, tangents and vertex colors stay stuck to the base surface: a hit's
// micro-triangle names its patch, and the pattern (dicing.hpp) gives the base triangle and the
// barycentric position on it (surface_hit).
#include "scene.hpp"
#include "dicing.hpp"

namespace vecto::solid {

struct DicedMeshView {
  MeshView base;                         // the undiced mesh (texture coordinates, tangents, colors)
  DicingView pattern;                    // the plan's corners, sides, edges and patches
  const std::uint32_t* triangle_patch{}; // per micro-triangle: its patch
};

// Where a hit lies on the surface that texture coordinates come from: the hit itself on an
// ordinary mesh, the base triangle and its barycentric position on a diced one.
struct SurfaceHit {
  const MeshView* mesh{};
  Hit hit;
};

SOLID_DEVICE inline SurfaceHit surface_hit(const MeshView& mesh, Hit hit) {
  if (!mesh.diced) {
    return {&mesh, hit};
  }
  const DicedMeshView& diced = *mesh.diced;
  const DicingPatch& patch = diced.pattern.patches[diced.triangle_patch[hit.triangle]];
  const glm::vec3 base =
      hit_base_barycentric(patch, hit.triangle - patch.first_triangle, glm::vec2(hit.u, hit.v));
  hit.triangle = patch.triangle;
  hit.u = base.y;
  hit.v = base.z;
  return {&diced.base, hit};
}

}  // namespace vecto::solid
