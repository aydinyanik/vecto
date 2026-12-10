#pragma once

// Material graphs built from other material descriptions (docs/features/shader-graph.md 4.6,
// 4.7). Both return ordinary authored graphs: once built, nothing links them to their origin
// except Reset to Imported, which builds the imported graph again.

#include "vecto/core/document_primitives.hpp"

#include <cstddef>
#include <optional>

namespace vecto::core {

class Document;
struct GltfSource;

// The graph of imported glTF material `material` of `source`, read from the reference Image
// `reference`: a Surface Output with the file's factors and settings, one Image Texture node
// per texture use (embedded texture, the file's UV set, KHR_texture_transform and sampler
// wrap), channel picks for the packed metallic/roughness and occlusion textures, a Normal Map
// node for the normal texture, and a multiply where the file has both a factor and a texture.
[[nodiscard]] NodeGraphTag imported_material_graph(const GltfSource& source, std::size_t material,
                                                   const Uuid& reference);

// The graph a 2D Material object gives a mesh it is dropped on: one Canvas Texture node per
// channel the object has (Base Color, Normal through a Normal Map node, Roughness, Metallic,
// AO, Emissive, Opacity) wired to the Surface Output, neutral values for the others. None when
// `material_object` is no Material object.
[[nodiscard]] std::optional<NodeGraphTag> material_object_graph(const Document& document,
                                                                const Uuid& material_object);

}  // namespace vecto::core
