#pragma once
#include "vecto/core/gltf_frame.hpp"
#include "vecto/core/spatial.hpp"
namespace vecto::core {
// glTF metres/Y-up/-Z forward into native physical pixels/Y-down/+Z forward.
[[nodiscard]] SpatialMatrix gltf_source_to_spatial();
[[nodiscard]] bool gltf_scene_node(const GltfFrame&,std::size_t);
[[nodiscard]] SpatialMatrix gltf_node_placement(const GltfFrame&,std::size_t);
}
