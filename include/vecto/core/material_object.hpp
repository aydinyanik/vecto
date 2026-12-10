#pragma once
// The Material object (docs/features/procedural-materials.md, section 8): a primitive of kind
// `material` that covers its artboard like a Background and carries a Node Graph tag whose
// Image Outputs are its channels. One Material per artboard.

#include "vecto/core/graph_image_outputs.hpp"
#include "vecto/core/normal_map.hpp"

#include <array>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>

namespace vecto::core {

class Document;

// One default channel of a new Material: its Image Output name, Interpretation and the
// constant that feeds it (drawn by a Rasterize node with a Solid fill of this color).
struct MaterialChannelDefault final {
  std::string_view name;
  ImageOutputInterpretation interpretation{};
  double red{}, green{}, blue{};  // sRGB-encoded, as the Solid fill stores it
  // Data RGB (MAT-005e): three numbers. The constant's Rasterize draws Color, which the Data
  // RGB output reads through its encoded channels.
  bool rgb{};
};

// The PBR set, Base Color first (the Main output). Data channels hold the value they show
// (50 % grey = 0.5). Normal is a Data RGB channel holding the flat normal (0.5, 0.5, 1).
inline constexpr std::array<MaterialChannelDefault, 6> kMaterialChannels{{
    {"Base Color", ImageOutputInterpretation::color, 0.5, 0.5, 0.5},
    {"Height", ImageOutputInterpretation::data, 0.5, 0.5, 0.5},
    {"Normal", ImageOutputInterpretation::data, 0.5, 0.5, 1.0, true},
    {"Roughness", ImageOutputInterpretation::data, 0.5, 0.5, 0.5},
    {"Metallic", ImageOutputInterpretation::data, 0.0, 0.0, 0.0},
    {"AO", ImageOutputInterpretation::data, 1.0, 1.0, 1.0},
}};

// Channels offered by the channel list's Add Channel (section 8): black Emissive, opaque Opacity.
inline constexpr std::array<MaterialChannelDefault, 2> kMaterialExtraChannels{{
    {"Emissive", ImageOutputInterpretation::color, 0.0, 0.0, 0.0},
    {"Opacity", ImageOutputInterpretation::data, 1.0, 1.0, 1.0},
}};
// A custom channel from Add Channel: a Data channel holding 0.5.
inline constexpr MaterialChannelDefault kMaterialCustomChannel{"Channel", ImageOutputInterpretation::data, 0.5, 0.5, 0.5};
// The channel whose list row shows the normal-map convention.
inline constexpr std::string_view kMaterialNormalChannel = "Normal";

// Output Size choices (MAT-013): texture pixels on the artboard's longer side.
inline constexpr std::array<std::uint32_t, 6> kMaterialOutputSizes{256, 512, 1024, 2048, 4096, 8192};
inline constexpr std::uint32_t kMaterialDefaultOutputSize = 2048;
[[nodiscard]] constexpr bool valid_material_output_size(std::uint32_t size) noexcept {
  for (const auto choice : kMaterialOutputSizes)
    if (choice == size) return true;
  return false;
}
// The texture a Material of `output_size` renders on a `width` × `height` artboard: the
// longer side is `output_size`, the shorter follows the artboard's aspect (whole pixels,
// at least 1). Zero for an empty artboard.
struct MaterialTextureExtent final {
  std::uint32_t width{}, height{};
  double scale{};  // texture pixels per document unit
  friend bool operator==(const MaterialTextureExtent&, const MaterialTextureExtent&) = default;
};
[[nodiscard]] MaterialTextureExtent material_texture_extent(double width, double height,
                                                            std::uint32_t output_size) noexcept;

// Preview Size choices (MAT-013): the largest texture the canvas, the 3D Preview and
// material tags draw a Material at, so a large Output Size stays within GPU memory while
// editing. 0 means the full Output Size. Rendering to files always uses Output Size.
inline constexpr std::uint32_t kMaterialPreviewOutputSize = 0;
inline constexpr std::array<std::uint32_t, 4> kMaterialPreviewSizes{1024, 2048, 4096, kMaterialPreviewOutputSize};
inline constexpr std::uint32_t kMaterialDefaultPreviewSize = 4096;
[[nodiscard]] constexpr bool valid_material_preview_size(std::uint32_t size) noexcept {
  for (const auto choice : kMaterialPreviewSizes)
    if (choice == size) return true;
  return false;
}
// The texture size a Material of `output_size` is previewed at under `preview_size`.
[[nodiscard]] constexpr std::uint32_t material_preview_texture_size(std::uint32_t output_size,
                                                                    std::uint32_t preview_size) noexcept {
  if (preview_size == kMaterialPreviewOutputSize || preview_size > output_size) return output_size;
  return preview_size;
}

// Displacement Scale and Midlevel (shader-graph.md SG-007, 4.7): the generated Surface
// Output's settings of the same names. Scale is in document units; the ranges match the
// Surface Output's (node_graph_shader.cpp).
inline constexpr double kMaterialDefaultDisplacementScale = 10.0;
inline constexpr double kMaterialMaximumDisplacementScale = 10000.0;
inline constexpr double kMaterialDefaultDisplacementMidlevel = 0.5;
[[nodiscard]] constexpr bool valid_material_displacement(double scale, double midlevel) noexcept {
  // Comparisons are false for NaN, so non-finite values fail too.
  return scale >= 0.0 && scale <= kMaterialMaximumDisplacementScale && midlevel >= 0.0 && midlevel <= 1.0;
}

// Whether `object` is a Material.
[[nodiscard]] bool is_material(const Document& document, const Uuid& object) noexcept;

// The graph holding a Material's channels: its first Node Graph tag with an Image Output, else
// its first Node Graph tag; null when it has none.
[[nodiscard]] const NodeGraphTag* material_channel_graph(const Document& document, const Uuid& material) noexcept;

// The normal-map convention of an Image Output (section 8: for Normal, OpenGL or DirectX).
// Stored in the node's `boolean_values[2]` (set: DirectX); structure, not animated.
[[nodiscard]] NormalMapConvention image_output_normal_convention(const PropertyGraphNode& node) noexcept;
void set_image_output_normal_convention(PropertyGraphNode& node, NormalMapConvention value) noexcept;

// Adds a channel to a Material's channel graph: a Rasterize node with a Solid fill of
// `constant` drawing the Material's own geometry (its Object Properties read, added when the
// graph has none) into a new Image Output named `name` (made unique) with `constant`'s
// Interpretation, below the graph's last output. Returns the Image Output's id, empty when the
// graph cannot take it.
[[nodiscard]] Uuid add_material_channel(NodeGraphTag& graph, const MaterialChannelDefault& constant);
// The preset of a channel name (a default or an Add Channel channel), else the custom channel
// renamed to `name`.
[[nodiscard]] MaterialChannelDefault material_channel_preset(std::string_view name) noexcept;
// Moves Image Output `node` to place `index` among the graph's Image Outputs (the channel
// order: Channel Picker, channel list). Other nodes keep their order. False when `node` is no
// Image Output of the graph or `index` is past the last output.
[[nodiscard]] bool move_image_output(NodeGraphTag& graph, const Uuid& node, std::size_t index);

// The Material on artboard `artboard` (at any depth), or none.
[[nodiscard]] std::optional<Uuid> artboard_material(const Document& document, const Uuid& artboard);

// Attaches the default Material graph to `material`: one Object Properties read of the
// Material's own geometry (its artboard rectangle), and per default channel a Rasterize node
// with a Solid fill feeding a named Image Output. Returns false when nothing was attached.
[[nodiscard]] bool attach_material_graph(Document& document, const Uuid& material);

// The refusal when `after` puts a second Material on an artboard that `before` did not have
// (create, move, duplicate, paste); empty when every artboard keeps at most its Materials.
// The message names the artboard's existing Material.
[[nodiscard]] std::string material_placement_refusal(const Document& before, const Document& after);

}  // namespace vecto::core
