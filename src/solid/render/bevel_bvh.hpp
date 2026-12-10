#pragma once
// The Bevel node's probe hierarchy (docs/features/shader-graph.md 5.4): a bounding volume
// hierarchy over one mesh's triangles in its local space, so a Bevel probe ray finds the shaded
// object's own surface without the scene's traversal (Cycles' local intersection). The CPU and
// NVIDIA renderers build it on the host for each mesh a Bevel node shades and both trace it with
// shader_bevel_probe.hpp.
#include "scene.hpp"
#include "vecto/core/shader_interpreter.hpp"
#include <cstdint>
#include <memory>
#include <vector>

namespace vecto::solid {
// Depth-first order. An interior node's left child follows it; `first` is its right child. A
// leaf (count > 0) holds BevelBvh::triangles[first, first + count).
struct BevelNode {
  float lower[3];
  std::uint32_t first;
  float upper[3];
  std::uint32_t count;
};
static_assert(sizeof(BevelNode) == 32);

struct BevelBvh {
  std::vector<BevelNode> nodes;
  std::vector<std::uint32_t> triangles;
};

// The deepest a BevelBvh goes; the traversal's stack holds this many entries.
inline constexpr unsigned kBevelMaxDepth = 48;

std::shared_ptr<const BevelBvh> build_bevel_bvh(const Mesh& mesh);

// Which of the scene's meshes an instance shades with a Material program that runs Bevel in its
// surface segment, by mesh index.
std::vector<bool> bevel_meshes(const Scene& scene);

// The view a tracer reads: `view` with the hierarchy's arrays (unchanged when `bvh` is null).
inline MeshView with_bevel(MeshView view, const BevelBvh* bvh) {
  if (bvh && !bvh->nodes.empty()) {
    view.bevel_nodes = bvh->nodes.data();
    view.bevel_triangles = bvh->triangles.data();
  }
  return view;
}

namespace test {
// The path tracer's Bevel normal (World, document directions) at a hit of `scene`, as the surface
// segment computes it for camera sample `sample` (shader_bevel_probe.hpp); the CPU renderer's
// probe hierarchy. `radius` in document units.
core::shader::ShaderValue probe_bevel(const Scene& scene, Hit hit, float radius, std::uint32_t samples,
                                      std::uint32_t sample);
}  // namespace test
}  // namespace vecto::solid
