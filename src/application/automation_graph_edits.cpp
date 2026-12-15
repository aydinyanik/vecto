#include "vecto/core/graph_shader.hpp"
#include "automation_graph_support.hpp"
#include "vecto/core/animation.hpp"
#include "vecto/core/automation_graphs.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/effect_commands.hpp"
#include "vecto/core/data_source_commands.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/fx_graph.hpp"
#include "vecto/core/graph_effects.hpp"
#include "vecto/core/graph_node_fields.hpp"
#include "vecto/core/graph_profiles.hpp"
#include "vecto/core/node_graph_commands.hpp"
#include "vecto/core/node_graph_groups.hpp"
#include "vecto/core/node_graph_lists.hpp"
#include "vecto/core/node_graph_loops.hpp"
#include "vecto/core/node_graph_native.hpp"
#include "vecto/core/node_graph_tracking.hpp"
#include "vecto/core/node_presets.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/spatial.hpp"
#include "vecto/core/graph_image_outputs.hpp"
#include "vecto/core/material_commands.hpp"
#include "vecto/core/material_object.hpp"

#include <algorithm>
#include <cmath>
#include <unordered_set>
#include "vecto/core/property_graph_node_kind.hpp"

// API-020: graph edits through the desktop's NodeGraphCommands over explicit graph refs, node IDs and typed
// addresses; nodes and connections take the graph editor's route (an edited copy of the graph tag through
// replace_node_graph). One undo step per edit; refusals change nothing (docs/slices/API-020-graphs.md).
namespace vecto::core {
namespace {
using Refusal = std::optional<LifecycleRefusal>;
using K = GraphEditKind;
LifecycleRefusal invalid(std::string message) { return {"invalid_request", std::move(message)}; }
constexpr std::size_t kNoPort = static_cast<std::size_t>(-1);

std::unordered_set<std::uint32_t> graph_ids(const Document& document) {
  std::unordered_set<std::uint32_t> ids;
  for (const auto& id : document.visible_order())
    if (const auto* object = document.object_of(id))
      for (const auto& graph : object->node_graphs) ids.insert(graph.id.handle());
  return ids;
}
// The value converted to the address type's alternative (JSON numbers arrive as doubles).
std::optional<AnimationValue> typed(AnimationValue value, AnimationValueType type) {
  if (type == AnimationValueType::integer) {
    if (const auto* n = std::get_if<double>(&value); n && std::isfinite(*n) && std::floor(*n) == *n &&
        *n >= -2147483648.0 && *n <= 2147483647.0) {
      value = static_cast<std::int64_t>(*n);
    }
  }
  const bool fits = (type == AnimationValueType::number && std::holds_alternative<double>(value)) ||
      (type == AnimationValueType::integer && std::holds_alternative<std::int64_t>(value)) ||
      (type == AnimationValueType::boolean && std::holds_alternative<bool>(value)) ||
      (type == AnimationValueType::text && std::holds_alternative<std::string>(value)) ||
      // An object reference (an FX node's source): its ID, or empty for none.
      (type == AnimationValueType::optional_reference && std::holds_alternative<std::string>(value)) ||
      (type == AnimationValueType::color && std::holds_alternative<Color>(value));
  return fits ? std::optional{std::move(value)} : std::nullopt;
}
// Whether `target` feeds `from` (directly or upstream) in `graph`.
bool upstream(const NodeGraphTag& graph, const PropertyGraphNode& from, const Uuid& target) {
  std::vector<const PropertyGraphNode*> stack{&from};
  std::unordered_set<std::uint32_t> seen;
  while (!stack.empty()) {
    const auto* node = stack.back();
    stack.pop_back();
    if (node->id == target) return true;
    if (!seen.insert(node->id.handle()).second) continue;
    for (const auto& input : node->inputs)
      if (input) if (const auto* source = graph_node(graph, *input)) stack.push_back(source);
  }
  return false;
}
}  // namespace

GraphEditReceipt AutomationCommands::edit_graphs(const AutomationState& expected, const GraphEditRequest& request) {
  auto& session = editor_.session_;
  auto& graphs = editor_.node_graphs;
  GraphEditReceipt receipt;
  const auto finish = [&](Refusal refusal = std::nullopt) {
    receipt.refusal = std::move(refusal);
    receipt.state = state();
    return receipt;
  };
  const auto fail = [&](std::string code, std::string message) {
    return finish(LifecycleRefusal{std::move(code), std::move(message)});
  };
  const auto unchanged = [&] { receipt.committed = true; return finish(); };
  const auto refused = [&] {
    return finish(LifecycleRefusal{"refused_targets", "One or more targets cannot be edited; nothing changed"});
  };
  if (auto refusal = edit_precondition(expected)) return finish(std::move(refusal));
  const auto& document = session.document;
  const auto kind = request.kind;
  const auto locked = [&](const Uuid& id) {
    return document.effective_lock(id, LockScope::full_branch) || document.effective_lock(id, LockScope::transform);
  };
  // An existing, unlocked object; refusals are recorded per name.
  const auto owner = [&](const std::string& name, const std::string& property = {}) -> std::optional<Uuid> {
    const auto id = automation_graph::object(document, name);
    if (!id) receipt.refused.push_back({name, property, "not_found"});
    else if (locked(*id)) receipt.refused.push_back({name, property, "locked"});
    else return id;
    return std::nullopt;
  };
  const auto addresses = [&](std::size_t limit, auto&& accept) -> std::optional<std::vector<AnimationPropertyAddress>> {
    if (request.addresses.empty() || request.addresses.size() > limit) return std::nullopt;
    std::vector<AnimationPropertyAddress> result;
    for (const auto& spec : request.addresses) {
      if (spec.property.empty() || spec.property.size() > 512) { receipt.refused.push_back({spec.target, spec.property, "not_applicable"}); continue; }
      if (const auto id = owner(spec.target, spec.property)) {
        if (accept(*id, spec.property)) result.push_back({*id, spec.property});
        else receipt.refused.push_back({spec.target, spec.property, "not_applicable"});
      }
    }
    return result;
  };
  const auto before_graphs = graph_ids(document);
  const auto history = session.history_revision;
  const auto selection = session.selection;
  ActionResult result{true, {}};
  std::optional<NodeGraphRef> edited;  // node kinds: the graph whose new nodes are reported
  std::optional<Uuid> created_item;    // add_list_item
  std::vector<Uuid> nodes_before;
  std::string cycle_prefix;

  if (kind == K::add_graph) {
    if (request.targets.empty() || request.targets.size() > kGraphTargets) return fail("limit_exceeded", "Name 1 to 16 objects");
    std::vector<Uuid> targets;
    for (const auto& name : request.targets)
      if (const auto id = owner(name)) {
        if (std::ranges::find(targets, *id) != targets.end()) return finish(invalid("An object is listed twice"));
        targets.push_back(*id);
      }
    if (!receipt.refused.empty()) return refused();
    // Add Node Graph acts on the selection: the targets become its context (API-008's pattern).
    session.selection.ordered = targets;
    session.selection.primary = targets.front();
    session.selection.range_anchor = targets.front();
    session.selection.view_nodes.clear();
    result = graphs.add_node_graphs();
  } else if (kind == K::apply_preset || kind == K::link) {
    const auto* preset = kind == K::apply_preset ? find_node_preset(request.preset) : nullptr;
    if (kind == K::apply_preset && !preset) return fail("unknown_preset", "No Node FX preset " + request.preset);
    const auto targets = addresses(kGraphTargets, [&](const Uuid& id, const std::string& property) {
      return kind == K::link ? property_link_target(document, id, property).has_value()
                             : node_preset_supports(document, id, property, request.preset);
    });
    if (!targets) return fail("limit_exceeded", "Name 1 to 16 addresses");
    if (!receipt.refused.empty()) return refused();
    result = kind == K::link ? graphs.link_property(*targets) : graphs.apply_node_preset(*targets, request.preset, request.flag);
  } else if (kind == K::link_data) {
    // Link to Data Source (data-sources.md 8): one undo step over every address.
    if (!document.data.find(request.data_link.source)) return fail("not_found", "No Data Source");
    const auto targets = addresses(kGraphTargets, [&](const Uuid& id, const std::string& property) {
      return data_link_target(document, id, property).has_value();
    });
    if (!targets) return fail("limit_exceeded", "Name 1 to 16 addresses");
    if (!receipt.refused.empty()) return refused();
    std::vector<DataLinkRequest> links;
    for (const auto& target : *targets) links.push_back({target.owner, target.property});
    // Fixed Row off (9.8): a Data Source Field by route, the same command as the picker's.
    result = request.data_rows_per_clone
        ? editor_.data_sources.link_per_clone(links, request.data_link)
        : editor_.data_sources.link(links, request.data_link,
                                    request.data_rows_per_object ? DataLinkRows::one_per_object : DataLinkRows::same);
  } else if (kind == K::set_values) {
    if (request.addresses.empty() || request.addresses.size() > kGraphValueTargets) return fail("limit_exceeded", "Name 1 to 64 addresses");
    if (!request.value) return finish(invalid("set_values needs a value"));
    std::vector<AnimationPropertyAddress> targets;
    std::optional<AnimationValue> value;
    for (const auto& spec : request.addresses) {
      std::optional<Uuid> id = automation_graph::object(document, spec.target);
      if (!id) for (const auto& group : document.node_groups()) if (group.id.text() == spec.target) id = group.id;
      // A Material's graph values (shader-graph.md 12).
      if (!id) id = automation_graph::material(document, spec.target);
      if (!id || !automation_graph::known_address(document, *id, spec.property)) { receipt.refused.push_back({spec.target, spec.property, "not_found"}); continue; }
      if (document.object_of(*id) && locked(*id)) { receipt.refused.push_back({spec.target, spec.property, "locked"}); continue; }
      const AnimationPropertyAddress address{*id, spec.property};
      const auto type = animatable_property_type(document, *id, spec.property);
      if (!type || !animation_component_editable(document, address)) { receipt.refused.push_back({spec.target, spec.property, "not_applicable"}); continue; }
      auto converted = typed(*request.value, *type);
      if (!converted || (value && converted->index() != value->index()) || !valid_graph_parameter(document, address, *converted))
        return fail("invalid_value", "The value does not fit " + spec.property);
      value = std::move(converted);
      targets.push_back(address);
    }
    if (!receipt.refused.empty()) return refused();
    result = graphs.edit_graph_values(targets, *value);
  } else if (kind >= K::link_source) {
    if (request.graphs.empty() || request.graphs.size() > kGraphTargets) return fail("limit_exceeded", "Name 1 to 16 link graphs");
    std::vector<NodeGraphRef> links;
    std::optional<Uuid> source;
    if (kind == K::link_source && request.source && !request.source->empty()) {
      source = automation_graph::object(document, *request.source);
      if (!source) return fail("not_found", "No object " + *request.source);
    }
    for (const auto& spec : request.graphs) {
      std::string code;
      const auto ref = automation_graph::resolve(document, spec, code);
      const auto link = ref && ref->path.empty() ? property_link(document, ref->owner, *node_graph(document, *ref)) : std::nullopt;
      if (!ref) receipt.refused.push_back({spec.owner, spec.graph, code});
      else if (!link) receipt.refused.push_back({spec.owner, spec.graph, "not_applicable"});
      else if (locked(ref->owner)) receipt.refused.push_back({spec.owner, spec.graph, "locked"});
      else if (kind == K::link_source_property) {
        const auto target = property_link_target(document, ref->owner, link->target);
        const auto sources = target && link->source ? property_link_sources(document, ref->owner, *target, *link->source)
                                                    : std::vector<PropertyLinkSource>{};
        if (std::ranges::find(sources, request.property, &PropertyLinkSource::id) == sources.end())
          receipt.refused.push_back({spec.owner, spec.graph, "not_applicable"});
        else links.push_back(*ref);
      } else links.push_back(*ref);
    }
    if (!receipt.refused.empty()) return refused();
    if (kind == K::link_source) { result = graphs.set_link_source(links, source); cycle_prefix = "Link rejected"; }
    else if (kind == K::link_source_property) { result = graphs.set_link_source_property(links, request.property); cycle_prefix = "Link rejected"; }
    else if (kind == K::link_mode) result = graphs.set_link_mode(links, request.mode);
    else if (kind == K::link_reset) result = graphs.reset_link_offsets(links);
    else if (kind == K::link_reverse) { result = graphs.reverse_property_links(links); cycle_prefix = "Link rejected"; }
    else result = graphs.disconnect_property_links(links);
  } else {
    // One graph ref: graph tag and node kinds.
    if (request.graphs.size() != 1) return finish(invalid("Name exactly one graph"));
    std::string code;
    const auto ref = automation_graph::resolve(document, request.graphs.front(), code);
    if (!ref) return fail(code, "No such object or graph");
    if (locked(ref->owner)) return fail("locked", "The graph's object is locked");
    const auto& graph = *node_graph(document, *ref);
    const auto& tags = document.object_of(ref->owner)->node_graphs;
    const auto destination = [&]() -> std::optional<Uuid> {
      const auto id = owner(request.destination);
      if (!receipt.refused.empty()) return std::nullopt;
      return id;
    };
    // Explicit node IDs of the graph (unknown IDs refuse the call).
    std::vector<Uuid> ids;
    if (request.nodes.size() > kGraphEditNodes) return fail("limit_exceeded", "Name at most 256 nodes");
    for (const auto& name : request.nodes) {
      const auto* node = automation_graph::node(graph, name);
      if (!node) return fail("unknown_node", "The graph has no node " + name);
      if (std::ranges::find(ids, node->id) != ids.end()) return finish(invalid("A node is listed twice"));
      ids.push_back(node->id);
    }
    const auto one_node = [&] { return ids.size() == 1; };
    const bool node_kind = kind >= K::add_node && kind <= K::disconnect;
    if (node_kind && !graph.instance_tag.empty()) return fail("not_applicable", "Make the graph instance unique to edit its nodes");
    if (node_kind) { edited = ref; for (const auto& node : graph.nodes) nodes_before.push_back(node.id); }
    const auto position = [&] {
      if (request.position) return *request.position;
      if (graph.nodes.empty()) return Point{40, 50};
      const auto right = std::ranges::max_element(graph.nodes, {}, [](const PropertyGraphNode& n) { return n.position.x; });
      return Point{right->position.x + 300, right->position.y};
    };
    switch (kind) {
      case K::remove_graph:
        if (!ref->path.empty()) return fail("not_applicable", "Only attached graphs are removed");
        result = graphs.remove_node_graph(*ref);
        break;
      case K::move_graph: {
        if (!ref->path.empty() || !request.index) return finish(invalid("move_graph names an attached graph and an index"));
        if (*request.index >= tags.size()) return fail("out_of_range", "index is past the end of the graph stack");
        const auto at = static_cast<std::size_t>(std::ranges::find(tags, ref->tag, &NodeGraphTag::id) - tags.begin());
        if (at == *request.index) return unchanged();
        result = graphs.move_node_graph(*ref, *request.index);
        break;
      }
      case K::transfer_graph:
      case K::instance_graph: {
        if (!ref->path.empty()) return fail("not_applicable", "Only attached graphs move between objects");
        const auto to = destination();
        if (!to) return refused();
        if (*to == ref->owner && !(kind == K::transfer_graph && request.flag)) return finish(invalid("destination is the graph's own object"));
        result = kind == K::instance_graph ? graphs.instance_node_graph(*ref, *to) : graphs.transfer_node_graph(*ref, *to, request.flag);
        break;
      }
      case K::make_graph_unique:
        if (graph.instance_tag.empty()) return unchanged();
        result = graphs.make_node_graph_unique(*ref);
        break;
      case K::add_node: {
        const auto catalog = graph_catalog();
        const auto entry = std::ranges::find_if(catalog, [&](const GraphCatalogEntry& e) {
          // A kind whose only native type is itself (particle and Material graph nodes) needs no type.
          return e.kind == request.kind_id && (e.type == request.type || (request.type.empty() && e.type == e.kind));
        });
        if (entry == catalog.end()) return fail("unknown_kind", "No creatable node " + request.kind_id + (request.type.empty() ? "" : " / " + request.type));
        if (request.name.size() > kGraphNameBytes) return fail("limit_exceeded", "Names are limited to 256 bytes");
        // An FX or Merge node comes with its member, as the panel's Image menu makes it.
        if (fx_graph_member_node(entry->node.kind)) {
          // Inside a group: Rasterize only, whose member belongs to the group's definition.
          const auto type = parse_effect_type(entry->node.native_type);
          if (!ref->path.empty() && !graph_group_member_effect(type))
            return fail("not_applicable", "Only Rasterize and Set Appearance go inside a group; FX nodes go in an attached graph");
          const auto authored = graph_authored_ref(document, *ref);
          result = editor_.effects.add_graph_fx_node(authored.owner, authored.tag, type, position());
          break;
        }
        // Set Appearance comes with the member that holds its fills and strokes.
        if (entry->node.kind == PropertyGraphNodeKind::set_appearance) {
          // Inside a group the member belongs to the group's definition (graph_effects.hpp).
          const auto authored = graph_authored_ref(document, *ref);
          result = editor_.effects.add_graph_fx_node(authored.owner, authored.tag, EffectType::set_appearance, position());
          break;
        }
        // The add menu's construction of the chosen node.
        PropertyGraphNode node;
        node.id = make_uuid_v7();
        node.kind = entry->node.kind;
        node.input_values = graph_input_defaults(node.kind);
        if (node.kind == PropertyGraphNodeKind::curve_map) node.shape_profile = default_curve_map_profile();
        if (graph_is_native(node.kind) && !configure_graph_native(node, entry->node.native_type))
          return fail("operation_failed", "Cannot configure the native node");
        node.position = position();
        node.name = request.name;
        // A free output name when none is given; the graph's first output is Main.
        if (node.kind == PropertyGraphNodeKind::fx_output) {
          const auto made = make_image_output(graph, node.position, request.name);
          if (request.name.empty()) node.name = made.name;
          node.boolean_values = made.boolean_values;
        }
        auto replacement = graph;
        if (node.kind == PropertyGraphNodeKind::loop_begin) {
          auto pair = make_graph_loop(node.position);
          pair.first.name = request.name;
          replacement.nodes.push_back(std::move(pair.first));
          replacement.nodes.push_back(std::move(pair.second));
        } else {
          configure_graph_group(document, node);
          configure_graph_properties(document, ref->owner, node);
          replacement.nodes.push_back(std::move(node));
        }
        result = graphs.replace_node_graph(*ref, std::move(replacement));
        break;
      }
      case K::set_gradient: {
        // A Gradient Ramp's stops (shader-graph.md 12): ids keep stops (and their keys), new
        // stops get new ids; at least one stop, offsets 0..1.
        if (!one_node()) return finish(invalid("set_gradient names one Gradient Ramp node"));
        auto replacement = graph;
        auto* node = graph_node(replacement, ids.front());
        if (!node || node->kind != PropertyGraphNodeKind::shader_gradient_ramp)
          return fail("not_applicable", "set_gradient takes a Gradient Ramp node of a Material graph");
        std::vector<GradientStop> stops;
        for (const auto& given : request.stops) {
          GradientStop stop;
          stop.id = given.id.empty() ? make_uuid_v7() : Uuid{given.id};
          if (!given.id.empty() && std::ranges::find(node->gradient_stops, stop.id, &GradientStop::id) == node->gradient_stops.end())
            return fail("not_found", "No stop " + given.id + " on this Gradient Ramp");
          stop.offset = given.offset;
          stop.color = given.color;
          stop.interpolation = given.interpolation;
          stop.midpoint = given.midpoint;
          stops.push_back(stop);
        }
        if (!valid_shader_ramp(stops))
          return finish(invalid("stops: 1 to 64 stops, unique ids, offsets 0..1, valid colors and midpoints"));
        node->gradient_stops = std::move(stops);
        result = graphs.replace_node_graph(*ref, std::move(replacement));
        break;
      }
      case K::set_texture_source: {
        // Routed through the Material command the Attributes source button uses (5.5).
        if (!one_node()) return finish(invalid("set_texture_source names one texture node"));
        static constexpr std::array<std::string_view, 6> kinds{"none",  "image", "artboard", "group",
                                                               "material_channel", "imported"};
        const auto at = std::ranges::find(kinds, request.texture_kind);
        if (at == kinds.end())
          return finish(invalid("texture_kind is none, image, artboard, group, material_channel or imported"));
        const auto* node = graph_node(graph, ids.front());
        if (!document.surface_materials.graph(ref->owner) || !node || !graph_shader_texture(node->kind))
          return fail("not_applicable", "set_texture_source takes an Image Texture or Canvas Texture node of a Material graph");
        GraphTextureSource source;
        source.kind = static_cast<GraphTextureSourceKind>(at - kinds.begin());
        if (request.texture_file && source.kind != GraphTextureSourceKind::image)
          return finish(invalid("A file path takes texture_kind image"));
        if (source.kind != GraphTextureSourceKind::none && !request.texture_file) {
          if (!is_uuid_v7(request.texture_target)) return finish(invalid("texture_target is an object ID"));
          source.target = Uuid{request.texture_target};
        }
        if (source.kind == GraphTextureSourceKind::material_channel) {
          if (request.texture_channel.empty() || request.texture_channel.size() > 64)
            return finish(invalid("texture_channel names a Material object channel"));
          source.channel = request.texture_channel;
        }
        if (source.kind == GraphTextureSourceKind::imported) source.texture = request.texture_index;
        const auto changed = editor_.materials.set_graph_texture(ref->owner, node->id, std::move(source),
                                                                 request.texture_file.get());
        if (!changed.ok) return fail("invalid_source", changed.message);
        result = changed;
        break;
      }
      case K::calculate_texture_frames:
      case K::reload_texture: {
        // Routed through the Material commands the Image Texture's Calculate and Reload use.
        if (ids.empty()) return finish(invalid("Name the Image Texture nodes"));
        if (!document.surface_materials.graph(ref->owner))
          return fail("not_applicable", "Calculate and Reload take Image Texture nodes of a Material graph");
        std::vector<Uuid> nodes;
        for (const auto& id : ids) {
          const auto* node = graph_node(graph, id);
          if (!node || node->kind != PropertyGraphNodeKind::shader_image_texture)
            return fail("not_applicable", "Calculate and Reload take Image Texture nodes");
          nodes.push_back(node->id);
        }
        const auto changed = request.kind == K::calculate_texture_frames
            ? editor_.materials.calculate_texture_frames(ref->owner, nodes)
            : editor_.materials.reload_graph_textures(ref->owner, nodes, request.prepare_texture);
        if (!changed.ok) return fail("invalid_source", changed.message);
        result = changed;
        break;
      }
      case K::rename_node: {
        if (!one_node()) return finish(invalid("rename_node names one node"));
        if (request.name.size() > kGraphNameBytes) return fail("limit_exceeded", "Names are limited to 256 bytes");
        auto replacement = graph;
        graph_node(replacement, ids.front())->name = request.name;
        result = graphs.replace_node_graph(*ref, std::move(replacement), true);
        break;
      }
      case K::set_settings_on_card:
        // "Show Settings on Card" (MAT-010c): display state, never animated.
        if (ids.empty()) return finish(invalid("Name the nodes whose cards show their settings"));
        if (!request.value || !std::holds_alternative<bool>(*request.value)) return finish(invalid("value is a Boolean"));
        result = graphs.set_graph_nodes_settings_on_card(*ref, ids, std::get<bool>(*request.value));
        break;
      case K::set_image_output: {
        // An Image Output's structure (procedural-materials.md 5): Interpretation and Main.
        if (!one_node()) return finish(invalid("set_image_output names one Image Output node"));
        auto replacement = graph;
        auto* node = graph_node(replacement, ids.front());
        if (!node || node->kind != PropertyGraphNodeKind::fx_output)
          return fail("not_applicable", "set_image_output takes an Image Output node");
        if (!request.interpretation && !request.main && !request.precision && !request.normal)
          return finish(invalid("Give interpretation, main, precision and/or normal"));
        if (request.normal) {
          // A Material Normal channel's convention (procedural-materials.md 8).
          const auto convention = parse_normal_map_enum<NormalMapConvention>(*request.normal);
          if (!convention) return finish(invalid("normal is opengl or directx"));
          set_image_output_normal_convention(*node, *convention);
        }
        if (request.interpretation) {
          // Data RGB keeps three numbers (MAT-005e).
          const auto interpretation = parse_image_output_mode(*request.interpretation);
          if (!interpretation) return finish(invalid("interpretation is color, data or data_rgb"));
          node->integer = *interpretation;
        }
        if (request.precision) {
          if (*request.precision != 8 && *request.precision != 16) return finish(invalid("precision is 8 or 16"));
          set_image_output_precision(*node, *request.precision == 8 ? ImageOutputPrecision::bits8 : ImageOutputPrecision::bits16);
        }
        if (request.main) {
          if (!*request.main) return fail("not_applicable", "A graph keeps a Main output: make another output Main instead");
          set_main_image_output(replacement, ids.front());
        }
        result = graphs.replace_node_graph(*ref, std::move(replacement));
        break;
      }
      case K::set_image_source: {
        // A Rasterize, Rasterize Attribute or Object Image node's Interpretation (procedural-materials.md
        // 14.2), and the attribute a Rasterize Attribute node draws (4.1).
        if (!one_node()) return finish(invalid("set_image_source names one Rasterize or Object Image node"));
        auto replacement = graph;
        auto* node = graph_node(replacement, ids.front());
        const auto members = graph_effects(graph);
        const auto member = node ? std::ranges::find(members, node->id, &EffectEntry::id) : members.end();
        const bool source = node && (node->kind == PropertyGraphNodeKind::fx_rasterize ||
                                     (node->kind == PropertyGraphNodeKind::fx_stage && member != members.end() &&
                                      member->type == EffectType::object_image));
        if (!source) return fail("not_applicable", "set_image_source takes a Rasterize or Object Image node");
        if (!request.interpretation && !request.attribute) return finish(invalid("Give interpretation or attribute"));
        if (request.attribute) {
          if (member == members.end() || member->type != EffectType::rasterize_attribute)
            return fail("not_applicable", "attribute takes a Rasterize Attribute node");
          if (!valid_graph_string(*request.attribute)) return fail("limit_exceeded", "That attribute name is too long");
          node->string_values[0] = *request.attribute;
        }
        if (request.interpretation) {
          const auto interpretation = parse_image_output_interpretation(*request.interpretation);
          if (!interpretation) return finish(invalid("interpretation is color or data"));
          node->integer = static_cast<std::int64_t>(*interpretation);
        }
        result = graphs.replace_node_graph(*ref, std::move(replacement));
        break;
      }
      case K::set_reference: {
        // The Reference row of a node's card and of the node inspector: the object a property
        // Read/Write, query or object-reading modifier node works on. Every named node takes it
        // in one undo step, as the inspector edits every selected node of the kind.
        if (ids.empty()) return finish(invalid("set_reference names at least one node"));
        if (request.reference_object.has_value() == request.reference_path.has_value())
          return finish(invalid("Give either object or relative_path"));
        std::optional<Uuid> target;
        std::optional<std::vector<std::string>> path;
        if (request.reference_object && !request.reference_object->empty()) {
          target = automation_graph::object(document, *request.reference_object);
          if (!target) return fail("not_found", "No object " + *request.reference_object);
        }
        if (request.reference_path) {
          path = parse_graph_reference_path(*request.reference_path);
          if (!path) return finish(invalid("relative_path starts with Owner, followed by /Parent or /Child(\"Name\") steps"));
        }
        auto replacement = graph;
        for (const auto& id : ids) {
          auto* node = graph_node_settings(replacement, id);
          if (!node || !graph_node_has_target(*node))
            return fail("not_applicable", "set_reference takes nodes with an object reference");
          // A track node's reference is its tracker, chosen together with the track.
          if (graph_samples_track(node->kind))
            return fail("not_applicable", "A track node reads a track, not an object reference");
          if (node->kind == PropertyGraphNodeKind::sample_field && target && !document.find_field(*target))
            return fail("not_applicable", "Sample Field requires a Field object");
          if (node->kind == PropertyGraphNodeKind::shader_camera_projection && target && !camera_of(document, *target))
            return fail("not_applicable", "Camera Projection requires a Camera object");
          // Switching the mode keeps the other mode's stored target or path, as the card does.
          if (path) {
            node->reference.absolute = false;
            node->reference.path = *path;
          } else {
            node->reference.absolute = true;
            node->reference.target = target.value_or(Uuid{});
          }
        }
        cycle_prefix = "Connection rejected";
        result = graphs.replace_node_graph(*ref, std::move(replacement));
        break;
      }
      case K::add_material_channel: {
        // The Material channel list's Add Channel (procedural-materials.md 8): a constant of the
        // Material's geometry into a new Image Output; Emissive and Opacity get their presets.
        if (!is_material(document, ref->owner)) return fail("not_applicable", "add_material_channel takes a Material's graph");
        if (request.name.size() > kGraphNameBytes) return fail("limit_exceeded", "Names are limited to 256 bytes");
        auto preset = material_channel_preset(request.name);
        if (request.interpretation) {
          const auto interpretation = parse_image_output_interpretation(*request.interpretation);
          if (!interpretation) return finish(invalid("interpretation is color or data"));
          preset.interpretation = *interpretation;
        }
        auto replacement = graph;
        if (add_material_channel(replacement, preset).empty()) return fail("operation_failed", "Cannot add the channel");
        result = graphs.replace_node_graph(*ref, std::move(replacement));
        break;
      }
      case K::move_image_output: {
        // Channel order (procedural-materials.md 8): the place among the graph's Image Outputs.
        if (!one_node() || !request.index) return finish(invalid("move_image_output names one Image Output node and an index"));
        auto replacement = graph;
        if (!move_image_output(replacement, ids.front(), *request.index))
          return fail("not_applicable", "move_image_output takes an Image Output node and an index within the outputs");
        if (replacement == graph) return unchanged();
        result = graphs.replace_node_graph(*ref, std::move(replacement));
        break;
      }
      case K::set_graph_output: {
        // Object Image reads the lower graph's output of this name (empty: its Source object).
        if (!one_node()) return finish(invalid("set_graph_output names one Object Image node"));
        if (request.name.size() > kGraphNameBytes) return fail("limit_exceeded", "Names are limited to 256 bytes");
        auto replacement = graph;
        auto* node = graph_node(replacement, ids.front());
        if (!node || node->kind != PropertyGraphNodeKind::fx_stage)
          return fail("not_applicable", "set_graph_output takes an Object Image node");
        node->string_values[0] = request.name;
        result = graphs.replace_node_graph(*ref, std::move(replacement));
        break;
      }
      case K::delete_nodes: {
        if (ids.empty()) return finish(invalid("Name the nodes to delete"));
        auto replacement = graph;  // the panel's Delete
        const auto removed = graph_loop_selection(replacement, ids);
        std::erase_if(replacement.nodes, [&](const PropertyGraphNode& node) {
          return std::ranges::find(removed, node.id) != removed.end() && node.kind != PropertyGraphNodeKind::group_input &&
              node.kind != PropertyGraphNodeKind::group_output;
        });
        for (auto& node : replacement.nodes) for (auto& input : node.inputs)
          if (input && !graph_node(replacement, *input)) input.reset();
        result = graphs.replace_node_graph(*ref, std::move(replacement));
        break;
      }
      case K::duplicate_nodes:
        if (ids.empty()) return finish(invalid("Name the nodes to duplicate"));
        result = graphs.duplicate_graph_nodes(*ref, ids, request.position.value_or(Point{40, 40}), request.flag);
        break;
      case K::make_nodes_unique:
        if (ids.empty()) return finish(invalid("Name the node instances"));
        result = graphs.make_graph_nodes_unique(*ref, ids);
        break;
      case K::arrange_nodes: {
        // The editor's Arrange: the named nodes, or every node when none are named. Positions only.
        if (ids.size() == 1) return finish(invalid("Name two or more nodes to arrange, or none to arrange all"));
        auto replacement = graph;
        const GraphNodeExtentOf estimate = [](const PropertyGraphNode&) { return GraphNodeExtent{220, 110}; };
        if (!arrange_graph_nodes(replacement, ids, request.extent ? request.extent : estimate, request.arrange))
          return unchanged();
        result = graphs.replace_node_graph(*ref, std::move(replacement), true);
        break;
      }
      case K::group_nodes:
        if (ids.empty()) return finish(invalid("Name the nodes to group"));
        if (request.name.size() > kGraphNameBytes) return fail("limit_exceeded", "Names are limited to 256 bytes");
        result = graphs.group_graph_selection(*ref, ids, request.name.empty() ? "Node Group" : request.name);
        break;
      case K::ungroup_nodes:
        if (ids.empty()) return finish(invalid("Name the group nodes"));
        result = graphs.ungroup_graph_selection(*ref, ids);
        break;
      case K::add_group: {
        const auto& groups = document.node_groups();
        const auto definition = std::ranges::find_if(groups, [&](const NodeGraphTag& g) { return g.id.text() == request.destination; });
        if (definition == groups.end()) return fail("not_found", "No node group definition " + request.destination);
        result = graphs.add_graph_group(*ref, definition->id, position());
        break;
      }
      case K::expose_input:
        if (!one_node() || !request.index) return finish(invalid("expose_input names one node and its port"));
        if (*request.index >= graph_input_count(*graph_node(graph, ids.front()))) return fail("unknown_port", "The node has no such input");
        result = graphs.expose_graph_node_input(*ref, ids.front(), *request.index);
        break;
      case K::expose_output:
        if (!one_node()) return finish(invalid("expose_output names one node"));
        result = graphs.expose_graph_node_output(*ref, ids.front(), request.socket);
        break;
      case K::add_list_item:
      case K::remove_list_item:
      case K::move_list_item: {
        // The list card's add menu / item menu / drag: the edit is validated on a copy of the node, then the graph is
        // replaced as one Edit Node Graph step (NodeGraphPanel::setupLists).
        if (!one_node()) return finish(invalid("List item edits name one Field List or Effector List node"));
        auto probe = *graph_node(graph, ids.front());
        if (!graph_is_list(probe.kind)) return fail("not_applicable", "Only Field List and Effector List nodes hold items");
        const auto items = graph_list_items(probe);
        const auto item = std::ranges::find_if(items, [&](const GraphListItem& i) { return i.id.text() == request.item; });
        if (kind != K::add_list_item && item == items.end()) return fail("unknown_item", "The list has no item " + request.item);
        if (kind == K::add_list_item) {
          if (!graph_list_item_type(probe.kind, request.type)) return fail("unknown_kind", "Not an item type of this list: " + request.type);
          created_item = make_uuid_v7();
          if (!add_graph_list_item(probe, request.type, *created_item)) return fail("limit_exceeded", "A list holds at most 64 items");
        } else if (kind == K::remove_list_item) {
          if (!remove_graph_list_item(probe, item->id)) return fail("operation_failed", "The item cannot be removed");
        } else {
          if (!request.index) return finish(invalid("move_list_item names its index"));
          if (*request.index >= items.size()) return fail("out_of_range", "index is past the end of the list");
          if (items[*request.index].id == item->id) return unchanged();
          if (!move_graph_list_item(probe, item->id, *request.index)) return fail("operation_failed", "The item cannot be moved");
        }
        auto replacement = graph;
        *graph_node(replacement, probe.id) = std::move(probe);
        result = graphs.replace_node_graph(*ref, std::move(replacement));
        break;
      }
      default: {  // connect / disconnect: one Edit Node Graph step for the whole list
        const bool connect = kind == K::connect;
        if (request.connections.empty() || request.connections.size() > kGraphConnections)
          return fail("limit_exceeded", "Name 1 to 64 connections");
        auto replacement = graph;
        for (const auto& spec : request.connections) {
          const auto* found = automation_graph::node(replacement, spec.node);
          if (!found) return fail("unknown_node", "The graph has no node " + spec.node);
          auto& node = *graph_node(replacement, found->id);
          // An FX node's parameter by name: "field:<parameter>" for its Field socket, otherwise a
          // value wire driving it (procedural-materials.md, MAT-012). A Primitive node's Field
          // socket is "field:<setting>" too (MAT-012b).
          const bool primitive_field = graph_node_takes_fields(node) && !graph_field_socket_parameter(spec.property).empty();
          if ((fx_graph_member_node(node.kind) || primitive_field) && !spec.property.empty()) {
            const auto field = graph_field_socket_parameter(spec.property);
            if (!connect) {
              const auto port = field.empty() ? fx_graph_parameter_port(node, spec.property) : graph_fx_field_port(node, field);
              if (!port || *port >= node.inputs.size()) return fail("unknown_port", "The node has no such input");
              node.inputs[*port].reset();
              continue;
            }
            const auto* from = automation_graph::node(replacement, spec.source);
            if (!from) return fail("unknown_node", "The graph has no node " + spec.source);
            if (upstream(replacement, *from, node.id)) return fail("cycle", "The source depends on this node");
            const auto source_id = from->id;
            const auto refusal = field.empty()
                ? connect_fx_graph_parameter(replacement, node.id, spec.property, source_id, spec.socket)
                : connect_graph_fx_field(replacement, node.id, field, source_id, spec.socket);
            if (!refusal.empty()) return fail("type_mismatch", refusal);
            continue;
          }
          auto port = spec.port.value_or(kNoPort);
          if (!spec.property.empty()) port = graph_property_port(node, spec.property);
          if (port == kNoPort || port >= graph_input_count(node)) return fail("unknown_port", "The node has no such input");
          std::optional<Uuid> source;
          if (connect) {
            const auto* from = automation_graph::node(replacement, spec.source);
            if (!from) return fail("unknown_node", "The graph has no node " + spec.source);
            if (graph_named_outputs(from->kind) == spec.socket.empty() ||
                (graph_shader_named_outputs(from->kind) && !graph_shader_output_index(from->kind, spec.socket)))
              return fail("unknown_socket", "The socket does not name an output of the source");
            if (request.accepts)
              if (auto message = request.accepts(document, ref->owner, node, port, *from, spec.socket))
                return fail("type_mismatch", *message);
            if (upstream(replacement, *from, node.id)) return fail("cycle", "The source depends on this node");
            source = from->id;
          }
          node.inputs.resize(std::max(node.inputs.size(), port + 1));
          node.inputs[port] = source;
          node.input_outputs.resize(node.inputs.size());
          node.input_outputs[port] = connect ? spec.socket : std::string{};
        }
        cycle_prefix = "Connection rejected";
        result = graphs.replace_node_graph(*ref, std::move(replacement));
        break;
      }
    }
  }

  const bool recorded = session.history_revision != history;
  if (!result.ok || !recorded) {
    session.selection = selection;  // a refused or empty command leaves the caller's selection
    if (!result.ok) {
      const bool cycle = !cycle_prefix.empty() && result.message.starts_with(cycle_prefix);
      return finish(LifecycleRefusal{cycle ? "cycle" : "operation_failed", result.message});
    }
    return unchanged();
  }
  if (session.selection != selection) ++session.selection_intent_generation;
  if (edited) {
    if (const auto* graph = node_graph(document, *edited))
      for (const auto& node : graph->nodes)
        if (std::ranges::find(nodes_before, node.id) == nodes_before.end()) receipt.created.push_back(node.id);
    if (created_item) receipt.created.push_back(*created_item);
  } else {
    for (const auto& id : document.visible_order())
      if (const auto* object = document.object_of(id))
        for (const auto& graph : object->node_graphs)
          if (!before_graphs.contains(graph.id.handle())) receipt.created.push_back(graph.id);
  }
  receipt.committed = true;
  receipt.history_recorded = true;
  receipt.label = std::string(editor_.session.undo_label());
  receipt.message = result.message;
  receipt.selection = session.selection.ordered;
  return finish();
}

}  // namespace vecto::core
