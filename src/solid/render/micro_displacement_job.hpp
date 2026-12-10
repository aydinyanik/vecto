#pragma once
// One diced mesh's displacement job (shader-graph.md SG-007 "Dicing"): what the dicing and
// displacement code of micro_displacement.hpp reads and writes. Light enough for host code
// that only fills and launches it (gpu_displacement.cpp, cuda_wavefront.cpp).
#include "transport_scene.hpp"
#include "dicing.hpp"

#include <cstdint>

namespace vecto::solid {

struct MicroDisplacement {
  // Materials, textures and Material programs (only these members of the scene are read).
  TransportScene scene;
  // The instance that places World inputs, and its Material (an index into scene.materials).
  Instance instance;
  std::uint32_t material{};
  MeshView base;                 // the undiced mesh, its normals and surface attributes
  DicingView pattern;
  const float* triangle_steps{}; // per base triangle (dicing_triangle_steps)
  float scale{};                 // mesh-local units per unit of (D - midlevel)
  float midlevel{.5f};
  std::uint32_t vertex_count{};
  std::uint32_t triangle_count{};
  // Outputs: one position and normal per micro-vertex; three indices and a patch per
  // micro-triangle.
  Vec3* positions{};
  Vec3* normals{};
  Triangle* triangles{};
  std::uint32_t* triangle_patch{};
};

#if !defined(__CUDACC__)
// The Embree tracer's displacement: every micro-vertex of `job`, in parallel on the CPU. Defined
// in embree.cpp, the host unit that compiles the transport (micro_displacement.hpp).
void displace_micro_vertices(const MicroDisplacement& job);
#endif

} // namespace vecto::solid
