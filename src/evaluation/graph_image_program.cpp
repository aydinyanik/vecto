#include "graph_image_program.hpp"

#include "vecto/core/document.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/fx_graph.hpp"
#include "vecto/core/fx_graph_compile.hpp"
#include "vecto/core/fx_pass_view.hpp"
#include "vecto/core/graph_effects.hpp"
#include "vecto/core/graph_image_outputs.hpp"
#include "vecto/core/node_graph.hpp"
#include "vecto/core/node_graph_groups.hpp"

#include <algorithm>
#include <unordered_set>
#include <utility>
#include "vecto/core/property_graph_node_kind.hpp"

namespace vecto::core {

namespace {

[[nodiscard]] bool draws_image(const NodeGraphTag& graph) noexcept {
  return std::ranges::any_of(graph.nodes, [](const PropertyGraphNode& node) {
    return node.kind == PropertyGraphNodeKind::fx_output;
  });
}

// The highest enabled graph of `owner` with an Image Output, resolved through its
// instance link; null when none draws an image.
[[nodiscard]] const NodeGraphTag* image_graph(const Document& document, const Uuid& owner, Uuid& tag) {
  const auto* object = document.object_of(owner);
  if (!object) return nullptr;
  for (auto attached = object->node_graphs.rbegin(); attached != object->node_graphs.rend(); ++attached) {
    if (!attached->enabled) continue;
    const auto* graph = graph_instance_source(document, *attached);
    if (!graph || !draws_image(*graph)) continue;
    tag = attached->id;
    return graph;
  }
  return nullptr;
}

// A graph's image part ready to compile: its nodes (lower outputs spliced in) and members.
struct ImagePart final {
  NodeGraphTag graph;
  std::vector<EffectEntry> members;
};

// Rewires every input reading `from` to read `source`'s output `socket` instead (an empty
// `source` disconnects them).
void rewire(NodeGraphTag& graph, const Uuid& from, const std::optional<Uuid>& source, const std::string& socket) {
  for (auto& node : graph.nodes)
    for (std::size_t port = 0; port < node.inputs.size(); ++port) {
      if (!node.inputs[port] || *node.inputs[port] != from) continue;
      node.inputs[port] = source;
      if (node.input_outputs.size() <= port) node.input_outputs.resize(port + 1);
      node.input_outputs[port] = source ? socket : std::string{};
    }
}

ImagePart image_part(const Document& document, const VectoObjectIntent& object, std::size_t index,
                     std::optional<EvaluationWarning>* warning, std::size_t depth);

// Object Image nodes reading a lower graph's output by name (section 5) are replaced by that
// output's image nodes, so one schedule runs both graphs. A lower graph is spliced in once.
void splice_lower_outputs(const Document& document, const VectoObjectIntent& object, std::size_t index,
                          ImagePart& part, std::optional<EvaluationWarning>* warning, std::size_t depth) {
  const auto warn = [&](const Uuid& node, std::string message) {
    if (warning && !*warning) *warning = EvaluationWarning{node, std::move(message), false};
  };
  std::unordered_set<std::string> spliced;
  std::vector<Uuid> readers;
  for (const auto& node : part.graph.nodes)
    if (!graph_lower_output_name(node).empty()) readers.push_back(node.id);
  for (const auto& reader : readers) {
    const auto* node = graph_node(part.graph, reader);
    if (!node) continue;
    const std::string name(graph_lower_output_name(*node));
    // The highest enabled graph below this one with an output of that name.
    std::optional<std::size_t> lower;
    const NodeGraphTag* source{};
    for (std::size_t at = index; at-- > 0;) {
      const auto& attached = object.node_graphs[at];
      const auto* graph = attached.enabled ? graph_instance_source(document, attached) : nullptr;
      if (graph && graph_image_output(*graph, name)) {
        lower = at;
        source = graph;
        break;
      }
    }
    if (!lower || depth >= object.node_graphs.size()) {
      warn(reader, "No graph below this one has an Image Output named \"" + name + "\".");
      rewire(part.graph, reader, std::nullopt, {});
      continue;
    }
    auto below = image_part(document, object, *lower, warning, depth + 1);
    const auto* output = graph_image_output(below.graph, name);
    if (!output) {
      rewire(part.graph, reader, std::nullopt, {});
      continue;
    }
    if (graph_input(*output, 1)) warn(reader, "The mask of Image Output \"" + name + "\" is not applied where another graph reads it.");
    const auto read = graph_input(*output, 0);
    const std::string socket(graph_input_output(*output, 0));
    if (spliced.insert(source->id.text()).second) {
      for (auto& lower_node : below.graph.nodes) {
        if (lower_node.kind == PropertyGraphNodeKind::fx_output) continue;
        if (graph_node(part.graph, lower_node.id)) {
          warn(reader, "This graph and the graph below it share nodes, so one cannot read the other's output.");
          break;
        }
        part.graph.nodes.push_back(std::move(lower_node));
      }
      for (auto& member : below.members) part.members.push_back(std::move(member));
    }
    rewire(part.graph, reader, read, socket);
    std::erase_if(part.graph.nodes, [&](const PropertyGraphNode& item) { return item.id == reader; });
    std::erase_if(part.members, [&](const EffectEntry& member) { return member.id == reader; });
  }
}

// The image node behind Image output `socket` of Node Group `definition`, placed at `prefix`
// (the placement path, "<placement>/.../"): the Rasterize node wired to that output, or the
// one a nested group gives it. The node joins `part` once under its placement-path id (the id
// graph evaluation gives it, expanded_graph_node), with a copy of the member its definition
// holds. Its geometry arrives by that id (graph_rasterize_key), so the copy keeps no inputs.
struct GroupImage final {
  Uuid node;
  std::string socket;
};
std::optional<GroupImage> splice_group_image(const Document& document, const NodeGraphTag& definition,
                                             const std::string& prefix, std::string_view socket, ImagePart& part,
                                             std::size_t depth) {
  if (depth > 32) return std::nullopt;
  const auto output = std::ranges::find(definition.nodes, PropertyGraphNodeKind::group_output, &PropertyGraphNode::kind);
  if (output == definition.nodes.end()) return std::nullopt;
  for (std::size_t port = 0; port < definition.group_outputs.size(); ++port) {
    if (definition.group_outputs[port].id.text() != socket) continue;
    const auto& wired = graph_input(*output, port);
    const auto* source = wired ? graph_node(definition, *wired) : nullptr;
    if (!source) return std::nullopt;
    const std::string source_socket(graph_input_output(*output, port));
    if (source->kind == PropertyGraphNodeKind::group) {
      const auto* nested = document.find_node_group(source->group_definition);
      if (!nested) return std::nullopt;
      return splice_group_image(document, *nested, prefix + source->id.text() + '/', source_socket, part, depth + 1);
    }
    if (!graph_image_node(source->kind)) return std::nullopt;
    const Uuid placed{prefix + source->id.text()};
    if (!graph_node(part.graph, placed)) {
      auto node = *source;
      node.id = placed;
      for (auto& input : node.inputs) input.reset();
      node.input_outputs.clear();
      part.graph.nodes.push_back(std::move(node));
      const auto members = graph_effects(definition);
      if (const auto member = std::ranges::find(members, source->id, &EffectEntry::id); member != members.end()) {
        auto placed_member = *member;
        placed_member.id = placed;
        part.members.push_back(std::move(placed_member));
      }
    }
    return GroupImage{placed, source_socket};
  }
  return std::nullopt;
}

// Wires reading a Node Group placement's Image output read the Rasterize node inside the group
// instead, so one schedule runs the images of the graph and of the groups it places.
void splice_group_images(const Document& document, ImagePart& part) {
  // Placements first: splicing adds nodes.
  std::vector<PropertyGraphNode> placements;
  for (const auto& node : part.graph.nodes)
    if (node.kind == PropertyGraphNodeKind::group) placements.push_back(node);
  for (const auto& placement : placements) {
    const auto* definition = document.find_node_group(placement.group_definition);
    if (!definition) continue;
    for (const auto& spec : definition->group_outputs) {
      if (spec.type != GraphSocketType::image) continue;
      const auto image = splice_group_image(document, *definition, placement.id.text() + '/', spec.id.text(), part, 0);
      for (auto& node : part.graph.nodes)
        for (std::size_t port = 0; port < node.inputs.size(); ++port) {
          if (node.inputs[port] != placement.id || graph_input_output(node, port) != spec.id.text()) continue;
          node.inputs[port] = image ? std::optional{image->node} : std::nullopt;
          if (node.input_outputs.size() <= port) node.input_outputs.resize(port + 1);
          node.input_outputs[port] = image ? image->socket : std::string{};
        }
    }
  }
}

ImagePart image_part(const Document& document, const VectoObjectIntent& object, std::size_t index,
                     std::optional<EvaluationWarning>* warning, std::size_t depth) {
  ImagePart part;
  const auto* graph = graph_instance_source(document, object.node_graphs[index]);
  if (!graph) return part;
  part.graph = *graph;
  const auto members = graph_effects(*graph);
  part.members.assign(members.begin(), members.end());
  splice_group_images(document, part);
  splice_lower_outputs(document, object, index, part, warning, depth);
  return part;
}

// Keeps Image Output `output` and drops the others, so the schedule runs only what reaches it.
void keep_output(NodeGraphTag& graph, const Uuid& output) {
  std::erase_if(graph.nodes, [&](const PropertyGraphNode& node) {
    return node.kind == PropertyGraphNodeKind::fx_output && node.id != output;
  });
}

// The graph's one Image Output reads `source`'s output `socket` (a viewed node), unmasked.
void view_node(NodeGraphTag& graph, const Uuid& viewer, const Uuid& source, const std::string& socket) {
  std::erase_if(graph.nodes, [&](const PropertyGraphNode& node) {
    return node.kind == PropertyGraphNodeKind::fx_output || node.id == viewer;
  });
  PropertyGraphNode output;
  output.id = viewer;
  output.kind = PropertyGraphNodeKind::fx_output;
  output.inputs[0] = source;
  output.input_outputs = {socket};
  graph.nodes.push_back(std::move(output));
}

// Compiles `part` as an FX Graph container (Replace, reading what the object draws) whose
// members are the graph's image nodes; the compiler follows only the wiring reaching Output.
EvaluatedStyleProgram compile_part(const Uuid& owner, const Uuid& tag, ImagePart part,
                                   std::optional<EvaluationWarning>* warning) {
  StyleDefinitionIntent definition;
  definition.id = owner;
  EffectEntry container;
  container.id = part.graph.id;
  container.type = EffectType::fx_graph;
  container.type_discriminator = std::string(effect_type_name(EffectType::fx_graph));
  container.group_input = EffectGroupInput::previous_result;
  container.group_composition = EffectGroupComposition::replace;
  container.graph = std::move(part.graph);
  definition.effects.push_back(std::move(container));
  const auto group = definition.effects.front().id;
  for (auto& member : part.members) {
    member.group = group;  // spliced members join this container
    definition.effects.push_back(std::move(member));
  }

  EvaluatedStyleProgram program{tag, owner};
  for (const auto& effect : definition.effects) {
    EvaluatedEffect evaluated;
    copy_effect_settings(evaluated, effect);
    evaluated.tag = tag;
    evaluated.definition = owner;
    if (effect.type == EffectType::unknown) {
      evaluated.enabled = false;
      evaluated.warning = "Unsupported effect type '" + effect.type_discriminator +
          "' is preserved as disabled pass-through";
      if (warning && !*warning) *warning = EvaluationWarning{effect.id, *evaluated.warning, false};
    }
    program.effects.push_back(std::move(evaluated));
  }
  compile_fx_graphs(definition, program.effects);
  if (auto message = prepare_fx_repeat_passes(program.effects); message && warning && !*warning)
    *warning = EvaluationWarning{tag, std::move(*message), false};
  return program;
}

[[nodiscard]] std::optional<std::size_t> tag_index(const VectoObjectIntent& object, const Uuid& tag) {
  const auto found = std::ranges::find(object.node_graphs, tag, &NodeGraphTag::id);
  if (found == object.node_graphs.end()) return std::nullopt;
  return static_cast<std::size_t>(found - object.node_graphs.begin());
}

}  // namespace

const NodeGraphTag* graph_image_graph(const Document& document, const Uuid& owner) {
  Uuid tag;
  return image_graph(document, owner, tag);
}

void insert_graph_image_program(const Document& document, const Uuid& owner, std::vector<EvaluatedStyleProgram>& styles,
                                std::optional<EvaluationWarning>* warning) {
  Uuid tag;
  const auto* graph = image_graph(document, owner, tag);
  const auto* object = document.object_of(owner);
  if (!graph || !object) return;
  const auto index = tag_index(*object, tag);
  if (!index) return;
  auto part = image_part(document, *object, *index, warning, 0);
  // The object draws its Main output (section 5).
  if (const auto* main = graph_main_image_output(*graph)) keep_output(part.graph, main->id);
  auto program = compile_part(owner, tag, std::move(part), warning);
  // The graph draws in place of the object's fill and stroke: it draws them first (Object
  // Image reads them) and the Styles' FX follow on its result.
  std::vector<EvaluatedAppearanceEntry> entries;
  for (auto& style : styles) {
    const auto& drawn = style.entries.view();
    entries.insert(entries.end(), drawn.begin(), drawn.end());
    style.entries = std::vector<EvaluatedAppearanceEntry>{};
  }
  program.entries = std::move(entries);
  styles.insert(styles.begin(), std::move(program));
}

std::optional<GraphChannelProgram> graph_channel_program(const Document& document, const Uuid& owner,
                                                         const GraphChannelView& view,
                                                         std::optional<EvaluationWarning>* warning) {
  if (view.main()) return std::nullopt;
  const auto* object = document.object_of(owner);
  if (!object) return std::nullopt;
  if (!view.viewer()) {
    const auto outputs = object_image_outputs(document, owner);
    const auto found = std::ranges::find(outputs, view.output, &GraphImageOutput::name);
    if (found == outputs.end() || found->main) return std::nullopt;
    const auto index = tag_index(*object, found->tag);
    if (!index) return std::nullopt;
    auto part = image_part(document, *object, *index, warning, 0);
    keep_output(part.graph, found->node);
    return GraphChannelProgram{compile_part(owner, found->tag, std::move(part), warning), {}};
  }
  const auto* viewer = connected_graph_viewer(document, owner, view.viewer_tag);
  const auto index = tag_index(*object, view.viewer_tag);
  if (!viewer || !index) return std::nullopt;
  const auto* graph = graph_instance_source(document, object->node_graphs[*index]);
  const auto* source = graph ? graph_node(*graph, *graph_input(*viewer, 0)) : nullptr;
  if (!source) return std::nullopt;
  if (graph_image_node(source->kind) && source->kind != PropertyGraphNodeKind::fx_output) {
    // An image node: the schedule runs up to it and shows its result.
    auto part = image_part(document, *object, *index, warning, 0);
    view_node(part.graph, viewer->id, source->id, std::string(graph_input_output(*viewer, 0)));
    return GraphChannelProgram{compile_part(owner, view.viewer_tag, std::move(part), warning), {}};
  }
  // Geometry or a value: an Object Image of the Viewer's outlines (graph_viewer_scene).
  ImagePart part;
  part.graph.id = graph->id;
  PropertyGraphNode image;
  image.id = viewer->id;
  image.kind = PropertyGraphNodeKind::fx_stage;
  PropertyGraphNode output;
  output.id = view.viewer_tag;
  output.kind = PropertyGraphNodeKind::fx_output;
  output.inputs[0] = viewer->id;
  part.graph.nodes = {image, output};
  EffectEntry member;
  member.id = viewer->id;
  member.type = EffectType::object_image;
  member.type_discriminator = std::string(effect_type_name(EffectType::object_image));
  part.members.push_back(std::move(member));
  return GraphChannelProgram{compile_part(owner, view.viewer_tag, std::move(part), warning), viewer->id};
}

std::optional<EvaluatedStyleProgram> graph_trace_program(const Document& document, const Uuid& owner, const Uuid& tag,
                                                         const Uuid& trace, const Uuid& source, const std::string& socket,
                                                         std::optional<EvaluationWarning>* warning) {
  const auto* object = document.object_of(owner);
  const auto index = object ? tag_index(*object, tag) : std::nullopt;
  if (!index) return std::nullopt;
  auto part = image_part(document, *object, *index, warning, 0);
  // Only what the trace reads: an edit elsewhere in the graph is no new input revision.
  std::unordered_set<std::string> read;
  std::vector<Uuid> open{source};
  while (!open.empty()) {
    const auto at = open.back();
    open.pop_back();
    if (!read.insert(at.text()).second) continue;
    if (const auto* node = graph_node(part.graph, at))
      for (const auto& input : node->inputs)
        if (input) open.push_back(*input);
  }
  std::erase_if(part.graph.nodes, [&](const PropertyGraphNode& node) { return !read.contains(node.id.text()); });
  std::erase_if(part.members, [&](const EffectEntry& member) { return !read.contains(member.id.text()); });
  // The trace stands in for an Image Output reading its input.
  view_node(part.graph, trace, source, socket);
  return compile_part(owner, tag, std::move(part), warning);
}

}  // namespace vecto::core
