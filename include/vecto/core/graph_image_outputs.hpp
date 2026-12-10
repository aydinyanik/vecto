#pragma once
// Named Image Outputs of object node graphs (docs/features/procedural-materials.md, section 5).
// An Image Output node (`fx_output`) is one output: its node name is the output's name, unique
// in its graph, `integer` its Interpretation and `boolean_values[0]` whether it is the graph's
// Main output. Outputs stack across an object's enabled graph tags like Geometry Output: a
// higher tag's output replaces a lower one of the same name.

#include "vecto/core/document_primitives.hpp"
#include "vecto/core/document_value_types.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>
#include "vecto/core/property_graph_node_kind.hpp"

namespace vecto::core {

class Document;

// Color outputs are color managed; Data outputs keep their encoded values (50 % grey = 0.5).
enum class ImageOutputInterpretation : std::uint8_t { color, data };

inline constexpr std::string_view kDefaultImageOutputName = "Image Output";

[[nodiscard]] constexpr std::string_view image_output_interpretation_name(ImageOutputInterpretation value) noexcept {
  return value == ImageOutputInterpretation::data ? "data" : "color";
}
[[nodiscard]] std::optional<ImageOutputInterpretation> parse_image_output_interpretation(std::string_view text) noexcept;

// The name of Image Output `node`: its node name, or the default name when it has none.
[[nodiscard]] std::string image_output_name(const PropertyGraphNode& node);
[[nodiscard]] ImageOutputInterpretation image_output_interpretation(const PropertyGraphNode& node) noexcept;

// The storage of a Data Image Output's kept result (section 14.3): one channel at 16 bits
// (default) or 8 bits. Stored in the node's `boolean_values[1]` (set: 8-bit); structure, not
// animated. Color outputs ignore it.
enum class ImageOutputPrecision : std::uint8_t { bits16, bits8 };
[[nodiscard]] ImageOutputPrecision image_output_precision(const PropertyGraphNode& node) noexcept;
[[nodiscard]] constexpr int image_output_precision_bits(ImageOutputPrecision value) noexcept {
  return value == ImageOutputPrecision::bits8 ? 8 : 16;
}
void set_image_output_precision(PropertyGraphNode& node, ImageOutputPrecision value) noexcept;

// A Data output's channels (MAT-005e): one grey number (default), or three numbers kept as RGB
// with no luminance conversion and no color transform (a normal map). RGB is the Interpretation
// "Data RGB", stored as `integer` 2; image_output_interpretation() reads it as Data. Its kept
// result keeps the four working channels (half floats, alpha 1); Precision applies to grey only.
inline constexpr std::int64_t kImageOutputDataRgb = 2;
[[nodiscard]] bool image_output_rgb(const PropertyGraphNode& node) noexcept;
// The Interpretation's file and bridge name: "color", "data" or "data_rgb".
[[nodiscard]] std::string_view image_output_mode_name(const PropertyGraphNode& node) noexcept;
// The `integer` of an Interpretation name ("color" 0, "data" 1, "data_rgb" 2), or none.
[[nodiscard]] std::optional<std::int64_t> parse_image_output_mode(std::string_view text) noexcept;

// Image sources declare whether they draw a Color or a Data image (section 14.2): Rasterize
// (`fx_rasterize`) and Object Image (an `fx_stage` node whose member is an Object Image; callers
// with the member check its type). Stored in the node's `integer`; structure, not animated.
[[nodiscard]] constexpr bool image_source_node_kind(PropertyGraphNodeKind kind) noexcept {
  return kind == PropertyGraphNodeKind::fx_rasterize || kind == PropertyGraphNodeKind::fx_stage;
}
[[nodiscard]] ImageOutputInterpretation image_source_interpretation(const PropertyGraphNode& node) noexcept;

// `graph`'s Main output: the Image Output marked Main, else its first Image Output; null when
// the graph has none.
[[nodiscard]] const PropertyGraphNode* graph_main_image_output(const NodeGraphTag& graph) noexcept;
// The Image Output of `graph` named `name`, or null.
[[nodiscard]] const PropertyGraphNode* graph_image_output(const NodeGraphTag& graph, std::string_view name) noexcept;
// `base`, or `base` followed by the lowest free number, so no Image Output of `graph` has it.
[[nodiscard]] std::string unique_image_output_name(const NodeGraphTag& graph, std::string_view base);
// A new Image Output for `graph` at `position`: a free name, Main when it is the graph's first.
[[nodiscard]] PropertyGraphNode make_image_output(const NodeGraphTag& graph, Point position, std::string_view name = {});
// After nodes were copied into `graph` (duplicate, paste): copied Image Outputs get free names,
// and only the graph's earlier Main stays Main. `copied` lists the new nodes.
void rename_copied_image_outputs(NodeGraphTag& graph, const std::vector<Uuid>& copied);
// Marks Image Output `node` of `graph` Main and clears the mark on the others.
void set_main_image_output(NodeGraphTag& graph, const Uuid& node);

// The name of the lower graph's output an Object Image node (`fx_stage`) reads in place of its
// source object (section 5); empty when it reads the object. Stored in the node's first string.
[[nodiscard]] std::string_view graph_lower_output_name(const PropertyGraphNode& node) noexcept;

// The named attribute a Rasterize Attribute node draws (section 4.1). Stored in the `fx_rasterize`
// node's first string; structure, not animated (it names data, like a reference). New nodes
// read the name Store Named Attribute writes by default.
inline constexpr std::string_view kRasterizeAttributeDefaultName = "weight";
[[nodiscard]] std::string_view rasterize_attribute_name(const PropertyGraphNode& node) noexcept;

// One output of an object after stacking its graphs.
struct GraphImageOutput final {
  Uuid tag;
  Uuid node;
  std::string name;
  ImageOutputInterpretation interpretation{};
  bool main{};
  bool rgb{};  // Data RGB (image_output_rgb)
  friend bool operator==(const GraphImageOutput&, const GraphImageOutput&) = default;
};
// Object `object`'s outputs: every enabled graph's Image Outputs (through instance links), a
// higher tag's output replacing a lower one of the same name. The Main output is the highest
// image-drawing graph's Main, listed first; the rest follow in tag and node order.
[[nodiscard]] std::vector<GraphImageOutput> object_image_outputs(const Document& document, const Uuid& object);

// The output names an Object Image node in graph tag `tag` of `object` can read: those of the
// enabled graphs below `tag`, each name once.
[[nodiscard]] std::vector<std::string> lower_image_output_names(const Document& document, const Uuid& object,
                                                                const Uuid& tag);

// What the canvas shows in an object's place (section 6.1): an output by name, or the Viewer of
// graph tag `viewer_tag`. View state of one editor session, never authored or rendered. The
// default (empty) shows the Main output.
struct GraphChannelView final {
  std::string output;
  Uuid viewer_tag;
  // A channel render (section 11, never the canvas): Data outputs draw their stored numbers,
  // so files hold them with no color transform. Applies to the Main output too.
  bool values{};
  [[nodiscard]] bool viewer() const noexcept { return !viewer_tag.empty(); }
  [[nodiscard]] bool main() const noexcept { return output.empty() && viewer_tag.empty(); }
  friend bool operator==(const GraphChannelView&, const GraphChannelView&) = default;
};
using GraphChannelViews = std::unordered_map<Uuid, GraphChannelView>;

// The Viewer node of graph tag `tag` of `object` with a connected input, or null.
[[nodiscard]] const PropertyGraphNode* connected_graph_viewer(const Document& document, const Uuid& object,
                                                              const Uuid& tag) noexcept;

}  // namespace vecto::core
