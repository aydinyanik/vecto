#pragma once
// The meshes a Material graph's Wireframe node shades (docs/features/shader-graph.md 5.3) and
// their hidden edges (solid/geometry/mesh_wire_edges.hpp). Both renderers keep the edges with
// their copy of a mesh only while some Material reading Wireframe shades it.
#include "scene.hpp"
#include "vecto/core/shader_program_opcodes.hpp"

#include <cstddef>
#include <vector>

namespace vecto::solid {

// True when any segment of the Material's program reads SG_INPUT_WIREFRAME (the header's
// inputs mask of all segments).
[[nodiscard]] inline bool program_reads_wireframe(const std::vector<std::uint32_t>& words, const Material& material) {
  if (material.program == ~0u || material.program_words <= 3u ||
      std::size_t(material.program) + material.program_words > words.size()) {
    return false;
  }
  return (words[std::size_t(material.program) + 3u] & (1u << SG_INPUT_WIREFRAME)) != 0u;
}

// Per scene mesh: whether an instance shades it with a Material reading Wireframe.
[[nodiscard]] inline std::vector<bool> wireframe_meshes(const Scene& scene) {
  std::vector<bool> materials(scene.materials.size());
  for (std::size_t k = 0; k < scene.materials.size(); ++k) {
    materials[k] = program_reads_wireframe(scene.shader_words, scene.materials[k]);
  }
  std::vector<bool> meshes(scene.meshes.size());
  for (const auto& instance : scene.instances) {
    if (instance.material < materials.size() && materials[instance.material] && instance.mesh < meshes.size()) {
      meshes[instance.mesh] = true;
    }
  }
  return meshes;
}

inline MeshView with_hidden_edges(MeshView view, const std::vector<std::uint8_t>& edges) {
  view.hidden_edges = edges.empty() ? nullptr : edges.data();
  return view;
}

}  // namespace vecto::solid
