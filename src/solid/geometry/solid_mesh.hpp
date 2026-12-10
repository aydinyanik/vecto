#pragma once
// Adapter-neutral solid mesh, also compiled by CUDA device code: keep it to plain
// standard types. Meshes are solid-local, in artboard pixels: X right, Y down (the
// source path's own coordinates), Z positive away from the default front viewer.
// Imported GLTF meshes retain source-local metres/Y-up; their instance placement
// explicitly converts into this artboard frame before the renderer-world mapping.
#include <cstdint>
#include <vector>

namespace vecto::solid {
struct Vec3 { float x, y, z; friend bool operator==(Vec3, Vec3) = default; };
struct Triangle { std::uint32_t a{}, b{}, c{}; friend bool operator==(Triangle, Triangle) = default; };
struct SurfaceVertex {
  float uv[2][2]{};
  float tangent[4]{1,0,0,1},color[4]{1,1,1,1};
  friend bool operator==(const SurfaceVertex&,const SurfaceVertex&)=default;
};
struct Mesh {
  std::vector<Vec3> vertices;
  std::vector<Triangle> triangles;
  std::vector<Vec3> normals{}; // Empty means geometric face normals.
  // Optional shading topology: preserve welded geometry while splitting creases.
  // Without these indices, normals are per geometric vertex.
  std::vector<Triangle> normal_triangles{};
  std::vector<SurfaceVertex> surface{}; // Optional per-vertex source UV/tangent/color.
  // Optional, one per triangle: bit k marks the edge from corner k to corner k + 1 as a
  // triangulation diagonal inside a polygon (a quad's diagonal, an n-gon's fan or cap
  // triangulation), which the Wireframe node's Hide Internal Edges omits. Generators that
  // know their polygons fill it; empty (or not one per triangle) means unknown, and
  // mesh_wire_edges.hpp derives the diagonals from the triangles.
  std::vector<std::uint8_t> hidden_edges{};
  friend bool operator==(const Mesh&, const Mesh&) = default;
};
} // namespace vecto::solid
