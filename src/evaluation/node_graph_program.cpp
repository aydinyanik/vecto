#include "node_graph_program.hpp"

#include "node_graph_pass.hpp"
#include "vecto/core/authored_property.hpp"
#include "vecto/core/color_component_animation.hpp"
#include "vecto/core/fx_graph.hpp"
#include "vecto/core/node_graph_groups.hpp"

#include <algorithm>
#include <string>
#include <unordered_map>
#include <unordered_set>

namespace vecto::core::detail {
GraphProgramIndexHandle::GraphProgramIndexHandle() noexcept = default;
GraphProgramIndexHandle::~GraphProgramIndexHandle() = default;
GraphProgramIndexHandle::GraphProgramIndexHandle(const GraphProgramIndexHandle&) noexcept {}
GraphProgramIndexHandle& GraphProgramIndexHandle::operator=(const GraphProgramIndexHandle& other) noexcept {
  if (this != &other) index_.reset();
  return *this;
}
GraphProgramIndexHandle::GraphProgramIndexHandle(GraphProgramIndexHandle&& other) noexcept { other.index_.reset(); }
GraphProgramIndexHandle& GraphProgramIndexHandle::operator=(GraphProgramIndexHandle&& other) noexcept {
  if (this != &other) { index_.reset(); other.index_.reset(); }
  return *this;
}
GraphProgramIndex& GraphProgramIndexHandle::get() {
  if (!index_) index_ = std::make_unique<GraphProgramIndex>();
  return *index_;
}
void GraphProgramIndexHandle::reset() noexcept { index_.reset(); }
std::size_t GraphProgramIndexHandle::bytes() const noexcept {
  if (!index_) return 0;
  const auto& index = *index_;
  const auto vector = [](const auto& values) { return values.capacity() * sizeof(values[0]); };
  constexpr std::size_t node = 4 * sizeof(void*);  // per hash-map node and bucket, approximately
  std::size_t total = sizeof(GraphProgramIndex) + vector(index.edge_offset) + vector(index.edges) + vector(index.input_count) +
      vector(index.dispatch) + vector(index.slot_offset) + vector(index.slot_socket) + vector(index.operations) +
      vector(index.writers) + vector(index.unavailable_ports) +
      index.verified.size() * (node + sizeof(*index.verified.begin())) + (index.authored ? sizeof(Document) : 0);
  for (const auto& writer : index.writers) total += writer.first.capacity();
  for (const auto& [target, list] : index.destinations) total += node + sizeof(target) + vector(list);
  for (const auto& [target, list] : index.write_targets) total += node + sizeof(target) + vector(list);
  return total;
}

graph_engine::PortDefault GraphProgramIndex::port_default(std::uint32_t context, std::size_t port, PropertyGraphNodeKind kind) {
  if (edge_offset[context] + port >= edge_offset[context + 1]) return graph_engine::graph_port_default(kind, port);
  auto& flags = edges[edge_offset[context] + port].flags;
  if (!(flags & 7)) flags = static_cast<std::uint8_t>((flags & ~7) | (static_cast<unsigned>(graph_engine::graph_port_default(kind, port)) + 1));
  return static_cast<graph_engine::PortDefault>((flags & 7) - 1);
}
graph_engine::PortConversion GraphProgramIndex::port_conversion(std::uint32_t context, std::size_t port, PropertyGraphNodeKind kind) {
  if (edge_offset[context] + port >= edge_offset[context + 1]) return graph_engine::graph_port_conversion(kind, port);
  auto& flags = edges[edge_offset[context] + port].flags;
  if (!(flags & 56))
    flags = static_cast<std::uint8_t>((flags & ~56) | ((static_cast<unsigned>(graph_engine::graph_port_conversion(kind, port)) + 1) << 3));
  return static_cast<graph_engine::PortConversion>(((flags >> 3) & 7) - 1);
}

const std::vector<std::size_t>* GraphProgramIndex::destination(const Uuid& target, std::string_view address) const noexcept {
  const auto at = destinations.find(target);
  if (at == destinations.end()) return nullptr;
  for (const auto& [property, list] : at->second)
    if (property == address) return list;
  return nullptr;
}
}  // namespace vecto::core::detail

