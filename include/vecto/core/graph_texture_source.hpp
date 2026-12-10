#pragma once

// The source a Material graph texture node reads (docs/features/shader-graph.md 5.5). Chosen
// by a command, never keyed: a document Image or a texture embedded in an imported glTF file
// (Image Texture), or a live artboard, a group with its captured rectangle, or one channel of
// a 2D Material object (Canvas Texture).

#include "vecto/core/document_value_types.hpp"

#include <cstdint>
#include <string>

namespace vecto::core {

enum class GraphTextureSourceKind : std::uint8_t { none, image, artboard, group, material_channel, imported };

struct GraphTextureSource final {
    GraphTextureSourceKind kind{GraphTextureSourceKind::none};
    // The Image, Artboard, Group or 2D Material object; for `imported`, the glTF reference
    // Image whose file embeds the texture.
    Uuid target;
    // `imported`: the texture's index in that file (GltfSource::textures).
    std::uint32_t texture{};
    // Group: the captured rectangle in the group's space, set on assignment and Refresh Bounds.
    Rect bounds{};
    // Material object: the channel name (material_object_surface.hpp), for example "Roughness".
    std::string channel;
    friend bool operator==(const GraphTextureSource&, const GraphTextureSource&) = default;
};

}  // namespace vecto::core
