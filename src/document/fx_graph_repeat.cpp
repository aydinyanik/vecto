// FX Graph Repeat zones (docs/features/fx-graph.md, section 17): pairing, zone membership and
// the per-pass writers of Iteration-driven values.

#include "vecto/core/fx_graph.hpp"

#include "vecto/core/node_graph.hpp"

#include <algorithm>
#include <charconv>
#include <string>
#include <unordered_set>
#include "vecto/core/property_graph_node_kind.hpp"

namespace vecto::core {
namespace {

using K = PropertyGraphNodeKind;

constexpr std::string_view kPassSeparator = "/pass/";

const PropertyGraphNode* find_node(const NodeGraphTag& graph, const Uuid& id) noexcept {
  const auto found = std::ranges::find(graph.nodes, id, &PropertyGraphNode::id);
  return found == graph.nodes.end() ? nullptr : &*found;
}

// The image ports of `node`: the ports below the parameter sockets of image nodes.
std::size_t image_ports(const PropertyGraphNode& node) noexcept {
  if (!fx_graph_node_kind(node.kind)) return 0;
  return std::min(node.inputs.size(), kFxGraphMaxInputs);
}

// Ids of the nodes whose images `from` reads, transitively, stopping at `stop`.
std::unordered_set<std::string> upstream(const NodeGraphTag& graph, const PropertyGraphNode& from, const Uuid& stop) {
  std::unordered_set<std::string> seen;
  std::vector<const PropertyGraphNode*> pending{&from};
  while (!pending.empty()) {
    const auto* node = pending.back();
    pending.pop_back();
    for (std::size_t port = 0; port < image_ports(*node); ++port) {
      const auto& input = node->inputs[port];
      if (!input || *input == stop || !seen.insert(input->text()).second) continue;
      if (const auto* source = find_node(graph, *input)) pending.push_back(source);
    }
  }
  return seen;
}

bool reads_image_of(const PropertyGraphNode& node, const Uuid& source) noexcept {
  for (std::size_t port = 0; port < image_ports(node); ++port)
    if (node.inputs[port] == source) return true;
  return false;
}

}  // namespace

const PropertyGraphNode* fx_graph_repeat_partner(const NodeGraphTag& graph, const PropertyGraphNode& node) noexcept {
  if (node.loop_partner.empty()) return nullptr;
  const auto* partner = find_node(graph, node.loop_partner);
  return partner && partner->loop_partner == node.id ? partner : nullptr;
}

std::vector<Uuid> fx_graph_zone_nodes(const NodeGraphTag& graph, const PropertyGraphNode& begin) {
  std::vector<Uuid> result;
  const auto* end = fx_graph_repeat_partner(graph, begin);
  if (begin.kind != K::fx_repeat_begin || !end) return result;
  // Inside: read by End (through image wires, not past Begin) and reading Begin.
  const auto before_end = upstream(graph, *end, begin.id);
  for (const auto& node : graph.nodes) {
    if (node.id == begin.id || node.id == end->id || !before_end.contains(node.id.text())) continue;
    const auto read = upstream(graph, node, Uuid{});
    if (read.contains(begin.id.text())) result.push_back(node.id);
  }
  return result;
}

const PropertyGraphNode* fx_graph_enclosing_zone(const NodeGraphTag& graph, const Uuid& node) {
  for (const auto& begin : graph.nodes) {
    if (begin.kind != K::fx_repeat_begin) continue;
    const auto inside = fx_graph_zone_nodes(graph, begin);
    if (std::ranges::find(inside, node) != inside.end()) return &begin;
  }
  return nullptr;
}

bool fx_graph_member_in_zone(std::span<const EffectEntry> effects, const EffectEntry& effect) {
  const auto* container = fx_graph_container_of(effects, effect);
  if (!container || container->graph.unset()) return false;
  const auto& graph = *container->graph;
  if (std::ranges::none_of(graph.nodes, [](const PropertyGraphNode& node) { return node.kind == K::fx_repeat_begin; }))
    return false;
  return fx_graph_enclosing_zone(graph, effect.id) != nullptr;
}

const PropertyGraphNode* fx_graph_iteration_source(const NodeGraphTag& graph, const Uuid& node, std::string_view output) {
  std::unordered_set<std::string> seen;
  const auto visit = [&](auto&& self, const Uuid& id, std::string_view socket) -> const PropertyGraphNode* {
    const auto* source = find_node(graph, id);
    if (!source) return nullptr;
    if (source->kind == K::fx_repeat_begin) return socket == kFxGraphRepeatIteration ? source : nullptr;
    if (!fx_graph_value_node(source->kind) || !seen.insert(id.text()).second) return nullptr;
    for (std::size_t port = 0; port < source->inputs.size(); ++port)
      if (const auto& input = source->inputs[port])
        if (const auto* found = self(self, *input, graph_input_output(*source, port))) return found;
    return nullptr;
  };
  return visit(visit, node, output);
}

std::string fx_graph_zone_refusal(std::span<const EffectEntry> effects, const NodeGraphTag& graph) {
  std::vector<const PropertyGraphNode*> begins;
  for (const auto& node : graph.nodes) {
    if (node.kind == K::fx_repeat_begin) {
      const auto* end = fx_graph_repeat_partner(graph, node);
      if (!end || end->kind != K::fx_stage || fx_graph_member_type(effects, *end) != EffectType::fx_repeat)
        return "A Repeat Begin needs its Repeat End.";
      begins.push_back(&node);
    } else if (fx_graph_member_type(effects, node) == EffectType::fx_repeat) {
      const auto* begin = fx_graph_repeat_partner(graph, node);
      if (!begin || begin->kind != K::fx_repeat_begin) return "A Repeat End needs its Repeat Begin.";
    } else if (!node.loop_partner.empty()) {
      return "Only Repeat Begin and Repeat End are paired.";
    }
  }
  // Wires out of a zone matter once they lead to Output: a node still being wired up is free.
  std::unordered_set<std::string> live;
  if (const auto output = std::ranges::find(graph.nodes, K::fx_output, &PropertyGraphNode::kind); output != graph.nodes.end()) {
    live = upstream(graph, *output, Uuid{});
    live.insert(output->id.text());
  }
  for (const auto* begin : begins) {
    const auto inside = fx_graph_zone_nodes(graph, *begin);
    std::unordered_set<std::string> zone;
    for (const auto& id : inside) zone.insert(id.text());
    const auto* end = fx_graph_repeat_partner(graph, *begin);
    for (const auto& node : graph.nodes) {
      const bool in = zone.contains(node.id.text());
      if (in && (node.kind == K::fx_repeat_begin || fx_graph_member_type(effects, node) == EffectType::fx_repeat))
        return "Repeat zones cannot be nested yet: close one zone before opening the next.";
      if (in || node.id == end->id || !live.contains(node.id.text())) continue;
      // Outside the zone, only End reads its passes.
      if (reads_image_of(node, begin->id)) return "Read the zone's result from Repeat End.";
      for (const auto& id : inside)
        if (reads_image_of(node, id)) return "Read the zone's result from Repeat End.";
    }
    // Inside the zone, Begin's outputs are images except Iteration.
    for (const auto& node : graph.nodes)
      for (std::size_t port = 0; port < image_ports(node); ++port)
        if (node.inputs[port] == begin->id && graph_input_output(node, port) == kFxGraphRepeatIteration)
          return "Iteration is a number: connect it to a parameter or a value node.";
  }
  // Iteration drives only the nodes inside its zone.
  for (const auto& node : graph.nodes) {
    if (!fx_graph_member_node(node.kind)) continue;
    for (std::size_t port = kFxGraphMaxInputs; port < node.inputs.size(); ++port) {
      const auto& input = node.inputs[port];
      if (!input) continue;
      const auto* begin = fx_graph_iteration_source(graph, *input, graph_input_output(node, port));
      if (!begin) continue;
      const auto inside = fx_graph_zone_nodes(graph, *begin);
      if (std::ranges::find(inside, node.id) == inside.end())
        return "Iteration drives only the nodes inside its Repeat zone.";
    }
  }
  return {};
}

Uuid fx_graph_pass_writer(const Uuid& member, std::uint32_t pass) {
  return Uuid{member.text() + std::string(kPassSeparator) + std::to_string(pass)};
}

std::optional<FxGraphPassWriter> fx_graph_pass_writer_of(const Uuid& writer) {
  const std::string_view text = writer.text();
  const auto at = text.rfind(kPassSeparator);
  if (at == std::string_view::npos) return std::nullopt;
  const auto digits = text.substr(at + kPassSeparator.size());
  std::uint32_t pass{};
  const auto [end, error] = std::from_chars(digits.data(), digits.data() + digits.size(), pass);
  if (error != std::errc{} || end != digits.data() + digits.size()) return std::nullopt;
  return FxGraphPassWriter{Uuid{text.substr(0, at)}, pass};
}

}  // namespace vecto::core
