// Node groups in an FX Graph (fx_graph_groups.hpp, docs/features/fx-graph.md section 18).
#include "vecto/core/fx_graph_groups.hpp"

#include "vecto/core/fx_graph.hpp"
#include "vecto/core/node_graph.hpp"

#include <algorithm>
#include <cstdint>
#include <iterator>
#include <limits>
#include <unordered_map>
#include <unordered_set>
#include "vecto/core/property_graph_node_kind.hpp"

namespace vecto::core {
namespace {
using K = PropertyGraphNodeKind;
constexpr std::size_t kMaxDepth = 64;

Uuid socket_id(const Uuid& node, std::string_view socket) {
  return Uuid{"fxg." + node.text() + "/" + std::string(socket)};
}

// Sets one input; `input_outputs` grows only for a named output, so unchanged wires compare equal.
void wire(PropertyGraphNode& node, std::size_t port, std::optional<Uuid> source, std::string socket) {
  node.inputs.resize(std::max(node.inputs.size(), port + 1));
  node.inputs[port] = std::move(source);
  if (socket.empty() && port >= node.input_outputs.size()) return;
  node.input_outputs.resize(std::max(node.input_outputs.size(), port + 1));
  node.input_outputs[port] = std::move(socket);
}

// Group membership of one flat graph, indexed once per call.
class Levels final {
 public:
  explicit Levels(const NodeGraphTag& graph) {
    for (const auto& group : graph.fx_groups) {
      if (group.id.empty() || !groups_.emplace(group.id.handle(), &group).second) continue;
      for (const auto& node : group.nodes) direct_.emplace(node.handle(), group.id);
    }
    for (const auto& node : graph.nodes) nodes_.insert(node.id.handle());
  }
  [[nodiscard]] bool exists(const Uuid& node) const { return nodes_.contains(node.handle()); }
  [[nodiscard]] const FxNodeGroup* group(const Uuid& id) const {
    const auto at = groups_.find(id.handle());
    return at == groups_.end() ? nullptr : at->second;
  }
  // The group holding `node` directly; empty at the top level.
  [[nodiscard]] Uuid direct(const Uuid& node) const {
    const auto at = direct_.find(node.handle());
    return at == direct_.end() || !group(at->second) ? Uuid{} : at->second;
  }
  [[nodiscard]] Uuid parent(const Uuid& id) const {
    const auto* found = group(id);
    return found && group(found->parent) ? found->parent : Uuid{};
  }
  // The child of `level` that holds group `id` (itself when its parent is `level`).
  [[nodiscard]] Uuid child_of(Uuid id, const Uuid& level) const {
    for (std::size_t depth = 0; !id.empty() && depth < kMaxDepth; ++depth) {
      const auto up = parent(id);
      if (up == level) return id;
      id = up;
    }
    return {};
  }
  [[nodiscard]] bool inside(const Uuid& node, const Uuid& id) const {
    auto at = direct(node);
    for (std::size_t depth = 0; !at.empty() && depth < kMaxDepth; ++depth) {
      if (at == id) return true;
      at = parent(at);
    }
    return false;
  }
  // How `node` shows at `level`: itself, the card of a child group, or empty (outside).
  [[nodiscard]] Uuid shown(const Uuid& node, const Uuid& level) const {
    const auto at = direct(node);
    if (at == level) return node;
    return at.empty() ? Uuid{} : child_of(at, level);
  }

