#pragma once
#include "node_graph_card_schema.hpp"
#include "node_graph_fx_rows.hpp"
#include "vecto/core/node_graph_groups.hpp"
#include <QtCore/QString>
#include <optional>

namespace vecto::ui::windows {
// Presentation-only snapshot. Socket identities and defaults come from the core
// schema; both retained group controls and painted cards use these same rows.
struct NodeGraphSocketRows final {
  std::vector<core::GraphSocketDefinition> inputs, outputs;
  core::NativeGraphNodeType controls;
  std::vector<core::GraphWriteProperty> properties;
  // An FX Graph node's Mask input: an Image socket drawn in the mask colour.
  std::optional<std::size_t> mask_input;
  // Replaces the card's hint line (an FX Graph group's Group Input and Group Output).
  std::optional<QString> hint;
  // An object graph's Image Output shows its Interpretation and Main rows (structure, never
  // keyed; procedural-materials.md 5).
  bool image_output_settings{};
  // A Data Image Output also shows Precision; Rasterize and Object Image show Interpretation
  // (Data images, procedural-materials.md 14.2-14.3; structure, never keyed).
  bool image_output_data{};
  bool image_source_settings{};
  // A Rasterize Attribute node also shows the attribute it draws (section 4.1; structure).
  bool rasterize_attribute{};
  // An object graph FX node's Field sockets (procedural-materials.md, MAT-012): the ports of
  // `inputs` its Fields tab shows, one per Field-aware parameter; its Node tab hides them.
  std::vector<std::size_t> field_ports;
  // An FX node's settings rows while Node settings is On nodes (MAT-010b).
  std::vector<NodeGraphFxRow> fx_rows;
  std::vector<core::NativeGraphProperty> fields(std::size_t port) const;
  bool sameSchema(const NodeGraphSocketRows& other) const;
};
bool node_graph_socket_card(core::PropertyGraphNodeKind kind);
// `owner` and `graph` name the graph holding `node` (an FX Graph: its Style definition and id).
NodeGraphSocketRows node_graph_socket_rows(const core::Document&, const core::PropertyGraphNode&, const core::Uuid& owner = {},
                                           const core::Uuid& graph = {});
core::NativeGraphProperty node_graph_geometry_property_field();
// The rows of an Image Output's structure settings and their stored values.
inline constexpr std::string_view kNodeGraphImageInterpretation = "@image-interpretation";
inline constexpr std::string_view kNodeGraphImageMain = "@image-main";
inline constexpr std::string_view kNodeGraphImagePrecision = "@image-precision";
inline constexpr std::string_view kNodeGraphImageSourceInterpretation = "@image-source-interpretation";
inline constexpr std::string_view kNodeGraphRasterizeAttributeName = "@rasterize-attribute";
// A Data Table card's Source, Column and Key Column (data-sources.md 8.4): one row, three dropdowns.
inline constexpr std::string_view kNodeGraphDataCell = "@data";
// `data`: the output is a Data output and also lists Precision.
std::vector<core::NativeGraphProperty> node_graph_image_output_fields(bool data = false);
core::NativeGraphProperty node_graph_image_source_field();
// Whether `row` is one of the image structure rows above, and its help catalog key.
bool node_graph_image_structure_row(std::string_view row);
QString node_graph_image_structure_help(std::string_view row);
// The value a structure row (Geometry Property's Property, an Image Output's rows) shows.
std::optional<core::AnimationValue> node_graph_structure_value(const core::PropertyGraphNode&, std::string_view row);
// Whether `row` edits the node's structure through the panel instead of an animated property.
bool node_graph_structure_row(std::string_view row);
// One row a socket card lists: a setting (on its socket's port, if any), a structure row or a
// special row (@reference, @track, @outputs).
struct NodeGraphSocketCardRow final {
  core::NativeGraphProperty spec;
  std::optional<std::size_t> port;
};
// The rows of a socket card in card order: a target's settings with its Reference (or Track)
// and Property sockets rows, a Geometry Property's Property, an Image Output's structure, then
// each input socket's value rows. Shared by the painted card and Attributes (MAT-010b2).
std::vector<NodeGraphSocketCardRow> node_graph_socket_card_rows(const core::PropertyGraphNode&, const NodeGraphSocketRows&);
// Applies a structure row's edit to `graph`: a Geometry Property's Property (retyping its
// output disconnects consumers) or an Image Output's Interpretation and Main. Unchecking Main
// is ignored: the graph keeps one Main output, moved by checking another.
void node_graph_apply_structure(core::NodeGraphTag& graph, const core::Uuid& node, std::string_view row, int value);
// Applies a text structure row's edit: a Rasterize Attribute node's attribute name.
void node_graph_apply_structure_text(core::NodeGraphTag& graph, const core::Uuid& node, std::string_view row,
                                     const std::string& text);
std::string node_graph_output_socket(const core::PropertyGraphNode&, const core::GraphSocketDefinition&);
QString node_graph_socket_help(const core::GraphSocketDefinition&);
}
