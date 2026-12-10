#pragma once
// A Material object's channels on a mesh (docs/features/procedural-materials.md, section 9;
// shader-graph.md 4.7). Dropping a Material object on a mesh makes a document Material whose
// graph reads the object's channels through Canvas Texture nodes (material_object_graph).
// Each channel read is the existing live-artwork texture path with the channel's name: the
// evaluator captures the Material showing that channel (EvaluatedScene::material_channels)
// and the renderers draw the capture into the mesh texture.

#include "vecto/core/surface_material.hpp"

#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace vecto::core {

class Document;

// The channels a mesh reads (section 9). Height drives the generated Surface Output's
// Displacement (shader-graph.md SG-007). Roughness and Metallic share the packed
// metallic/roughness texture.
inline constexpr std::string_view kMaterialBaseColorChannel = "Base Color";
inline constexpr std::string_view kMaterialHeightChannel = "Height";
inline constexpr std::string_view kMaterialRoughnessChannel = "Roughness";
inline constexpr std::string_view kMaterialMetallicChannel = "Metallic";
inline constexpr std::string_view kMaterialAoChannel = "AO";
inline constexpr std::string_view kMaterialEmissiveChannel = "Emissive";

// Whether a material tag's link may name `id`: a document Material.
[[nodiscard]] bool material_link_target(const Document& document, const Uuid& id) noexcept;
// The capture key of a Material channel binding: its Material, channel and (packed slot)
// secondary channel.
[[nodiscard]] std::string material_channel_key(const Uuid& material, std::string_view channel,
                                               std::string_view secondary = {});

// The capture key of a Viewer capture: `material` showing what the Viewer of its graph tag
// `viewer_tag` shows (the 3D Preview panel's Viewer display, section 10).
[[nodiscard]] std::string material_viewer_key(const Uuid& material, const Uuid& viewer_tag);

// One capture the evaluated glTF frames of a scene (or the 3D Preview panel) ask for. A
// Viewer capture names `viewer` (a graph tag of the Material) and no channel.
struct MaterialChannelRequest final {
  std::string key;
  Uuid material;
  std::string channel, secondary;
  bool packed{};
  Uuid viewer{};
  friend bool operator==(const MaterialChannelRequest&, const MaterialChannelRequest&) = default;
};

// Appends the captures the Material channel texture slots of a program read, each key once.
void append_material_channel_requests(std::vector<MaterialChannelRequest>& requests,
                                      std::span<const ShaderTextureBinding> textures);

}  // namespace vecto::core