 private:
  std::unordered_map<std::uint32_t, const FxNodeGroup*> groups_;
  std::unordered_map<std::uint32_t, Uuid> direct_;
  std::unordered_set<std::uint32_t> nodes_;
};

std::vector<FxGroupSocketKey> interface_of(const NodeGraphTag& graph, const Levels& levels, const FxNodeGroup& group,
                                           bool outputs) {
  std::vector<FxGroupSocketKey> found;
  for (const auto& node : graph.nodes) {
    const bool in = levels.inside(node.id, group.id);
    for (std::size_t port = 0; port < node.inputs.size(); ++port) {
      const auto& source = node.inputs[port];
      if (!source || !levels.exists(*source)) continue;
      const bool source_in = levels.inside(*source, group.id);
      // Inputs: read inside from outside. Outputs: read outside from inside.
      if (outputs ? (in || !source_in) : (!in || source_in)) continue;
      const auto socket = graph_input_output(node, port);
      const auto same = [&](const FxGroupSocketKey& key) { return key.node == *source && key.socket == socket; };
      if (std::ranges::none_of(found, same))
        found.push_back({socket_id(*source, socket), *source, std::string(socket), {}});
    }
  }
  std::vector<FxGroupSocketKey> result;
  for (const auto& stored : outputs ? group.outputs : group.inputs) {
    const auto at = std::ranges::find_if(found, [&](const FxGroupSocketKey& key) {
      return key.node == stored.node && key.socket == stored.socket;
    });
    if (at == found.end()) continue;
    at->name = stored.name;
    result.push_back(std::move(*at));
    found.erase(at);
  }
  std::ranges::move(found, std::back_inserter(result));
  return result;
}

std::vector<GraphSocketDefinition> socket_definitions(const std::vector<FxGroupSocketKey>& keys) {
  std::vector<GraphSocketDefinition> sockets;
  for (const auto& key : keys) {
    GraphSocketDefinition socket;
    socket.id = key.id;
    socket.name = key.name;
    sockets.push_back(std::move(socket));
  }
  return sockets;
}

Uuid level_of(std::span<const Uuid> path) { return path.empty() ? Uuid{} : path.back(); }

// The flat output a view output of `level` stands for.
std::optional<std::pair<Uuid, std::string>> flat_output(const NodeGraphTag& graph, const Levels& levels,
                                                       const Uuid& level, const Uuid& node, std::string_view socket) {
  const auto pick = [&](const FxNodeGroup& group, bool outputs) -> std::optional<std::pair<Uuid, std::string>> {
    for (auto& key : interface_of(graph, levels, group, outputs))
      if (key.id.text() == socket) return std::pair{key.node, std::move(key.socket)};
    return std::nullopt;
  };
  if (const auto* current = levels.group(level); current && node == fx_group_input_node(level)) return pick(*current, false);
  if (const auto* card = levels.group(node)) {
    if (levels.parent(node) != level) return std::nullopt;
    return pick(*card, true);
  }
  if (!levels.exists(node)) return std::nullopt;
  return std::pair{node, std::string(socket)};
}

FxNodeGroup* mutable_group(NodeGraphTag& graph, const Uuid& id) {
  const auto at = std::ranges::find(graph.fx_groups, id, &FxNodeGroup::id);
  return at == graph.fx_groups.end() ? nullptr : &*at;
}

}  // namespace

const FxNodeGroup* fx_group(const NodeGraphTag& graph, const Uuid& id) noexcept {
  if (id.empty()) return nullptr;
  const auto at = std::ranges::find(graph.fx_groups, id, &FxNodeGroup::id);
  return at == graph.fx_groups.end() ? nullptr : &*at;
}

bool fx_group_path_valid(const NodeGraphTag& graph, std::span<const Uuid> path) {
  const Levels levels(graph);
  Uuid parent;
  for (const auto& id : path) {
    if (!levels.group(id) || levels.parent(id) != parent) return false;
    parent = id;
  }
  return true;
}

Uuid fx_group_input_node(const Uuid& group) { return Uuid{group.text() + ":input"}; }
Uuid fx_group_output_node(const Uuid& group) { return Uuid{group.text() + ":output"}; }

std::vector<FxGroupSocketKey> fx_group_interface(const NodeGraphTag& graph, const Uuid& group, bool outputs) {
  const Levels levels(graph);
  const auto* found = levels.group(group);
  return found ? interface_of(graph, levels, *found, outputs) : std::vector<FxGroupSocketKey>{};
}

bool fx_group_view_node(const NodeGraphTag& graph, const Uuid& node) {
  if (fx_group(graph, node)) return true;
  return std::ranges::any_of(graph.fx_groups, [&](const FxNodeGroup& group) {
    return node == fx_group_input_node(group.id) || node == fx_group_output_node(group.id);
  });
}

NodeGraphTag fx_group_view(const NodeGraphTag& flat, std::span<const Uuid> path) {
  const Levels levels(flat);
  const auto level = level_of(path);
  const auto* current = levels.group(level);
  NodeGraphTag view = flat;
  view.nodes.clear();
  // Where a flat output shows at this level: the node, a card output or the Group Input.
  const auto shown_output = [&](const Uuid& node, std::string_view socket) -> std::optional<std::pair<Uuid, std::string>> {
    const auto shown = levels.shown(node, level);
    if (shown == node) return std::pair{node, std::string(socket)};
    if (!shown.empty()) return std::pair{shown, socket_id(node, socket).text()};
    if (current) return std::pair{fx_group_input_node(level), socket_id(node, socket).text()};
    return std::nullopt;
  };
  for (const auto& node : flat.nodes) {
    if (levels.shown(node.id, level) != node.id) continue;
    auto copy = node;
    for (std::size_t port = 0; port < copy.inputs.size(); ++port) {
      const auto source = copy.inputs[port];
      if (!source || !levels.exists(*source)) continue;
      auto from = shown_output(*source, graph_input_output(node, port));
      if (from) wire(copy, port, from->first, std::move(from->second));
      else wire(copy, port, std::nullopt, {});
    }
    view.nodes.push_back(std::move(copy));
  }
  // A socket node: its inputs read the shown outputs of `keys`.
  const auto socket_node = [&](PropertyGraphNode& node, const std::vector<FxGroupSocketKey>& keys) {
    for (std::size_t port = 0; port < keys.size(); ++port) {
      node.input_properties.push_back(keys[port].id.text());
      auto from = shown_output(keys[port].node, keys[port].socket);
      if (from) wire(node, port, from->first, std::move(from->second));
      else wire(node, port, std::nullopt, {});
    }
  };
  for (const auto& group : flat.fx_groups) {
    if (levels.group(group.id) != &group || levels.parent(group.id) != level) continue;
    PropertyGraphNode card;
    card.id = group.id;
    card.kind = K::group;
    card.group_definition = group.id;
    card.name = group.name;
    card.position = group.position;
    socket_node(card, interface_of(flat, levels, group, false));
    view.nodes.push_back(std::move(card));
  }
  if (current) {
    view.name = current->name;
    const auto inputs = interface_of(flat, levels, *current, false);
    const auto outputs = interface_of(flat, levels, *current, true);
    view.group_inputs = socket_definitions(inputs);
    view.group_outputs = socket_definitions(outputs);
    PropertyGraphNode in;
    in.id = fx_group_input_node(level);
    in.kind = K::group_input;
    in.group_definition = level;
    in.position = current->input_position;
    for (const auto& key : inputs) in.input_properties.push_back(key.id.text());
    PropertyGraphNode out;
    out.id = fx_group_output_node(level);
    out.kind = K::group_output;
    out.group_definition = level;
    out.position = current->output_position;
    socket_node(out, outputs);
    view.nodes.push_back(std::move(in));
    view.nodes.push_back(std::move(out));
  }
  return view;
}

NodeGraphTag fx_group_fold(const NodeGraphTag& flat, std::span<const Uuid> path, const NodeGraphTag& edited) {
  const Levels levels(flat);
  const auto level = level_of(path);
  const auto* current = levels.group(level);
  const auto before = fx_group_view(flat, path);
  const auto input_node = fx_group_input_node(level), output_node = fx_group_output_node(level);
  std::unordered_set<std::uint32_t> view_nodes;  // cards and socket nodes of this view
  for (const auto& node : before.nodes)
    if (!levels.exists(node.id)) view_nodes.insert(node.id.handle());
  const auto is_view_node = [&](const Uuid& id) { return view_nodes.contains(id.handle()); };
  NodeGraphTag result = flat;
  const auto to_flat = [&](const std::optional<Uuid>& node, std::string_view socket) -> std::optional<std::pair<Uuid, std::string>> {
    if (!node) return std::nullopt;
    if (!is_view_node(*node)) return std::pair{*node, std::string(socket)};
    return flat_output(flat, levels, level, *node, socket);
  };
  // Removed nodes and cards (a removed card removes what its group holds).
  std::unordered_set<std::uint32_t> removed;
  std::unordered_set<std::uint32_t> removed_groups;
  for (const auto& node : before.nodes) {
    if (graph_node(edited, node.id)) continue;
    if (!is_view_node(node.id)) removed.insert(node.id.handle());
    else if (levels.group(node.id) && node.kind == K::group) {
      removed_groups.insert(node.id.handle());
      for (const auto& inner : flat.nodes) if (levels.inside(inner.id, node.id)) removed.insert(inner.id.handle());
      for (const auto& group : flat.fx_groups)
        if (levels.child_of(group.id, node.id) != Uuid{} || group.id == node.id) removed_groups.insert(group.id.handle());
    }
  }
  std::erase_if(result.nodes, [&](const PropertyGraphNode& node) { return removed.contains(node.id.handle()); });
  std::erase_if(result.fx_groups, [&](const FxNodeGroup& group) { return removed_groups.contains(group.id.handle()); });
  // Edited and new real nodes, with wires from view sockets mapped to flat outputs.
  std::vector<Uuid> added;
  for (const auto& node : edited.nodes) {
    if (is_view_node(node.id)) continue;
    auto copy = node;
    for (std::size_t port = 0; port < copy.inputs.size(); ++port) {
      if (!copy.inputs[port]) continue;
      auto from = to_flat(copy.inputs[port], graph_input_output(node, port));
      if (from) wire(copy, port, from->first, std::move(from->second));
      else wire(copy, port, std::nullopt, {});
    }
    if (auto* existing = graph_node(result, node.id)) *existing = std::move(copy);
    else if (!levels.exists(node.id)) {
      added.push_back(node.id);
      result.nodes.push_back(std::move(copy));
    }
  }
  // A rewired card input or Group Output socket rewires every reader of that output.
  const auto rewire = [&](const FxGroupSocketKey& key, const std::optional<std::pair<Uuid, std::string>>& to,
                          const auto& reader) {
    for (auto& node : result.nodes) {
      if (!reader(node.id)) continue;
      for (std::size_t port = 0; port < node.inputs.size(); ++port)
        if (node.inputs[port] == key.node && graph_input_output(node, port) == key.socket) {
          if (to) wire(node, port, to->first, to->second);
          else wire(node, port, std::nullopt, {});
        }
    }
  };
  const auto socket_edits = [&](const PropertyGraphNode& was, const PropertyGraphNode& now,
                                const std::vector<FxGroupSocketKey>& keys, const auto& reader) {
    for (std::size_t port = 0; port < keys.size(); ++port) {
      const auto& old_source = graph_input(was, port);
      const auto& new_source = graph_input(now, port);
      if (old_source == new_source && graph_input_output(was, port) == graph_input_output(now, port)) continue;
      rewire(keys[port], to_flat(new_source, graph_input_output(now, port)), reader);
    }
  };
  for (const auto& was : before.nodes) {
    const auto* now = graph_node(edited, was.id);
    if (!now || !is_view_node(was.id)) continue;
    if (was.kind == K::group) {
      auto* group = mutable_group(result, was.id);
      if (!group) continue;
      group->position = now->position;
      if (!now->name.empty()) group->name = now->name;
      const auto keys = interface_of(flat, levels, *levels.group(was.id), false);
      const auto card = was.id;
      socket_edits(was, *now, keys, [&](const Uuid& id) { return levels.inside(id, card); });
    } else if (current && was.id == input_node) {
      if (auto* group = mutable_group(result, level)) group->input_position = now->position;
    } else if (current && was.id == output_node) {
      if (auto* group = mutable_group(result, level)) group->output_position = now->position;
      const auto keys = interface_of(flat, levels, *current, true);
      socket_edits(was, *now, keys, [&](const Uuid& id) { return !levels.inside(id, level); });
    }
  }
  if (auto* group = current ? mutable_group(result, level) : nullptr) {
    // The level's own name and interface order and names (Edit Interface).
    if (!edited.name.empty() && edited.name != before.name) group->name = edited.name;
    for (const bool outputs : {false, true}) {
      if ((outputs ? edited.group_outputs : edited.group_inputs) == (outputs ? before.group_outputs : before.group_inputs))
        continue;
      const auto keys = interface_of(flat, levels, *current, outputs);
      std::vector<FxGroupSocket> sockets;
      for (const auto& socket : outputs ? edited.group_outputs : edited.group_inputs) {
        const auto key = std::ranges::find(keys, socket.id, &FxGroupSocketKey::id);
        if (key != keys.end()) sockets.push_back({key->node, key->socket, socket.name});
      }
      (outputs ? group->outputs : group->inputs) = std::move(sockets);
    }
    for (const auto& id : added) group->nodes.push_back(id);
  } else {
    auto groups = std::move(result.fx_groups);
    auto nodes = std::move(result.nodes);
    result = edited;
    result.nodes = std::move(nodes);
    result.fx_groups = std::move(groups);
  }
  for (auto& node : result.nodes)
    for (std::size_t port = 0; port < node.inputs.size(); ++port)
      if (node.inputs[port] && !graph_node(result, *node.inputs[port])) wire(node, port, std::nullopt, {});
  fx_groups_prune(result);
  return result;
}

std::optional<std::pair<Uuid, std::string>> fx_group_flat_output(const NodeGraphTag& flat, std::span<const Uuid> path,
                                                                 const Uuid& node, std::string_view socket) {
  const Levels levels(flat);
  return flat_output(flat, levels, level_of(path), node, socket);
}

std::string fx_group_nodes(NodeGraphTag& graph, std::span<const Uuid> path, std::span<const Uuid> selection,
                           std::string name, Uuid& group) {
  if (!fx_group_path_valid(graph, path)) return "The group no longer exists";
  const auto level = level_of(path);
  std::vector<Uuid> nodes, groups;
  Point center{};
  double left = std::numeric_limits<double>::max(), right = std::numeric_limits<double>::lowest();
  {
    const Levels levels(graph);
    for (const auto& id : selection) {
      const auto* node = graph_node(graph, id);
      if (node && node->kind != K::fx_input && node->kind != K::fx_output && levels.direct(id) == level) {
        if (std::ranges::find(nodes, id) == nodes.end()) nodes.push_back(id);
      } else if (const auto* card = levels.group(id); card && levels.parent(id) == level) {
        if (std::ranges::find(groups, id) == groups.end()) groups.push_back(id);
      }
    }
    if (nodes.empty() && groups.empty()) return "Select FX, Merge or value nodes to group (not Input or Output)";
    const auto chosen = [&](const Uuid& id) {
      const auto shown = levels.shown(id, level);
      return std::ranges::find(nodes, shown) != nodes.end() || std::ranges::find(groups, shown) != groups.end();
    };
    for (const auto& begin : graph.nodes) {
      if (begin.kind != K::fx_repeat_begin) continue;
      auto zone = fx_graph_zone_nodes(graph, begin);
      zone.push_back(begin.id);
      if (!begin.loop_partner.empty()) zone.push_back(begin.loop_partner);
      const auto count = std::ranges::count_if(zone, chosen);
      if (count && std::size_t(count) != zone.size())
        return "Group a Repeat zone whole: select its Repeat Begin, Repeat End and every node between them";
    }
    const auto place = [&](Point at) {
      center.x += at.x;
      center.y += at.y;
      left = std::min(left, at.x);
      right = std::max(right, at.x);
    };
    for (const auto& id : nodes) place(graph_node(graph, id)->position);
    for (const auto& id : groups) place(levels.group(id)->position);
  }
  const auto count = double(nodes.size() + groups.size());
  FxNodeGroup created;
  created.id = make_uuid_v7();
  created.parent = level;
  if (!name.empty()) created.name = std::move(name);
  created.position = {center.x / count, center.y / count};
  created.input_position = {left - 300, created.position.y};
  created.output_position = {right + 300, created.position.y};
  created.nodes = nodes;
  for (auto& entry : graph.fx_groups) {
    if (entry.id == level) std::erase_if(entry.nodes, [&](const Uuid& id) { return std::ranges::find(nodes, id) != nodes.end(); });
    if (std::ranges::find(groups, entry.id) != groups.end()) entry.parent = created.id;
  }
  group = created.id;
  graph.fx_groups.push_back(std::move(created));
  return {};
}

bool fx_ungroup_nodes(NodeGraphTag& graph, std::span<const Uuid> path, std::span<const Uuid> groups,
                      std::vector<Uuid>& selected) {
  if (!fx_group_path_valid(graph, path)) return false;
  const auto level = level_of(path);
  bool changed = false;
  for (const auto& id : groups) {
    const auto* found = fx_group(graph, id);
    if (!found || found->parent != level) continue;
    const auto members = found->nodes;
    std::erase_if(graph.fx_groups, [&](const FxNodeGroup& group) { return group.id == id; });
    for (auto& entry : graph.fx_groups) {
      if (entry.parent == id) {
        entry.parent = level;
        selected.push_back(entry.id);
      }
    }
    if (auto* parent = mutable_group(graph, level))
      parent->nodes.insert(parent->nodes.end(), members.begin(), members.end());
    for (const auto& member : members)
      if (graph_node(graph, member)) selected.push_back(member);
    changed = true;
  }
  return changed;
}

void fx_group_adopt(NodeGraphTag& graph, std::span<const Uuid> path, std::span<const Uuid> nodes) {
  if (path.empty() || !fx_group_path_valid(graph, path)) return;
  auto* group = mutable_group(graph, path.back());
  for (const auto& id : nodes) {
    const bool grouped = std::ranges::any_of(graph.fx_groups, [&](const FxNodeGroup& entry) {
      return std::ranges::find(entry.nodes, id) != entry.nodes.end();
    });
    if (!grouped && graph_node(graph, id)) group->nodes.push_back(id);
  }
}

void fx_groups_prune(NodeGraphTag& graph) {
  std::unordered_set<std::uint32_t> nodes;
  for (const auto& node : graph.nodes) nodes.insert(node.id.handle());
  const auto gone = [&](const Uuid& id) { return !nodes.contains(id.handle()); };
  for (auto& group : graph.fx_groups) {
    std::erase_if(group.nodes, gone);
    std::erase_if(group.inputs, [&](const FxGroupSocket& socket) { return gone(socket.node); });
    std::erase_if(group.outputs, [&](const FxGroupSocket& socket) { return gone(socket.node); });
  }
}

}  // namespace vecto::core
