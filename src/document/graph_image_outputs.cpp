#include "vecto/core/graph_image_outputs.hpp"

#include "vecto/core/document.hpp"
#include "vecto/core/node_graph.hpp"

#include <algorithm>
#include <ranges>
#include "vecto/core/property_graph_node_kind.hpp"

namespace vecto::core {

namespace {

[[nodiscard]] bool image_output(const PropertyGraphNode& node) noexcept {
  return node.kind == PropertyGraphNodeKind::fx_output;
}

}  // namespace

std::optional<ImageOutputInterpretation> parse_image_output_interpretation(std::string_view text) noexcept {
  if (text == "color") return ImageOutputInterpretation::color;
  if (text == "data") return ImageOutputInterpretation::data;
  return std::nullopt;
}

std::string image_output_name(const PropertyGraphNode& node) {
  return node.name.empty() ? std::string(kDefaultImageOutputName) : node.name;
}

ImageOutputInterpretation image_output_interpretation(const PropertyGraphNode& node) noexcept {
  return node.integer == 1 || node.integer == kImageOutputDataRgb ? ImageOutputInterpretation::data
                                                                  : ImageOutputInterpretation::color;
}

bool image_output_rgb(const PropertyGraphNode& node) noexcept {
  return image_output(node) && node.integer == kImageOutputDataRgb;
}

std::string_view image_output_mode_name(const PropertyGraphNode& node) noexcept {
  return image_output_rgb(node) ? "data_rgb" : image_output_interpretation_name(image_output_interpretation(node));
}

std::optional<std::int64_t> parse_image_output_mode(std::string_view text) noexcept {
  if (text == "data_rgb") return kImageOutputDataRgb;
  const auto value = parse_image_output_interpretation(text);
  return value ? std::optional<std::int64_t>(static_cast<std::int64_t>(*value)) : std::nullopt;
}

ImageOutputPrecision image_output_precision(const PropertyGraphNode& node) noexcept {
  return image_output(node) && node.boolean_values[1] ? ImageOutputPrecision::bits8 : ImageOutputPrecision::bits16;
}

void set_image_output_precision(PropertyGraphNode& node, ImageOutputPrecision value) noexcept {
  node.boolean_values[1] = value == ImageOutputPrecision::bits8;
}

ImageOutputInterpretation image_source_interpretation(const PropertyGraphNode& node) noexcept {
  return image_source_node_kind(node.kind) && node.integer == 1 ? ImageOutputInterpretation::data
                                                                : ImageOutputInterpretation::color;
}

std::string_view graph_lower_output_name(const PropertyGraphNode& node) noexcept {
  return node.kind == PropertyGraphNodeKind::fx_stage ? std::string_view(node.string_values[0]) : std::string_view{};
}

std::string_view rasterize_attribute_name(const PropertyGraphNode& node) noexcept {
  return node.kind == PropertyGraphNodeKind::fx_rasterize ? std::string_view(node.string_values[0]) : std::string_view{};
}

const PropertyGraphNode* graph_main_image_output(const NodeGraphTag& graph) noexcept {
  const PropertyGraphNode* first{};
  for (const auto& node : graph.nodes) {
    if (!image_output(node)) continue;
    if (node.boolean_values[0]) return &node;
    if (!first) first = &node;
  }
  return first;
}

const PropertyGraphNode* graph_image_output(const NodeGraphTag& graph, std::string_view name) noexcept {
  for (const auto& node : graph.nodes)
    if (image_output(node) && image_output_name(node) == name) return &node;
  return nullptr;
}

namespace {

// `stem`, or `stem` with the lowest free number, among the Image Outputs other than `except`.
std::string free_name(const NodeGraphTag& graph, std::string_view base, const Uuid& except) {
  const std::string stem = base.empty() ? std::string(kDefaultImageOutputName) : std::string(base);
  const auto taken = [&](const std::string& name) {
    return std::ranges::any_of(graph.nodes, [&](const PropertyGraphNode& node) {
      return image_output(node) && node.id != except && image_output_name(node) == name;
    });
  };
  if (!taken(stem)) return stem;
  for (int number = 2;; ++number) {
    auto candidate = stem + ' ' + std::to_string(number);
    if (!taken(candidate)) return candidate;
  }
}

}  // namespace

std::string unique_image_output_name(const NodeGraphTag& graph, std::string_view base) {
  return free_name(graph, base, {});
}

PropertyGraphNode make_image_output(const NodeGraphTag& graph, Point position, std::string_view name) {
  PropertyGraphNode node;
  node.id = make_uuid_v7();
  node.kind = PropertyGraphNodeKind::fx_output;
  node.position = position;
  node.name = unique_image_output_name(graph, name.empty() ? kDefaultImageOutputName : name);
  node.boolean_values[0] = !graph_main_image_output(graph);
  return node;
}

void rename_copied_image_outputs(NodeGraphTag& graph, const std::vector<Uuid>& copied) {
  const auto is_copy = [&](const PropertyGraphNode& node) { return std::ranges::find(copied, node.id) != copied.end(); };
  const bool earlier_outputs = std::ranges::any_of(graph.nodes, [&](const PropertyGraphNode& node) {
    return image_output(node) && !is_copy(node);
  });
  for (auto& node : graph.nodes) {
    if (!image_output(node) || !is_copy(node)) continue;
    // Name taken by another output: the next free name of the same stem.
    node.name = free_name(graph, image_output_name(node), node.id);
    if (earlier_outputs) node.boolean_values[0] = false;
  }
}

void set_main_image_output(NodeGraphTag& graph, const Uuid& node) {
  for (auto& item : graph.nodes)
    if (image_output(item)) item.boolean_values[0] = item.id == node;
}

std::vector<GraphImageOutput> object_image_outputs(const Document& document, const Uuid& object) {
  std::vector<GraphImageOutput> outputs;
  const auto* owner = document.object_of(object);
  if (!owner) return outputs;
  const NodeGraphTag* top{};
  Uuid top_tag;
  // Bottom to top: a higher tag's output takes the place of a lower one of the same name.
  for (const auto& attached : owner->node_graphs) {
    if (!attached.enabled) continue;
    const auto* graph = graph_instance_source(document, attached);
    if (!graph) continue;
    for (const auto& node : graph->nodes) {
      if (!image_output(node)) continue;
      GraphImageOutput output{attached.id, node.id, image_output_name(node), image_output_interpretation(node), false,
                              image_output_rgb(node)};
      const auto same = std::ranges::find(outputs, output.name, &GraphImageOutput::name);
      if (same != outputs.end()) *same = std::move(output);
      else outputs.push_back(std::move(output));
      top = graph;
      top_tag = attached.id;
    }
  }
  if (!top) return outputs;
  const auto* main = graph_main_image_output(*top);
  const auto found = std::ranges::find_if(outputs, [&](const GraphImageOutput& output) {
    return output.tag == top_tag && output.node == main->id;
  });
  if (found == outputs.end()) return outputs;
  found->main = true;
  std::rotate(outputs.begin(), found, std::next(found));
  return outputs;
}

std::vector<std::string> lower_image_output_names(const Document& document, const Uuid& object, const Uuid& tag) {
  std::vector<std::string> names;
  const auto* owner = document.object_of(object);
  if (!owner) return names;
  for (const auto& attached : owner->node_graphs) {
    if (attached.id == tag) break;
    const auto* graph = attached.enabled ? graph_instance_source(document, attached) : nullptr;
    if (!graph) continue;
    for (const auto& node : graph->nodes)
      if (image_output(node) && std::ranges::find(names, image_output_name(node)) == names.end())
        names.push_back(image_output_name(node));
  }
  return names;
}

const PropertyGraphNode* connected_graph_viewer(const Document& document, const Uuid& object, const Uuid& tag) noexcept {
  const auto* owner = document.object_of(object);
  if (!owner) return nullptr;
  const auto attached = std::ranges::find(owner->node_graphs, tag, &NodeGraphTag::id);
  if (attached == owner->node_graphs.end() || !attached->enabled) return nullptr;
  const auto* graph = graph_instance_source(document, *attached);
  if (!graph) return nullptr;
  for (const auto& node : graph->nodes)
    if (node.kind == PropertyGraphNodeKind::viewer && graph_input(node, 0)) return &node;
  return nullptr;
}

}  // namespace vecto::core
