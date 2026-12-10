#include "vecto/core/fx_graph.hpp"
#include "vecto/core/fx_graph_groups.hpp"

#include "vecto/core/animation.hpp"
#include "vecto/core/authored_property.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/graph_effects.hpp"
#include "vecto/core/graph_profiles.hpp"
#include "vecto/core/node_graph.hpp"
#include "vecto/core/node_graph_groups.hpp"

#include <algorithm>
#include <memory>
#include <unordered_map>
#include <unordered_set>
#include "vecto/core/property_graph_node_kind.hpp"

namespace vecto::core {
namespace {

// Nodes that route or store images rather than filter them have no Mask input.
bool unmasked_member(EffectType member) noexcept {
  return member == EffectType::fx_repeat || member == EffectType::fx_switch || member == EffectType::fx_baker;
}

PropertyGraphNode make_fx_node(const Uuid& id, PropertyGraphNodeKind kind, Point position) {
  PropertyGraphNode node;
  node.id = id;
  node.kind = kind;
  node.position = position;
  return node;
}

const PropertyGraphNode* find_node(const NodeGraphTag& graph, const Uuid& id) noexcept {
  const auto found = std::ranges::find(graph.nodes, id, &PropertyGraphNode::id);
  return found == graph.nodes.end() ? nullptr : &*found;
}

// Whether `from` is upstream of (or is) `to` through image wiring.
bool reaches(const NodeGraphTag& graph, const Uuid& from, const Uuid& to) {
  std::unordered_set<std::string> seen;
  std::vector<Uuid> pending{to};
  while (!pending.empty()) {
    const auto id = pending.back();
    pending.pop_back();
    if (id == from) return true;
    if (!seen.insert(id.text()).second) continue;
    if (const auto* node = find_node(graph, id))
      for (const auto& input : node->inputs)
        if (input) pending.push_back(*input);
  }
  return false;
}

// Value types a graph control can have (an FX parameter's types).
bool control_type(GraphSocketType type) noexcept {
  return type == GraphSocketType::number || type == GraphSocketType::integer ||
         type == GraphSocketType::boolean || type == GraphSocketType::color ||
         type == GraphSocketType::enumeration;
}

bool control_output(const NodeGraphTag& graph, std::string_view output) noexcept {
  return std::ranges::any_of(graph.group_inputs, [&](const auto& socket) { return socket.id.text() == output; });
}

// Image inputs and parameter sockets keep their ports: storage reaches the last parameter.
void size_member_ports(PropertyGraphNode& node) {
  const auto count = std::max(node.inputs.size(), kFxGraphMaxInputs + node.input_properties.size());
  node.inputs.resize(node.input_properties.empty() ? std::max<std::size_t>(node.inputs.size(), 5) : count);
  node.input_outputs.resize(std::min(node.input_outputs.size(), node.inputs.size()));
}

// Drops parameter sockets nothing drives, control values and wires of removed controls.
void normalize_values(NodeGraphTag& graph) {
  const auto found = std::ranges::find(graph.nodes, PropertyGraphNodeKind::fx_input, &PropertyGraphNode::kind);
  auto* input = found == graph.nodes.end() ? nullptr : &*found;
  for (auto& node : graph.nodes) {
    if (input)
      for (std::size_t port = 0; port < node.inputs.size(); ++port) {
        auto& wire = node.inputs[port];
        const auto output = graph_input_output(node, port);
        if (wire && *wire == input->id && output != kFxGraphInput && output != kFxGraphOriginal &&
            !control_output(graph, output)) {
          wire.reset();
          if (port < node.input_outputs.size()) node.input_outputs[port].clear();
        }
      }
    if (!fx_graph_member_node(node.kind) || node.input_properties.empty()) continue;
    std::vector<std::string> fields;
    std::vector<std::optional<Uuid>> wires;
    std::vector<std::string> outputs;
    for (std::size_t i = 0; i < node.input_properties.size(); ++i) {
      const auto port = kFxGraphMaxInputs + i;
      if (!graph_input(node, port)) continue;
      fields.push_back(node.input_properties[i]);
      wires.push_back(node.inputs[port]);
      outputs.emplace_back(graph_input_output(node, port));
    }
    node.inputs.resize(kFxGraphMaxInputs);
    node.input_outputs.resize(std::min(node.input_outputs.size(), kFxGraphMaxInputs));
    node.input_properties = std::move(fields);
    size_member_ports(node);
    if (!node.input_properties.empty()) node.input_outputs.resize(node.inputs.size());
    for (std::size_t i = 0; i < wires.size(); ++i) {
      node.inputs[kFxGraphMaxInputs + i] = wires[i];
      node.input_outputs[kFxGraphMaxInputs + i] = std::move(outputs[i]);
    }
  }
  if (!input) return;
  std::vector<GraphSocketValue> values;
  for (const auto& socket : graph.group_inputs) {
    const auto kept = std::ranges::find(input->group_values, socket.id, &GraphSocketValue::socket);
    if (kept != input->group_values.end() && kept->value.index() == socket.initial.index()) values.push_back(*kept);
    else values.push_back({socket.id, socket.initial, socket.initial_y, socket.initial_z});
  }
  input->group_values = std::move(values);
}

}  // namespace

bool fx_graph_value_node(PropertyGraphNodeKind kind) noexcept {
  using K = PropertyGraphNodeKind;
  const auto* type = graph_node_type(kind);
  if (!type || !type->has_output || fx_graph_node_kind(kind)) return false;
  if (graph_is_native(kind) || graph_is_modeling(kind) || graph_is_group(kind) || graph_is_loop(kind)) return false;
  switch (kind) {
    case K::write_property: case K::viewer: case K::output_geometry: case K::field: case K::geometry_output:
      return false;
    default:
      break;
  }
  const auto category = graph_node_category(kind);
  return category != "Geometry" && category != "Particles" && category != "Primitives" && category != "Loops" &&
         category != "Output";
}

std::optional<std::size_t> fx_graph_parameter_port(const PropertyGraphNode& node, std::string_view field) noexcept {
  if (!fx_graph_member_node(node.kind)) return std::nullopt;
  const auto found = std::ranges::find(node.input_properties, field);
  if (found == node.input_properties.end()) return std::nullopt;
  return kFxGraphMaxInputs + static_cast<std::size_t>(found - node.input_properties.begin());
}

std::string_view fx_graph_parameter(const PropertyGraphNode& node, std::size_t port) noexcept {
  if (!fx_graph_member_node(node.kind) || port < kFxGraphMaxInputs) return {};
  const auto index = port - kFxGraphMaxInputs;
  if (index >= node.input_properties.size()) return {};
  // A Field socket (graph_fx_field_socket) drives no value parameter.
  const std::string_view field = node.input_properties[index];
  return field.starts_with(kGraphFieldSocketPrefix) ? std::string_view{} : field;
}

bool fx_graph_parameter_field(std::string_view field) noexcept {
  // Any UUIDv7 binds the pattern's effect id.
  static const auto prefix = std::string("effect.") + make_uuid_v7().text() + '.';
  if (field.empty() || field.size() > 512) return false;
  const auto binding = bind_authored_property(prefix + std::string(field));
  return binding && binding.property->id.starts_with("effect.*.") && binding.property->read && binding.property->write &&
         binding.property->type != AnimationValueType::reference &&
         binding.property->type != AnimationValueType::optional_reference;
}

std::string connect_fx_graph_parameter(NodeGraphTag& graph, const Uuid& node, std::string_view field,
                                       const Uuid& source, std::string_view output) {
  const auto target = std::ranges::find(graph.nodes, node, &PropertyGraphNode::id);
  const auto* from = find_node(graph, source);
  if (target == graph.nodes.end() || !from) return "The node is no longer in this FX Graph.";
  if (!fx_graph_member_node(target->kind)) return "Only FX and Merge nodes have parameters to drive.";
  if (!fx_graph_parameter_field(field)) return "That FX has no parameter a value can drive with this name.";
  const bool control = from->kind == PropertyGraphNodeKind::fx_input && control_output(graph, output);
  const bool iteration = from->kind == PropertyGraphNodeKind::fx_repeat_begin && output == kFxGraphRepeatIteration;
  if (!control && !iteration && !fx_graph_value_node(from->kind))
    return "Only value outputs (numbers, colors, on/off) drive parameters.";
  if (!control && !iteration && graph_named_outputs(from->kind) == output.empty()) return "Choose one of the node's outputs.";
  if (const auto* begin = fx_graph_iteration_source(graph, source, output)) {
    const auto inside = fx_graph_zone_nodes(graph, *begin);
    if (std::ranges::find(inside, node) == inside.end()) return "Iteration drives only the nodes inside its Repeat zone.";
  }
  auto port = fx_graph_parameter_port(*target, field);
  if (!port) {
    target->input_properties.emplace_back(field);
    port = kFxGraphMaxInputs + target->input_properties.size() - 1;
  }
  size_member_ports(*target);
  target->input_outputs.resize(target->inputs.size());
  target->inputs[*port] = source;
  target->input_outputs[*port] = std::string(output);
  return {};
}

std::string connect_fx_graph_value(NodeGraphTag& graph, const Uuid& node, std::size_t port, const Uuid& source,
                                   std::string_view output) {
  const auto target = std::ranges::find(graph.nodes, node, &PropertyGraphNode::id);
  const auto* from = find_node(graph, source);
  if (target == graph.nodes.end() || !from) return "The node is no longer in this FX Graph.";
  if (!fx_graph_value_node(target->kind)) return "Only value nodes take value inputs here.";
  if (port >= graph_input_count(*target) || !graph_input_active(target->kind, port))
    return "That value node has no such input.";
  const bool control = from->kind == PropertyGraphNodeKind::fx_input && control_output(graph, output);
  const bool iteration = from->kind == PropertyGraphNodeKind::fx_repeat_begin && output == kFxGraphRepeatIteration;
  if (!control && !iteration && !fx_graph_value_node(from->kind))
    return "Only value outputs (numbers, colors, on/off) feed value nodes.";
  if (!control && !iteration && graph_named_outputs(from->kind) == output.empty()) return "Choose one of the node's outputs.";
  if (reaches(graph, node, source)) return "That connection would make a loop.";
  if (target->inputs.size() <= port) target->inputs.resize(port + 1);
  target->input_outputs.resize(target->inputs.size());
  target->inputs[port] = source;
  target->input_outputs[port] = std::string(output);
  return {};
}

PropertyGraphNode make_fx_graph_value_node(PropertyGraphNodeKind kind, Point position) {
  PropertyGraphNode node;
  node.id = make_uuid_v7();
  node.kind = kind;
  node.position = position;
  node.input_values = graph_input_defaults(kind);
  if (kind == PropertyGraphNodeKind::curve_map) node.shape_profile = default_curve_map_profile();
  return node;
}

const PropertyGraphNode* fx_graph_input_node(const NodeGraphTag& graph) noexcept {
  const auto found = std::ranges::find(graph.nodes, PropertyGraphNodeKind::fx_input, &PropertyGraphNode::kind);
  return found == graph.nodes.end() ? nullptr : &*found;
}

Uuid add_fx_graph_control(NodeGraphTag& graph, GraphSocketDefinition socket) {
  const auto input = std::ranges::find(graph.nodes, PropertyGraphNodeKind::fx_input, &PropertyGraphNode::kind);
  if (input == graph.nodes.end() || !control_type(socket.type)) return {};
  socket.id = make_uuid_v7();
  if (socket.name.empty()) socket.name = "Control";
  if (!valid_graph_socket(socket)) return {};
  input->group_values.push_back({socket.id, socket.initial, socket.initial_y, socket.initial_z});
  graph.group_inputs.push_back(socket);
  return socket.id;
}

bool fx_graph_drives_parameters(const NodeGraphTag& graph) noexcept {
  return std::ranges::any_of(graph.nodes, [](const PropertyGraphNode& node) {
    if (!fx_graph_member_node(node.kind)) return false;
    for (std::size_t port = kFxGraphMaxInputs; port < node.inputs.size(); ++port)
      if (node.inputs[port]) return true;
    return false;
  });
}

std::span<const AnimationSample> Document::fx_graph_overrides(const Uuid& object) const noexcept {
  if (!fx_graph_overrides_) return {};
  const auto found = fx_graph_overrides_->objects.find(object);
  return found == fx_graph_overrides_->objects.end() ? std::span<const AnimationSample>{} : found->second;
}

std::optional<StyleDefinitionIntent> fx_graph_overridden_definition(const StyleDefinitionIntent& definition,
                                                                  std::span<const AnimationSample> overrides) {
  // Per-pass values (fx_graph_pass_writer) apply to their passes only (fx_graph_pass_values).
  const auto base = [&](const AnimationSample& sample) {
    return sample.owner == definition.id && !fx_graph_pass_writer_of(sample.track);
  };
  if (std::ranges::none_of(overrides, base)) return std::nullopt;
  // The FX channels write through a document; this one holds only the copy.
  thread_local Document scratch;
  scratch.style_definitions_ = std::vector<StyleDefinitionIntent>{definition};
  for (const auto& sample : overrides) {
    if (!base(sample)) continue;
    const auto binding = sample.binding ? sample.binding : bind_authored_property(sample.property);
    if (binding && binding.property->write) (void)binding.property->write(binding, scratch, definition.id, sample.value);
  }
  auto result = std::move(scratch.style_definitions_.write().front());
  scratch.style_definitions_ = std::vector<StyleDefinitionIntent>{};
  return result;
}

void apply_fx_graph_overrides(Document& document, std::span<const GraphEvaluation::FxOverride> overrides) {
  if (overrides.empty()) {
    document.set_fx_graph_overrides(nullptr);
    return;
  }
  auto values = std::make_shared<FxGraphOverrides>();
  for (const auto& driven : overrides) values->objects[driven.object].push_back(driven.sample);
  document.set_fx_graph_overrides(std::move(values));
}

bool document_drives_fx_graphs(const Document& document) noexcept {
  return std::ranges::any_of(document.appearance.style_definitions(), [](const StyleDefinitionIntent& definition) {
    return std::ranges::any_of(definition.effects, [](const EffectEntry& effect) {
      return effect.type == EffectType::fx_graph && !effect.graph.unset() && fx_graph_drives_parameters(*effect.graph);
    });
  });
}

void visit_driven_fx_graphs(const Document& document,
                            const std::function<void(const Uuid&, const StyleDefinitionIntent&, const EffectEntry&)>& visit) {
  if (!document_drives_fx_graphs(document)) return;
  std::unordered_set<std::string> seen;
  for (const auto& tag : document.appearance.style_tags()) {
    if (!tag.enabled || !document.object_of(tag.owner)) continue;
    const auto* definition = document.appearance.find_style_definition(tag.definition);
    if (!definition) continue;
    for (const auto& effect : definition->effects) {
      if (effect.type != EffectType::fx_graph || !effect.enabled || effect.graph.unset() ||
          !fx_graph_drives_parameters(*effect.graph)) continue;
      // The same Style twice on one object evaluates its graphs once.
      if (!seen.insert(tag.owner.text() + ':' + effect.id.text()).second) continue;
      visit(tag.owner, *definition, effect);
    }
  }
}

NodeGraphTag fx_graph_value_graph(const NodeGraphTag& graph) {
  NodeGraphTag values;
  values.id = graph.id;
  values.name = graph.name;
  const auto* input = fx_graph_input_node(graph);
  // Value nodes that read a Repeat Begin's Iteration are evaluated once per pass instead
  // (docs/features/fx-graph.md, section 17).
  std::unordered_set<std::string> per_pass;
  for (const auto& node : graph.nodes)
    if (fx_graph_value_node(node.kind) && fx_graph_iteration_source(graph, node.id)) per_pass.insert(node.id.text());
  const auto iteration_wire = [&](const PropertyGraphNode& node, std::size_t port) {
    const auto& wire = graph_input(node, port);
    return wire && fx_graph_iteration_source(graph, *wire, graph_input_output(node, port)) != nullptr;
  };
  // A wire from a control reads that control's Group Value instead; in pass `pass`, a wire
  // from Iteration reads that pass's number and one from a per-pass node its pass copy.
  const auto rewire = [&](PropertyGraphNode& node, std::optional<std::uint32_t> pass) {
    for (std::size_t port = 0; port < node.inputs.size(); ++port) {
      auto& wire = node.inputs[port];
      if (!wire) continue;
      if (input && *wire == input->id) {
        wire = Uuid{graph_input_output(node, port)};
        node.input_outputs[port].clear();
        continue;
      }
      if (!pass) continue;
      const auto* source = find_node(graph, *wire);
      if (source && source->kind == PropertyGraphNodeKind::fx_repeat_begin) {
        wire = fx_graph_pass_writer(source->id, *pass);
        node.input_outputs[port].clear();
      } else if (per_pass.contains(wire->text())) {
        wire = fx_graph_pass_writer(*wire, *pass);
      }
    }
  };
  for (std::size_t i = 0; input && i < graph.group_inputs.size() && i < input->group_values.size(); ++i) {
    const auto& socket = graph.group_inputs[i];
    PropertyGraphNode control;
    control.id = socket.id;
    control.kind = PropertyGraphNodeKind::group_value;
    control.integer = static_cast<std::int64_t>(socket.type);
    control.value_socket = socket;
    control.group_values = {input->group_values[i]};
    values.nodes.push_back(std::move(control));
  }
  // One write per driven member: its ports fed by `fed` (base or per-pass) wires.
  const auto make_write = [&](const PropertyGraphNode& node, bool iteration, std::optional<std::uint32_t> pass) {
    PropertyGraphNode write;
    write.id = pass ? fx_graph_pass_writer(node.id, *pass) : node.id;
    write.kind = PropertyGraphNodeKind::write_property;
    write.name = node.name;
    write.inputs.clear();  // ports follow input_properties
    for (std::size_t i = 0; i < node.input_properties.size(); ++i) {
      const auto port = kFxGraphMaxInputs + i;
      if (!graph_input(node, port) || iteration_wire(node, port) != iteration) continue;
      write.input_properties.push_back(effect_animation_property(node.id, node.input_properties[i]));
      write.inputs.push_back(node.inputs[port]);
      write.input_outputs.emplace_back(graph_input_output(node, port));
    }
    write.inputs.resize(std::max<std::size_t>(write.inputs.size(), 5));
    write.input_outputs.resize(write.inputs.size());
    rewire(write, pass);
    return write;
  };
  bool any_pass{};
  for (const auto& node : graph.nodes) {
    if (fx_graph_value_node(node.kind)) {
      if (per_pass.contains(node.id.text())) continue;
      auto copy = node;
      rewire(copy, std::nullopt);
      values.nodes.push_back(std::move(copy));
      continue;
    }
    if (!fx_graph_member_node(node.kind)) continue;
    if (auto write = make_write(node, false, std::nullopt); !write.input_properties.empty())
      values.nodes.push_back(std::move(write));
    any_pass = any_pass || !make_write(node, true, std::nullopt).input_properties.empty();
  }
  if (!any_pass) return values;
  // Per pass: Iteration as a Number, the per-pass value nodes and the writes they feed. Every
  // possible pass is expanded, so animating Iterations never changes the value graph.
  for (std::uint32_t pass = 0; pass < kMaximumRepeatIterations; ++pass) {
    for (const auto& node : graph.nodes) {
      if (node.kind == PropertyGraphNodeKind::fx_repeat_begin) {
        PropertyGraphNode number;
        number.id = fx_graph_pass_writer(node.id, pass);
        number.kind = PropertyGraphNodeKind::number;
        number.number = static_cast<double>(pass);
        values.nodes.push_back(std::move(number));
      } else if (per_pass.contains(node.id.text())) {
        auto copy = node;
        copy.id = fx_graph_pass_writer(node.id, pass);
        rewire(copy, pass);
        values.nodes.push_back(std::move(copy));
      } else if (fx_graph_member_node(node.kind)) {
        if (auto write = make_write(node, true, pass); !write.input_properties.empty())
          values.nodes.push_back(std::move(write));
      }
    }
  }
  return values;
}

bool fx_graph_node_effect(EffectType type) noexcept {
  switch (type) {
    // Containers, stored results, branch reads and Merge (its own node kind).
    case EffectType::group: case EffectType::step: case EffectType::mask:
    case EffectType::recursive_repeat: case EffectType::fx_reference:
    case EffectType::fx_graph: case EffectType::merge: case EffectType::fx_repeat: case EffectType::fx_switch:
    case EffectType::combine_channels:
    // Object graph image sources (their own node kinds).
    case EffectType::rasterize: case EffectType::object_image: case EffectType::rasterize_attribute:
    case EffectType::set_appearance:
    case EffectType::unknown:
    // Needs a file before it does anything (not addable from Add FX either).
    case EffectType::ocio_file:
      return false;
    default:
      return true;
  }
}

std::span<const FxGraphSideInput> fx_graph_side_inputs(EffectType type) noexcept {
  static constexpr FxGraphSideInput texture_blend[] = {
      {"texture_blend.source", "Source",
       "The detail texture blended into the image. While connected it replaces the Source picker; "
       "the wired image lines up with this node's input instead of being fitted to its frame."}};
  static constexpr FxGraphSideInput slope_blur[] = {
      {"slope_blur.source", "Source",
       "The height image whose slopes direct the blur. While connected it replaces the Source picker; "
       "the wired image lines up with this node's input."}};
  static constexpr FxGraphSideInput st_map[] = {
      {"st_map.source_object", "UV Source",
       "The UV map: red and green give the position each pixel reads from the image. While connected it "
       "replaces the UV Source picker and is read across the ST Map frame, like the stack's previous result."}};
  static constexpr FxGraphSideInput delta_keyer[] = {
      {"delta_keyer.clean_plate", "Clean Plate",
       "The empty screen without the subject. While connected it replaces the Clean Plate picker; the wired image "
       "lines up with this node's input."},
      {"delta_keyer.solid_source", "Solid",
       "Areas forced fully opaque (its alpha). While connected it replaces the Solid Source picker."},
      {"delta_keyer.garbage_source", "Garbage",
       "Areas forced fully transparent (its alpha). While connected it replaces the Garbage Source picker."},
      {"delta_keyer.analysis", "Analysis",
       "The image the key is measured from, for example a denoised copy of the footage; the colors still come from "
       "the Image input. Unconnected, the key is measured from the Image input."}};
  static constexpr FxGraphSideInput transition[] = {
      {"transition.luma_source", "Luma",
       "The brightness map a Luma transition reveals in order. While connected it replaces the Luma Source picker "
       "and is read across this node's frame; used when Mode is Luma and Luma is Image."}};
  static constexpr FxGraphSideInput tone[] = {
      {"tone.matte_source", "Matte",
       "The matte that limits the tone change. While connected it replaces the Matte Source picker; used when "
       "Matte is Source. The wired image lines up with this node's input."}};
  static constexpr FxGraphSideInput light_wrap[] = {
      {"light_wrap.source_object", "Light",
       "The light that wraps around the edges. While connected it replaces the Source object; used when Source is "
       "Object. The wired image lines up with this node's input."}};
  static constexpr FxGraphSideInput surface_map[] = {
      {"surface_map.source_object", "Source",
       "The image mapped onto the surface. While connected it replaces the Source object and fills the Surface Map "
       "frame; used when Source is Object."},
      {"surface_map.reflection_object", "Reflection",
       "The image reflected in Refraction mode. While connected it replaces the Reflection object and fills the "
       "reflection frame."}};
  static constexpr FxGraphSideInput lens_flare[] = {
      {"lens_flare.dirt_image", "Dirt",
       "The lens dirt the flare lights up. While connected it replaces the Dirt Image picker; the wired image lines "
       "up with this node's input, like a live Dirt source from the stack."}};
  static constexpr FxGraphSideInput lens_blur[] = {
      {"lens.source", "Aperture",
       "The aperture shape each highlight takes. While connected it replaces the Aperture artwork; the wired image "
       "is fitted into the aperture. Unconnected or transparent, the circular aperture is used."}};
  static constexpr FxGraphSideInput focus_blur[] = {
      {"focus_blur.aperture_source", "Aperture",
       "The custom bokeh shape. While connected it replaces the Aperture artwork; the wired image is fitted into the "
       "aperture. Unconnected or transparent, the iris is used."}};
  // Combine Channels (procedural-materials.md 4.1): Red is its primary input.
  static constexpr FxGraphSideInput combine_channels[] = {
      {"combine_channels.green", "Green",
       "The image whose channel Green From picks becomes the result's green channel. A Data image gives its "
       "value; a Color image gives what you see. Unconnected, green is 0."},
      {"combine_channels.blue", "Blue",
       "The image whose channel Blue From picks becomes the result's blue channel. A Data image gives its "
       "value; a Color image gives what you see. Unconnected, blue is 0."},
      {"combine_channels.alpha", "Alpha",
       "The image whose channel Alpha From picks becomes the result's alpha. A Data image gives its value; a "
       "Color image gives its coverage for Alpha. Unconnected, the result is opaque."}};
  switch (type) {
    case EffectType::combine_channels: return combine_channels;
    case EffectType::texture_blend: return texture_blend;
    case EffectType::slope_blur: return slope_blur;
    case EffectType::st_map: return st_map;
    case EffectType::delta_keyer: return delta_keyer;
    case EffectType::transition: return transition;
    case EffectType::tone: return tone;
    case EffectType::light_wrap: return light_wrap;
    case EffectType::surface_map: return surface_map;
    case EffectType::lens_flare: return lens_flare;
    case EffectType::lens_blur: return lens_blur;
    case EffectType::focus_blur: return focus_blur;
    default: return {};
  }
}

static_assert(kFxGraphMaxInputs >= 6, "Delta Keyer's image, four side inputs and Mask");

std::optional<std::size_t> fx_graph_side_input(EffectType type, std::string_view property) noexcept {
  const auto inputs = fx_graph_side_inputs(type);
  const auto found = std::ranges::find(inputs, property, &FxGraphSideInput::property);
  if (found == inputs.end()) return std::nullopt;
  return static_cast<std::size_t>(found - inputs.begin());
}

EffectType fx_graph_member_type(std::span<const EffectEntry> effects, const PropertyGraphNode& node) noexcept {
  if (!fx_graph_member_node(node.kind)) return EffectType::unknown;
  const auto found = std::ranges::find(effects, node.id, &EffectEntry::id);
  return found == effects.end() ? EffectType::unknown : found->type;
}

std::span<const std::string_view> fx_graph_mask_input_fields() noexcept {
  static const auto fields = [] {
    std::vector<std::string_view> result;
#define MASK_FIELD(TYPE, MEMBER, DEFAULT, LOW, HIGH) \
  if (mask_input_field(#MEMBER)) result.push_back("mask." #MEMBER);
#include "vecto/core/mask_fields.inc"
#undef MASK_FIELD
    return result;
  }();
  return fields;
}

bool effect_has_mask_input(const EffectEntry& effect) noexcept {
  if (effect.type == EffectType::fx_graph) return true;
  if (unmasked_member(effect.type)) return false;
  return effect.group && (effect.type == EffectType::merge || fx_graph_node_effect(effect.type));
}

const EffectEntry* fx_graph_container_of(std::span<const EffectEntry> effects, const EffectEntry& effect) noexcept {
  if (!effect.group || effect.type == EffectType::mask) return nullptr;
  const auto found = std::ranges::find(effects, *effect.group, &EffectEntry::id);
  return found != effects.end() && found->type == EffectType::fx_graph ? &*found : nullptr;
}

NodeGraphTag default_fx_graph(const Uuid& container) {
  NodeGraphTag graph;
  graph.id = container;
  graph.name = "FX Graph";
  auto input = make_fx_node(make_uuid_v7(), PropertyGraphNodeKind::fx_input, {0, 0});
  auto output = make_fx_node(make_uuid_v7(), PropertyGraphNodeKind::fx_output, {320, 0});
  output.inputs[0] = input.id;
  output.input_outputs = {std::string(kFxGraphInput)};
  graph.nodes = {std::move(input), std::move(output)};
  return graph;
}

std::size_t fx_graph_input_count(PropertyGraphNodeKind kind, EffectType member) noexcept {
  // The last input of Output, filters and Merge is the Mask input.
  switch (kind) {
    case PropertyGraphNodeKind::fx_output: return 2;
    case PropertyGraphNodeKind::fx_stage:
      // Object Image draws a document object: it has no image input.
      if (member == EffectType::object_image) return 0;
      if (member == EffectType::fx_switch) return kFxGraphSwitchInputs;
      if (unmasked_member(member)) return 1;
      return 2 + fx_graph_side_inputs(member).size();
    case PropertyGraphNodeKind::fx_merge: return 3;
    case PropertyGraphNodeKind::fx_repeat_begin: return 1;
    default: return 0;
  }
}

std::optional<std::size_t> fx_graph_mask_port(PropertyGraphNodeKind kind, EffectType member) noexcept {
  if (kind == PropertyGraphNodeKind::fx_repeat_begin || (kind == PropertyGraphNodeKind::fx_stage && unmasked_member(member)))
    return std::nullopt;
  const auto count = fx_graph_input_count(kind, member);
  if (count == 0) return std::nullopt;
  return count - 1;
}

std::string_view fx_graph_input_name(PropertyGraphNodeKind kind, std::size_t port, EffectType member) noexcept {
  if (port == fx_graph_mask_port(kind, member)) return "Mask";
  if (kind == PropertyGraphNodeKind::fx_merge) return port == kFxGraphMergeBack ? "Back" : "Front";
  if (kind == PropertyGraphNodeKind::fx_output) return "Result";
  if (member == EffectType::fx_switch) {
    static constexpr std::string_view names[kFxGraphSwitchInputs] = {"A", "B", "C", "D"};
    return port < kFxGraphSwitchInputs ? names[port] : "Image";
  }
  const auto sides = fx_graph_side_inputs(member);
  if (port > 0 && port <= sides.size()) return sides[port - 1].name;
  return member == EffectType::combine_channels ? "Red" : "Image";
}

bool valid_fx_graph(std::span<const EffectEntry> effects, const EffectEntry& container) noexcept {
  if (container.type != EffectType::fx_graph) return container.graph.unset();
  const auto& graph = *container.graph;
  if (graph.id != container.id || !graph.instance_tag.empty() || !graph.preset.empty() ||
      !graph.group_outputs.empty() || !valid_node_graph(graph)) return false;
  for (const auto& socket : graph.group_inputs)
    if (!control_type(socket.type) || !valid_graph_socket(socket)) return false;
  std::size_t inputs{}, outputs{};
  std::unordered_set<std::string> members;
  for (const auto& node : graph.nodes) {
    const bool image = fx_graph_node_kind(node.kind);
    if (!image && !fx_graph_value_node(node.kind)) return false;
    if (!node.settings_source.empty() || !node.group_definition.empty()) return false;
    if (node.kind == PropertyGraphNodeKind::fx_input) {
      ++inputs;
      // One value per control, in control order.
      if (node.group_values.size() != graph.group_inputs.size()) return false;
      for (std::size_t i = 0; i < graph.group_inputs.size(); ++i)
        if (node.group_values[i].socket != graph.group_inputs[i].id ||
            node.group_values[i].value.index() != graph.group_inputs[i].initial.index()) return false;
    } else if (!node.group_values.empty()) return false;
    if (node.kind == PropertyGraphNodeKind::fx_output) ++outputs;
    const auto count = image ? fx_graph_input_count(node.kind, fx_graph_member_type(effects, node)) : 0;
    for (std::size_t port = 0; port < node.inputs.size(); ++port) {
      const auto& input = node.inputs[port];
      if (!input) continue;
      const auto* source = find_node(graph, *input);
      if (!source || source->kind == PropertyGraphNodeKind::fx_output) return false;
      const auto output = graph_input_output(node, port);
      const bool from_control = source->kind == PropertyGraphNodeKind::fx_input && control_output(graph, output);
      const bool from_iteration = source->kind == PropertyGraphNodeKind::fx_repeat_begin && output == kFxGraphRepeatIteration;
      const bool value_source = from_control || from_iteration || fx_graph_value_node(source->kind);
      if (!image || (fx_graph_member_node(node.kind) && port >= kFxGraphMaxInputs)) {
        // Value inputs and parameter sockets take value outputs only.
        if (!value_source) return false;
        if (image && !fx_graph_parameter_field(fx_graph_parameter(node, port))) return false;
        continue;
      }
      if (port >= count || value_source) return false;
      if (source->kind == PropertyGraphNodeKind::fx_input ? output != kFxGraphInput && output != kFxGraphOriginal
          : source->kind == PropertyGraphNodeKind::fx_repeat_begin ? output != kFxGraphRepeatImage && output != kFxGraphRepeatPrevious
          : !output.empty()) return false;
    }
    if (!fx_graph_member_node(node.kind)) {
      if (image && !node.input_properties.empty()) return false;
      continue;
    }
    // One member per node: the member has the node's id.
    const auto member = std::ranges::find(effects, node.id, &EffectEntry::id);
    if (member == effects.end() || !fx_graph_member(*member, container.id)) return false;
    const bool merge = member->type == EffectType::merge;
    if (merge != (node.kind == PropertyGraphNodeKind::fx_merge)) return false;
    if (!merge && !fx_graph_node_effect(member->type) && !fx_graph_only_effect(member->type)) return false;
    members.insert(node.id.text());
  }
  if (inputs != 1 || outputs != 1) return false;
  if (!fx_graph_zone_refusal(effects, graph).empty()) return false;
  // One node per member.
  for (const auto& effect : effects)
    if (fx_graph_member(effect, container.id) && !members.contains(effect.id.text())) return false;
  return true;
}

std::string fx_graph_connection_refusal(std::span<const EffectEntry> effects, const NodeGraphTag& graph,
                                        const Uuid& target, std::size_t port, const Uuid& source,
                                        std::string_view output) {
  const auto* to = find_node(graph, target);
  const auto* from = find_node(graph, source);
  if (!to || !from) return "The node is no longer in this FX Graph.";
  if (port >= fx_graph_input_count(to->kind, fx_graph_member_type(effects, *to))) return "That node has no such image input.";
  if (from->kind == PropertyGraphNodeKind::fx_output) return "Output has no image output to connect.";
  if (!fx_graph_node_kind(from->kind)) return "Only image outputs connect to image inputs.";
  if (from->kind == PropertyGraphNodeKind::fx_input && output != kFxGraphInput && output != kFxGraphOriginal)
    return "Choose the Input or Object Original output.";
  if (from->kind == PropertyGraphNodeKind::fx_repeat_begin && output != kFxGraphRepeatImage &&
      output != kFxGraphRepeatPrevious)
    return "Iteration is a number: connect it to a parameter or a value node.";
  if (reaches(graph, target, source)) return "That connection would make a loop.";
  // Zones stay closed: the connection is tried on a copy.
  auto candidate = graph;
  auto& node = *std::ranges::find(candidate.nodes, target, &PropertyGraphNode::id);
  if (node.inputs.size() <= port) node.inputs.resize(port + 1);
  node.input_outputs.resize(node.inputs.size());
  node.inputs[port] = source;
  node.input_outputs[port] = std::string(output);
  return fx_graph_zone_refusal(effects, candidate);
}

Uuid add_fx_graph_node(std::vector<EffectEntry>& effects, const Uuid& container, EffectEntry member, Point position) {
  const auto owner = std::ranges::find(effects, container, &EffectEntry::id);
  if (owner == effects.end() || owner->type != EffectType::fx_graph) return {};
  const auto type = member.type;
  if (!fx_graph_only_effect(type) && !fx_graph_node_effect(type)) return {};
  member.group = container;
  const auto kind = type == EffectType::merge ? PropertyGraphNodeKind::fx_merge : PropertyGraphNodeKind::fx_stage;
  auto node = make_fx_node(member.id, kind, position);
  node.name = std::string(effect_type_display_name(type));
  owner->graph->nodes.push_back(std::move(node));
  // Members follow their container and its other members; their order is not semantic.
  const auto id = member.id;
  if (type == EffectType::fx_repeat) {
    // The zone's Begin, with End to its right reading Begin's Previous Image.
    auto& end = owner->graph->nodes.back();
    auto begin = make_fx_node(make_uuid_v7(), PropertyGraphNodeKind::fx_repeat_begin, position);
    end.name = "Repeat End";
    end.position.x += 480;
    end.loop_partner = begin.id;
    begin.loop_partner = id;
    end.inputs[0] = begin.id;
    end.input_outputs.resize(std::max<std::size_t>(end.input_outputs.size(), 1));
    end.input_outputs[0] = std::string(kFxGraphRepeatPrevious);
    owner->graph->nodes.push_back(std::move(begin));
  }
  auto at = owner + 1;
  while (at != effects.end() && at->group == container) ++at;
  effects.insert(at, std::move(member));
  return id;
}

bool apply_fx_graph(std::vector<EffectEntry>& effects, const Uuid& container, NodeGraphTag graph,
                    std::vector<Uuid>* removed) {
  const auto owner = std::ranges::find(effects, container, &EffectEntry::id);
  if (owner == effects.end() || owner->type != EffectType::fx_graph) return false;
  graph.id = container;
  // A Repeat pair is deleted together, with the wires its nodes fed.
  std::unordered_set<std::string> unpaired;
  for (const auto& node : graph.nodes)
    if (!node.loop_partner.empty() && !find_node(graph, node.loop_partner)) unpaired.insert(node.id.text());
  if (!unpaired.empty()) {
    std::erase_if(graph.nodes, [&](const PropertyGraphNode& node) { return unpaired.contains(node.id.text()); });
    for (auto& node : graph.nodes)
      for (std::size_t port = 0; port < node.inputs.size(); ++port)
        if (node.inputs[port] && unpaired.contains(node.inputs[port]->text())) {
          node.inputs[port].reset();
          if (port < node.input_outputs.size()) node.input_outputs[port].clear();
        }
  }
  normalize_values(graph);
  fx_groups_prune(graph);
  std::unordered_set<std::string> kept;
  for (const auto& node : graph.nodes)
    if (fx_graph_member_node(node.kind)) kept.insert(node.id.text());
  auto candidate = effects;
  std::unordered_set<std::string> gone;
  for (const auto& effect : candidate)
    if (fx_graph_member(effect, container) && !kept.contains(effect.id.text())) gone.insert(effect.id.text());
  std::erase_if(candidate, [&](const EffectEntry& effect) {
    return gone.contains(effect.id.text()) ||
        (effect.type == EffectType::mask && effect.mask_target && gone.contains(effect.mask_target->text()));
  });
  const auto updated = std::ranges::find(candidate, container, &EffectEntry::id);
  updated->graph = std::move(graph);
  if (!valid_fx_graph(candidate, *updated)) return false;
  if (removed) for (const auto& id : gone) removed->emplace_back(id);
  effects = std::move(candidate);
  return true;
}

Uuid retarget_fx_graph_output(std::vector<EffectEntry>& effects, const Uuid& member, bool input) {
  const auto found = std::ranges::find(effects, member, &EffectEntry::id);
  if (found == effects.end()) return {};
  const auto* owner = fx_graph_container_of(effects, *found);
  if (!owner) return {};
  const auto container = std::ranges::find(effects, owner->id, &EffectEntry::id);
  auto& graph = container->graph.write();
  const auto* node = find_node(graph, member);
  const auto output = std::ranges::find(graph.nodes, PropertyGraphNodeKind::fx_output, &PropertyGraphNode::kind);
  if (!node || output == graph.nodes.end()) return {};
  std::optional<Uuid> source = member;
  std::string socket;
  if (input) {
    source = graph_input(*node, 0);
    socket = std::string(graph_input_output(*node, 0));
  }
  output->inputs[0] = source;
  output->input_outputs.resize(std::max<std::size_t>(output->input_outputs.size(), 1));
  output->input_outputs[0] = std::move(socket);
  container->enabled = true;
  container->group_composition = EffectGroupComposition::replace;
  container->group_opacity = 1;
  container->opacity = 1;
  container->blend_mode = EffectBlendMode::normal;
  return container->id;
}

void remap_fx_graph(NodeGraphTag& graph, const Uuid& container,
                    const std::function<const Uuid*(const Uuid&)>& renamed) {
  graph.id = container;
  for (auto& node : graph.nodes) {
    if (const auto* id = renamed(node.id)) node.id = *id;
    if (!node.loop_partner.empty())
      if (const auto* id = renamed(node.loop_partner)) node.loop_partner = *id;
    for (auto& input : node.inputs)
      if (input) if (const auto* id = renamed(*input)) input = *id;
  }
  // Node groups (fx_graph_groups.hpp) name their members and boundary outputs by node id.
  for (auto& group : graph.fx_groups) {
    for (auto& member : group.nodes)
      if (const auto* id = renamed(member)) member = *id;
    for (auto* sockets : {&group.inputs, &group.outputs})
      for (auto& socket : *sockets)
        if (const auto* id = renamed(socket.node)) socket.node = *id;
  }
}

}  // namespace vecto::core
