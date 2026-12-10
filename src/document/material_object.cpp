#include "vecto/core/material_object.hpp"

#include "vecto/core/document.hpp"
#include "vecto/core/document_intents.hpp"
#include "vecto/core/effect_defaults.hpp"
#include "vecto/core/graph_effects.hpp"
#include "vecto/core/node_graph.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <optional>
#include <ranges>
#include <unordered_map>
#include <vector>
#include "vecto/core/property_graph_node_kind.hpp"

namespace vecto::core {
namespace {

// Each artboard's Materials, in document order.
std::unordered_map<Uuid, std::vector<Uuid>> materials_by_artboard(const Document& document) {
  std::unordered_map<Uuid, std::vector<Uuid>> result;
  for (const auto& primitive : document.primitives()) {
    if (primitive.kind != PrimitiveKind::material) continue;
    if (const auto* board = document.owning_artboard(primitive.id)) result[board->id].push_back(primitive.id);
  }
  return result;
}

std::string display_name(const Document& document, const Uuid& id) {
  const auto* object = document.object_of(id);
  return object && !object->name.empty() ? object->name : std::string("Material");
}

}  // namespace

MaterialTextureExtent material_texture_extent(double width, double height, std::uint32_t output_size) noexcept {
  const double longer = std::max(width, height);
  if (!(longer > 0.0) || !std::isfinite(longer) || output_size == 0) return {};
  const double scale = output_size / longer;
  const auto side = [&](double length) {
    return static_cast<std::uint32_t>(std::clamp(std::round(length * scale), 1.0, double(output_size)));
  };
  return {side(width), side(height), scale};
}

bool is_material(const Document& document, const Uuid& object) noexcept {
  const auto* primitive = document.find_primitive(object);
  return primitive && primitive->kind == PrimitiveKind::material;
}

std::optional<Uuid> artboard_material(const Document& document, const Uuid& artboard) {
  for (const auto& primitive : document.primitives()) {
    if (primitive.kind != PrimitiveKind::material) continue;
    const auto* board = document.owning_artboard(primitive.id);
    if (board && board->id == artboard) return primitive.id;
  }
  return std::nullopt;
}

const NodeGraphTag* material_channel_graph(const Document& document, const Uuid& material) noexcept {
  const auto* object = is_material(document, material) ? document.object_of(material) : nullptr;
  if (!object || object->node_graphs.empty()) return nullptr;
  for (const auto& graph : object->node_graphs)
    if (graph_main_image_output(graph)) return &graph;
  return &object->node_graphs.front();
}

NormalMapConvention image_output_normal_convention(const PropertyGraphNode& node) noexcept {
  return node.kind == PropertyGraphNodeKind::fx_output && node.boolean_values[2] ? NormalMapConvention::directx
                                                                                  : NormalMapConvention::opengl;
}

void set_image_output_normal_convention(PropertyGraphNode& node, NormalMapConvention value) noexcept {
  node.boolean_values[2] = value == NormalMapConvention::directx;
}

namespace {
// Default card layout in editor units: the geometry read (about 330 wide) on the left, each
// channel's fill (about 220 by 120 with its Interpretation row) and output in one row, with
// a grid cell between columns and half a cell between rows, so no cards touch or overlap.
constexpr double kFillColumn = 400, kOutputColumn = 680, kChannelRow = 160;
}  // namespace

Uuid add_material_channel(NodeGraphTag& graph, const MaterialChannelDefault& constant) {
  // The Material's own geometry (its artboard rectangle, read before the graph), so every
  // constant covers the artboard and follows its resizes.
  const auto own = std::ranges::find_if(graph.nodes, [](const PropertyGraphNode& node) {
    return node.kind == PropertyGraphNodeKind::read_animated && !node.reference.absolute &&
           node.reference.target.empty() && node.reference.path.empty();
  });
  Uuid geometry;
  if (own != graph.nodes.end()) {
    geometry = own->id;
  } else {
    PropertyGraphNode read;
    read.id = make_uuid_v7();
    read.kind = PropertyGraphNodeKind::read_animated;
    read.name = "Material Geometry";
    read.position = {0, 0};
    geometry = read.id;
    graph.nodes.push_back(std::move(read));
  }
  // Below the last output.
  std::optional<double> last;
  for (const auto& node : graph.nodes)
    if (node.kind == PropertyGraphNodeKind::fx_output) last = std::max(last.value_or(node.position.y), node.position.y);
  const double y = last ? *last + kChannelRow : 0;
  auto member = default_effect(EffectType::rasterize);
  const auto fill = add_graph_fx_node(graph, std::move(member), {kFillColumn, y});
  if (fill.empty()) return {};
  auto output = make_image_output(graph, {kOutputColumn, y}, constant.name);
  auto& source = *std::ranges::find(graph.nodes, fill, &PropertyGraphNode::id);
  source.name = output.name + " Fill";
  source.integer = constant.rgb ? 0 : static_cast<std::int64_t>(constant.interpretation);
  source.inputs[0] = geometry;
  source.input_outputs.resize(std::max<std::size_t>(source.input_outputs.size(), 1));
  source.input_outputs[0] = std::string(kGraphGeometry);
  auto& effects = graph.effects.write();
  auto& entry = *std::ranges::find(effects, fill, &EffectEntry::id);
  entry.rasterize_appearance.front().color = Color{constant.red, constant.green, constant.blue, 1.0};
  output.integer = constant.rgb ? kImageOutputDataRgb : static_cast<std::int64_t>(constant.interpretation);
  output.inputs[0] = fill;
  const auto id = output.id;
  graph.nodes.push_back(std::move(output));
  return id;
}

MaterialChannelDefault material_channel_preset(std::string_view name) noexcept {
  for (const auto& channel : kMaterialChannels)
    if (channel.name == name) return channel;
  for (const auto& channel : kMaterialExtraChannels)
    if (channel.name == name) return channel;
  auto custom = kMaterialCustomChannel;
  if (!name.empty()) custom.name = name;
  return custom;
}

bool move_image_output(NodeGraphTag& graph, const Uuid& node, std::size_t index) {
  const auto output = [](const PropertyGraphNode& item) { return item.kind == PropertyGraphNodeKind::fx_output; };
  std::vector<std::size_t> slots;  // the outputs' places in the node list
  std::size_t from = graph.nodes.size();
  for (std::size_t i = 0; i < graph.nodes.size(); ++i)
    if (output(graph.nodes[i])) {
      if (graph.nodes[i].id == node) from = slots.size();
      slots.push_back(i);
    }
  if (from == graph.nodes.size() || index >= slots.size()) return false;
  // Reorder the outputs among their own slots.
  std::vector<PropertyGraphNode> outputs;
  outputs.reserve(slots.size());
  for (const auto slot : slots) outputs.push_back(graph.nodes[slot]);
  auto moved = std::move(outputs[from]);
  outputs.erase(outputs.begin() + static_cast<std::ptrdiff_t>(from));
  outputs.insert(outputs.begin() + static_cast<std::ptrdiff_t>(index), std::move(moved));
  for (std::size_t i = 0; i < slots.size(); ++i) graph.nodes[slots[i]] = std::move(outputs[i]);
  return true;
}

bool attach_material_graph(Document& document, const Uuid& material) {
  const auto* object = document.object_of(material);
  if (!object || !is_material(document, material)) return false;
  NodeGraphTag graph;
  graph.id = make_uuid_v7();
  graph.name = "Material";
  for (const auto& channel : kMaterialChannels)
    if (add_material_channel(graph, channel).empty()) return false;
  auto graphs = object->node_graphs;
  graphs.push_back(std::move(graph));
  return document.replace_node_graphs(material, std::move(graphs));
}

std::string material_placement_refusal(const Document& before, const Document& after) {
  if (std::ranges::none_of(after.primitives(), [](const auto& primitive) { return primitive.kind == PrimitiveKind::material; }))
    return {};
  const auto earlier = materials_by_artboard(before);
  for (const auto& [artboard, materials] : materials_by_artboard(after)) {
    if (materials.size() < 2) continue;
    const auto had = earlier.find(artboard);
    if (had != earlier.end() && had->second.size() >= materials.size()) continue;
    // The existing Material: one the artboard already had, else the first.
    auto existing = materials.front();
    if (had != earlier.end())
      for (const auto& id : materials)
        if (std::ranges::find(had->second, id) != had->second.end()) { existing = id; break; }
    const auto* board = after.find_artboard(artboard);
    return "Artboard \"" + (board ? board->name : std::string("Artboard")) + "\" already has a Material (\"" +
        display_name(after, existing) + "\"). Each artboard holds one Material.";
  }
  return {};
}

}  // namespace vecto::core
