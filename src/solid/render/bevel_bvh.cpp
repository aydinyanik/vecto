// The Bevel node's probe hierarchy (bevel_bvh.hpp). test::probe_bevel is in embree.cpp, the one
// translation unit that compiles the transport (OpenPBR defines non-inline functions).

#include "bevel_bvh.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

namespace vecto::solid {
namespace {

constexpr std::uint32_t kLeafTriangles = 4;

struct Builder {
  const Mesh& mesh;
  std::vector<std::array<float, 3>> centers;
  BevelBvh bvh;

  void bounds(std::uint32_t begin, std::uint32_t end, BevelNode& node) const {
    for (int axis = 0; axis < 3; ++axis) {
      node.lower[axis] = std::numeric_limits<float>::max();
      node.upper[axis] = -std::numeric_limits<float>::max();
    }
    for (auto k = begin; k < end; ++k) {
      const auto triangle = mesh.triangles[bvh.triangles[k]];
      for (const auto index : {triangle.a, triangle.b, triangle.c}) {
        const auto& p = mesh.vertices[index];
        const float values[3]{p.x, p.y, p.z};
        for (int axis = 0; axis < 3; ++axis) {
          node.lower[axis] = std::min(node.lower[axis], values[axis]);
          node.upper[axis] = std::max(node.upper[axis], values[axis]);
        }
      }
    }
  }

  // Median split on the widest axis of the triangle centres: depth stays below
  // log2(triangles / kLeafTriangles) + 1, far inside kBevelMaxDepth.
  void build(std::uint32_t begin, std::uint32_t end) {
    const auto index = std::uint32_t(bvh.nodes.size());
    bvh.nodes.push_back({});
    bounds(begin, end, bvh.nodes[index]);
    float low[3]{std::numeric_limits<float>::max(), std::numeric_limits<float>::max(),
                 std::numeric_limits<float>::max()};
    float high[3]{-low[0], -low[1], -low[2]};
    for (auto k = begin; k < end; ++k) {
      const auto& c = centers[bvh.triangles[k]];
      for (int axis = 0; axis < 3; ++axis) {
        low[axis] = std::min(low[axis], c[axis]);
        high[axis] = std::max(high[axis], c[axis]);
      }
    }
    int axis = 0;
    for (int candidate = 1; candidate < 3; ++candidate) {
      if (high[candidate] - low[candidate] > high[axis] - low[axis]) axis = candidate;
    }
    if (end - begin <= kLeafTriangles || !(high[axis] > low[axis])) {
      bvh.nodes[index].first = begin;
      bvh.nodes[index].count = end - begin;
      return;
    }
    const auto middle = begin + (end - begin) / 2;
    std::nth_element(bvh.triangles.begin() + begin, bvh.triangles.begin() + middle, bvh.triangles.begin() + end,
                     [&](std::uint32_t a, std::uint32_t b) { return centers[a][axis] < centers[b][axis]; });
    bvh.nodes[index].count = 0;
    build(begin, middle);
    bvh.nodes[index].first = std::uint32_t(bvh.nodes.size());
    build(middle, end);
  }
};

bool program_bevels(const Scene& scene, const Material& material) {
  if (material.program == ~0u || std::size_t(material.program) + material.program_words > scene.shader_words.size()) {
    return false;
  }
  const auto* words = scene.shader_words.data() + material.program;
  const auto record = SG_HEADER_WORDS + SG_SEGMENT_SURFACE * SG_SEGMENT_WORDS;
  if (material.program_words < SG_HEADER_WORDS + SG_SEGMENT_COUNT * SG_SEGMENT_WORDS) return false;
  const auto first = words[record];
  const auto count = words[record + 1];
  for (std::uint32_t k = 0; k < count; ++k) {
    const auto at = std::size_t(first) + std::size_t(k) * SG_INSTRUCTION_WORDS;
    if (at >= material.program_words) break;
    if ((words[at] & 0xffu) == SG_OP_BEVEL) return true;
  }
  return false;
}

}  // namespace

std::shared_ptr<const BevelBvh> build_bevel_bvh(const Mesh& mesh) {
  if (mesh.triangles.empty()) return nullptr;
  Builder builder{mesh, {}, {}};
  builder.centers.resize(mesh.triangles.size());
  builder.bvh.triangles.resize(mesh.triangles.size());
  for (std::uint32_t k = 0; k < mesh.triangles.size(); ++k) {
    const auto t = mesh.triangles[k];
    const auto& a = mesh.vertices[t.a];
    const auto& b = mesh.vertices[t.b];
    const auto& c = mesh.vertices[t.c];
    builder.centers[k] = {(a.x + b.x + c.x) / 3.f, (a.y + b.y + c.y) / 3.f, (a.z + b.z + c.z) / 3.f};
    builder.bvh.triangles[k] = k;
  }
  builder.bvh.nodes.reserve(2 * mesh.triangles.size() / kLeafTriangles + 1);
  builder.build(0, std::uint32_t(mesh.triangles.size()));
  return std::make_shared<const BevelBvh>(std::move(builder.bvh));
}

std::vector<bool> bevel_meshes(const Scene& scene) {
  std::vector<bool> materials(scene.materials.size());
  for (std::size_t k = 0; k < scene.materials.size(); ++k) materials[k] = program_bevels(scene, scene.materials[k]);
  std::vector<bool> meshes(scene.meshes.size());
  for (const auto& instance : scene.instances) {
    if (instance.material < materials.size() && materials[instance.material] && instance.mesh < meshes.size()) {
      meshes[instance.mesh] = true;
    }
  }
  return meshes;
}

}  // namespace vecto::solid