namespace vecto::core::graph_engine {
namespace {
using Edge = detail::GraphProgramIndex::Edge;

// Group expansions reused across passes (GraphEvaluationCache::Expansion): an entry is current
// while its authored tag compares equal and every Node Group definition it used keeps its version.
class Expansions final {
 public:
  explicit Expansions(GraphPass& pass) : pass_(pass) {}
  std::uint64_t definition_version(const Uuid& id) {
    auto& known = pass_.cache.definitions[id];
    if (pass_.checked_definitions.insert(id).second) {
      const auto* now = pass_.document.find_node_group(id);
      if (!known.version || (now ? !known.snapshot || !(*known.snapshot == *now) : known.snapshot.has_value())) {
        known.snapshot = now ? std::optional{*now} : std::nullopt;
        known.version = ++pass_.cache.definition_versions;
      }
    }
    return known.version;
  }
  // `shared`: `authored` lies in the authored document's own storage (the same record).
  const GraphEvaluationCache::Expansion& retained(const Uuid& owner, const NodeGraphTag& authored, bool shared) {
    auto& cache = pass_.cache;
    const auto base = owner.text() + ':' + authored.id.text() + '#';
    std::size_t occurrence = 0;
    auto key = base + '0';
    for (auto at = cache.expansions.find(key); at != cache.expansions.end() && at->second.pass == pass_.pass;
         at = cache.expansions.find(key))
      key = base + std::to_string(++occurrence);
    const auto [at, inserted] = cache.expansions.try_emplace(std::move(key));
    auto& entry = at->second;
    entry.pass = pass_.pass;
    ++pass_.used_expansions;
    const auto& index = pass_.index;
    const bool unmodified = entry.source == &authored && entry.source_pass && entry.source_pass == index.authored_pass && index.authored;
    const bool current = !inserted && (unmodified || entry.authored == authored) &&
        std::ranges::all_of(entry.definitions, [&](const auto& used) { return definition_version(used.first) == used.second; });
    entry.source = shared ? &authored : nullptr;
    entry.source_pass = shared ? pass_.pass : 0;
    shared_ |= shared;
    if (!current) {
      auto expanded = expand_node_graph(pass_.document, {owner, authored.id}, authored);
      entry.authored = authored;
      entry.definitions.clear();
      for (const auto& id : expanded.definitions) entry.definitions.emplace_back(id, definition_version(id));
      entry.graph = std::move(expanded.graph);
      entry.origins.clear();
      entry.origins.reserve(entry.graph.nodes.size());
      for (const auto& node : entry.graph.nodes) {
        const auto origin = expanded.origins.find(node.id.text());
        entry.origins.push_back(origin == expanded.origins.end() ? std::nullopt : std::optional{origin->second});
      }
      entry.diagnostics = std::move(expanded.diagnostics);
      entry.generation = ++cache.expansion_generations;
    }
    return entry;
  }
  // True once this pass recorded a shared `source` (the only use of the index's authored copy).
  [[nodiscard]] bool shared() const noexcept { return shared_; }
 private:
  GraphPass& pass_;
  bool shared_{};
};

// The retained program entry of `node` in this pass: compared in place, built only on a change.
struct ProgramCheck final {
  std::optional<Uuid> target;
  std::vector<GraphWriteProperty> properties;
  std::string error;
};
bool same_program_node(const GraphEvaluationCache::ProgramNode& previous, const NodeGraphRef& graph,
                       const PropertyGraphNode& node, const ProgramCheck& check) {
  return previous.graph == graph && previous.node == node.id && previous.kind == node.kind && previous.inputs == node.inputs &&
      previous.reference == node.reference && previous.input_outputs == node.input_outputs &&
      previous.input_properties == node.input_properties && previous.target == check.target &&
      previous.properties == check.properties && previous.error == check.error;
}

// Compiles the writers and destinations of a changed program.
void compile_writers(GraphEvaluationCache& cache) {
  cache.writers.clear(); cache.destinations.clear();
  const auto address = [](const Uuid& owner, std::string_view property) {
    return owner.text() + ':' + std::string(destination_address(property));
  };
  for (std::size_t i = 0; i < cache.program.size(); ++i) {
    const auto& node = cache.program[i];
    if (node.kind != K::write_property || !node.target) continue;
    // An FX Graph's per-pass values (fx_graph_pass_writer) are one destination per pass.
    const auto pass = fx_graph_pass_writer_of(node.node);
    const auto suffix = pass ? '#' + std::to_string(pass->pass) : std::string{};
    for (std::size_t port = 0; port < node.input_properties.size(); ++port) {
      if (!node.inputs[port]) continue;
      const auto& id = node.input_properties[port];
      const auto property = graph_socket_property(node.properties, id);
      if (!property) continue;
      cache.destinations[address(*node.target, graph_property_first(*property)) + suffix].push_back(cache.writers.size());
      if (!property->second.empty())
        cache.destinations[address(*node.target, property->second) + suffix].push_back(cache.writers.size());
      cache.writers.push_back({i, port, *property, bind_authored_property(graph_property_first(*property)),
                               property->second.empty() ? PropertyBinding{} : bind_authored_property(property->second)});
    }
  }
}

// Rebuilds the dense index for the pass's contexts, which line up with the retained program. Its
// strings are views of the program's and destinations' own (rebuilt with them).
void build_index(GraphPass& pass) {
  auto& index = pass.index;
  const auto& contexts = pass.contexts;
  const auto& cache = pass.cache;
  const auto count = contexts.size();
  index = {};
  // Wired sockets per source context in first-use order (chains in one buffer), and each port's source.
  struct Socket final { std::string_view socket; std::uint32_t next; };
  std::vector<Socket> sockets;
  std::vector<std::uint32_t> head(count, kNoSlot), tail(count, kNoSlot), used(count, 0);
  struct Wire final { std::int32_t source; std::uint32_t local; };
  std::vector<Wire> wires;
  index.edge_offset.reserve(count + 1);
  index.input_count.reserve(count);
  index.dispatch.reserve(count);
  std::unordered_map<Uuid, std::uint32_t> positions;
  const GraphSlot* graph = nullptr;
  bool hashed{};
  for (std::uint32_t i = 0; i < count; ++i) {
    const auto& ctx = contexts[i];
    const auto& nodes = ctx.slot->graph->nodes;
    if (ctx.slot != graph) {
      graph = ctx.slot;
      // The first node with an id (graph_node); small graphs scan.
      hashed = nodes.size() > 16;
      positions.clear();
      if (hashed) for (std::uint32_t at = 0; at < nodes.size(); ++at) positions.emplace(nodes[at].id, at);
    }
    const auto position = [&](const Uuid& id) -> std::optional<std::uint32_t> {
      if (hashed) {
        const auto at = positions.find(id);
        return at == positions.end() ? std::nullopt : std::optional{at->second};
      }
      const auto at = std::ranges::find(nodes, id, &PropertyGraphNode::id);
      return at == nodes.end() ? std::nullopt : std::optional{static_cast<std::uint32_t>(at - nodes.begin())};
    };
    index.edge_offset.push_back(static_cast<std::uint32_t>(wires.size()));
    const auto& node = *ctx.node;
    const auto& program = cache.program[i];
    const auto inputs = graph_input_count(node);
    index.input_count.push_back(static_cast<std::uint32_t>(inputs));
    index.dispatch.push_back(static_cast<std::uint8_t>(graph_dispatch(node.kind)));
    for (std::size_t port = 0; port < std::max(node.inputs.size(), inputs); ++port) {
      if (port >= node.inputs.size() || !node.inputs[port]) { wires.push_back({Edge::kNone, kNoSlot}); continue; }
      const auto at = position(*node.inputs[port]);
      if (!at) { wires.push_back({Edge::kMissing, kNoSlot}); continue; }
      const auto source = graph->base + *at;
      const auto socket = port < program.input_outputs.size() ? std::string_view(program.input_outputs[port]) : std::string_view{};
      std::uint32_t local = 0, entry = head[source];
      for (; entry != kNoSlot && sockets[entry].socket != socket; entry = sockets[entry].next) ++local;
      if (entry == kNoSlot) {
        const auto added = static_cast<std::uint32_t>(sockets.size());
        sockets.push_back({socket, kNoSlot});
        if (tail[source] == kNoSlot) head[source] = added; else sockets[tail[source]].next = added;
        tail[source] = added;
        local = used[source]++;
      }
      wires.push_back({static_cast<std::int32_t>(source), local});
    }
  }
  index.edge_offset.push_back(static_cast<std::uint32_t>(wires.size()));
  index.slot_offset.reserve(count + 1);
  index.slot_socket.reserve(sockets.size());
  for (std::uint32_t i = 0; i < count; ++i) {
    index.slot_offset.push_back(static_cast<std::uint32_t>(index.slot_socket.size()));
    for (auto entry = head[i]; entry != kNoSlot; entry = sockets[entry].next) index.slot_socket.push_back(sockets[entry].socket);
  }
  index.slot_offset.push_back(static_cast<std::uint32_t>(index.slot_socket.size()));
  index.edges.reserve(wires.size());
  for (const auto& wire : wires)
    index.edges.push_back({wire.source, wire.source < 0 ? kNoSlot : index.slot_offset[static_cast<std::size_t>(wire.source)] + wire.local, 0});
  index.operations.assign(index.slot_socket.size(), {});
  // Writers: their first channel and destination lists; destinations by target for reads.
  const auto destination = [&](const Uuid& target, std::string_view property, const std::string& suffix) {
    const auto at = cache.destinations.find(target.text() + ':' + std::string(destination_address(property)) + suffix);
    return std::pair{std::string_view(at->first).substr(target.text().size() + 1), &at->second};
  };
  index.writers.reserve(cache.writers.size());
  for (const auto& writer : cache.writers) {
    const auto& target = *cache.program[writer.node].target;
    // Per-pass FX Graph values have their own destinations (compile_writers).
    const auto pass_writer = fx_graph_pass_writer_of(cache.program[writer.node].node);
    const auto suffix = pass_writer ? '#' + std::to_string(pass_writer->pass) : std::string{};
    auto first = graph_property_first(writer.property);
    const auto first_list = destination(target, first, suffix);
    const auto second_list = writer.property.second.empty() ? std::pair<std::string_view, const std::vector<std::size_t>*>{}
                                                             : destination(target, writer.property.second, suffix);
    auto& entries = index.destinations[target];
    for (const auto& list : {first_list, second_list})
      if (list.second && std::ranges::none_of(entries, [&](const auto& entry) { return entry.first == list.first; }))
        entries.push_back(list);
    index.writers.push_back({std::move(first), first_list.second, second_list.second});
  }
  // Write nodes by target (reads of their connected ids), and connected ports addressing no entry.
  for (std::uint32_t i = 0; i < cache.program.size(); ++i) {
    const auto& node = cache.program[i];
    if (node.kind != K::write_property || !node.target) continue;
    index.write_targets[*node.target].push_back(i);
    for (std::size_t port = 0; port < node.input_properties.size(); ++port)
      if (node.inputs[port] && !graph_socket_property(node.properties, node.input_properties[port]))
        index.unavailable_ports.emplace_back(i, port);
  }
  index.built = true;
}
}  // namespace

PortDefault graph_port_default(PropertyGraphNodeKind kind, std::size_t port) {
  if (graph_boolean_input(kind, port)) return PortDefault::boolean;
  if (graph_string_input(kind, port)) return PortDefault::string;
  if (kind == K::noise && port >= 4) return PortDefault::noise;
  if (graph_number_input(kind, port)) return PortDefault::number;
  if (graph_vector_input(kind, port)) return PortDefault::vector;
  return PortDefault::none;
}

PortConversion graph_port_conversion(PropertyGraphNodeKind kind, std::size_t port) {
  // Polymorphic inputs preserve the value's type, including both vector components. Curve Map's
  // Value is polymorphic (Number or Vec2D); its ranges are Numbers. Vector Math keeps a Number,
  // Vec2D or Vector3 as it is: it repeats a Number over as many axes as its other vectors use.
  if (graph_vector_input(kind, port)) return PortConversion::none;
  if (kind == K::vector_x || kind == K::vector_y) return PortConversion::vector;
  if (graph_is_native(kind) || (kind == K::noise && port >= 4)) return PortConversion::authored;
  if (graph_number_input(kind, port) && kind != K::select && kind != K::equal && kind != K::to_string && kind != K::group_value &&
      !(kind == K::curve_map && port == 0)) return PortConversion::number;
  return PortConversion::none;
}

GraphDispatch graph_dispatch(PropertyGraphNodeKind kind) noexcept {
  if (graph_has_loop_controls(kind)) return GraphDispatch::loop_controls;
  if (kind == K::group_value) return GraphDispatch::group_value;
  if (graph_reads_property(kind)) return GraphDispatch::property_read;
  if (graph_is_pass_query(kind)) return GraphDispatch::query;
  if (graph_has_input_values(kind) || graph_is_native(kind) || graph_is_modeling(kind)) return GraphDispatch::operation;
  return GraphDispatch::constant;
}

std::string_view destination_address(std::string_view property) noexcept {
  // The offered whole Color and Alpha binding overlap. Scalar/vector components otherwise retain
  // their individual destinations.
  const auto component = parse_color_component_property(property);
  return component ? component->color_property : property;
}

void compile_graph_pass(GraphPass& pass) {
  auto& cache = pass.cache;
  const auto& document = pass.document;
  Expansions expansions(pass);
  std::vector<GraphEvaluationCache::ProgramNode> program;
  bool program_changed{};
  pass.contexts.reserve(cache.program.size());
  std::unordered_map<Uuid, std::size_t> owner_tags;
  // One graph of the pass: its slot, contexts and program entries. `fx` marks an FX Graph's
  // value part, evaluated for the object carrying its Style.
  const auto add_slot = [&](const Uuid& owner, const NodeGraphTag& graph,
                            const GraphEvaluationCache::Expansion* expansion, bool fx) {
    // Enabled graph tags on one object form an ordered stack (Object Manager order).
    const auto& slot = pass.slots.emplace_back(GraphSlot{{owner, graph.id}, &graph, static_cast<std::uint32_t>(pass.contexts.size()),
        owner_tags[owner]++, expansion ? &expansion->origins : nullptr, expansion ? expansion->generation : 0, expansion, fx});
    // The program was checked against this unchanged expansion at the same position: its ordinary
    // nodes are the very nodes it was compiled from, so only document-dependent entries recheck.
    const auto verified = expansion && pass.index.built ? pass.index.verified.find(expansion) : pass.index.verified.end();
    const bool unchanged = verified != pass.index.verified.end() && verified->second == std::pair{expansion->generation, slot.base};
    for (const auto& node : graph.nodes) {
      const auto index = pass.contexts.size();
      pass.contexts.push_back({&slot, &node});
      const bool retained = !program_changed && index < cache.program.size();
      const bool same_structure = retained && unchanged;
      if (same_structure && node.settings_source.empty() && !graph_has_target(node.kind)) continue;
      // Ordinary geometry/value nodes have no document-dependent locator table. Compare their
      // structural fields in place instead of copying every wire and identifier.
      if (retained && node.settings_source.empty() && !graph_has_target(node.kind)) {
        const auto& previous = cache.program[index];
        if (previous.graph == slot.ref && previous.node == node.id && previous.kind == node.kind &&
            previous.inputs == node.inputs && previous.reference == node.reference &&
            previous.input_outputs == node.input_outputs && previous.input_properties == node.input_properties &&
            !previous.target && previous.properties.empty() && previous.error.empty()) continue;
      }
      ProgramCheck check;
      if (!node.settings_source.empty() && !graph_node_settings(graph, node.id))
        check.error = "Instance settings source is missing. Restore the source or delete this instance.";
      else if (graph_has_target(node.kind)) {
        check.target = resolve_graph_reference(document, owner, node.reference, &check.error);
        // A Write's program needs its connected ports' entries; Reads resolve their socket when evaluated.
        if (check.target && node.kind == K::write_property) {
          std::vector<std::string> connected;
          for (std::size_t port = 0; port < node.input_properties.size() && port < node.inputs.size(); ++port)
            if (node.inputs[port]) connected.push_back(node.input_properties[port]);
          check.properties = graph_properties_for(document, *check.target, connected);
        }
      }
      if (same_structure) {
        // Only the document-dependent entries can differ from the program's.
        const auto& previous = cache.program[index];
        if (previous.target == check.target && previous.properties == check.properties && previous.error == check.error) continue;
      } else if (retained && same_program_node(cache.program[index], slot.ref, node, check)) continue;
      if (!program_changed) {
        program.assign(cache.program.begin(), cache.program.begin() + static_cast<std::ptrdiff_t>(index));
        program_changed = true;
      }
      program.push_back({slot.ref, node.id, node.kind, node.inputs, node.reference, node.input_outputs, node.input_properties,
                         std::move(check.target), std::move(check.properties), std::move(check.error)});
    }
  };
  // Resolve explicit locators against this sample. Compile the writer/dependency table only when
  // structural keys change, never for numeric/key/layout edits.
  for (const auto& owner : graph_objects(document)) for (const auto& attached : document.object_of(owner)->node_graphs) {
    if (pass.include_owner && !pass.include_owner(owner)) continue;
    if (!attached.enabled) continue;
    // A linked instance evaluates its source's nodes under its own owner and tag.
    const NodeGraphTag* authored = &attached;
    if (!attached.instance_tag.empty()) {
      const auto* source = graph_instance_source(document, attached);
      if (!source) {
        pass_diagnose(pass, {{owner, attached.id}, {}, "Instance source graph is missing. Restore it or make this graph unique."});
        continue;
      }
      auto instance = *source; instance.id = attached.id; instance.name = attached.name; instance.enabled = true;
      instance.instance_owner = attached.instance_owner; instance.instance_tag = attached.instance_tag;
      authored = &pass.resolved.emplace_back(std::move(instance));
    }
    const auto& authored_graph = *authored;
    const bool grouped = std::ranges::any_of(authored_graph.nodes, [](const auto& node) { return node.kind == K::group; });
    const bool linked = std::ranges::any_of(authored_graph.nodes, [](const auto& node) { return !node.settings_source.empty(); });
    const NodeGraphTag* selected = &authored_graph;
    const GraphEvaluationCache::Expansion* expansion{};
    if (grouped) {
      const auto* authored_owner = pass.retained && pass.authored && authored == &attached ? pass.authored->object_of(owner) : nullptr;
      expansion = &expansions.retained(owner, authored_graph, authored_owner && authored_owner == document.object_of(owner));
      for (const auto& diagnostic : expansion->diagnostics) pass_diagnose(pass, diagnostic);
      selected = &expansion->graph;
    } else if (linked) selected = &pass.resolved.emplace_back(resolved_graph_settings(authored_graph));
    add_slot(owner, *selected, expansion, false);
  }
  // FX Graph value parts (docs/features/fx-graph.md, section 15): once per object carrying
  // the Style, with that object as owner, after the object's own graphs.
  visit_driven_fx_graphs(document, [&](const Uuid& owner, const StyleDefinitionIntent&, const EffectEntry& effect) {
    if (pass.include_owner && !pass.include_owner(owner)) return;
    add_slot(owner, pass.resolved.emplace_back(fx_graph_value_graph(*effect.graph)), nullptr, true);
  });
  if (!program_changed && pass.contexts.size() != cache.program.size()) {
    program.assign(cache.program.begin(), cache.program.begin() + static_cast<std::ptrdiff_t>(pass.contexts.size()));
    program_changed = true;
  }
  if (program_changed) {
    cache.program = std::move(program);
    compile_writers(cache);
    ++pass.result.topology_compiles;
  }
  // A tag id repeated on one object (invalid input) takes the stack position of its last copy.
  if (pass.slots.size() > 1) {
    std::unordered_map<std::uint64_t, std::size_t> last;
    for (auto at = pass.slots.rbegin(); at != pass.slots.rend(); ++at) {
      const auto key = std::uint64_t{at->ref.owner.handle()} << 32 | at->ref.tag.handle();
      at->stack = last.try_emplace(key, at->stack).first->second;
    }
  }
  if (program_changed || !pass.index.built) build_index(pass);
  // Pin the authored document only for a recorded shared source, so an idle cache keeps no document.
  if (pass.retained && pass.authored && expansions.shared()) { pass.index.authored = *pass.authored; pass.index.authored_pass = pass.pass; }
  else { pass.index.authored.reset(); pass.index.authored_pass = 0; }
  // Every expansion of this pass now matches the program at its position.
  if (pass.index.verified.size() > 2 * cache.expansions.size() + 16) pass.index.verified.clear();
  for (const auto& slot : pass.slots)
    if (slot.expansion) pass.index.verified.insert_or_assign(slot.expansion, std::pair{slot.generation, slot.base});
  // Write diagnostics in program order: a missing target, else its unavailable connected ports.
  auto unavailable = pass.index.unavailable_ports.begin();
  for (std::uint32_t i = 0; i < cache.program.size(); ++i) {
    const auto& node = cache.program[i];
    if (node.kind != K::write_property) continue;
    if (!node.target) { pass_diagnose(pass, pass.contexts[i], node.error); continue; }
    for (; unavailable != pass.index.unavailable_ports.end() && unavailable->first == i; ++unavailable)
      pass_diagnose(pass, pass.contexts[i], "Property is unavailable on the referenced object.");
  }
  pass.writers.reserve(cache.writers.size());
  for (std::size_t i = 0; i < cache.writers.size(); ++i) {
    const auto& writer = cache.writers[i];
    pass.writers.push_back({pass.contexts[writer.node], &writer, &pass.index, i, *cache.program[writer.node].target, {}});
  }
}

void finish_graph_program(GraphPass& pass) {
  auto& cache = pass.cache;
  if (cache.program.size() > GraphEvaluationCache::limit) {
    cache.program.clear(); cache.writers.clear(); cache.destinations.clear();
    pass.index = {};
  }
  // Retained expansions are exactly this pass's, so every definition they use was checked.
  if (cache.expansions.size() > pass.used_expansions)
    std::erase_if(cache.expansions, [&](const auto& entry) { return entry.second.pass != pass.pass; });
  if (cache.definitions.size() > pass.checked_definitions.size())
    std::erase_if(cache.definitions, [&](const auto& entry) { return !pass.checked_definitions.contains(entry.first); });
}
}  // namespace vecto::core::graph_engine
