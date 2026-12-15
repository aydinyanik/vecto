#include "vecto/core/data_table_store.hpp"
#include "vecto/core/node_graph_data.hpp"
#include "node_graph_pass.hpp"

#include "node_graph_automata.hpp"
#include "node_graph_cloner_effectors.hpp"
#include "node_graph_deformer_fields.hpp"
#include "node_graph_primitive_fields.hpp"
#include "node_graph_modifier_references.hpp"
#include "node_graph_program.hpp"
#include "node_graph_trail.hpp"
#include "graph_modeling_velocity.hpp"
#include "vecto/core/authored_property.hpp"
#include "vecto/core/graph_particles.hpp"
#include "vecto/core/node_graph_groups.hpp"
#include "vecto/core/node_graph_loops.hpp"
#include "vecto/core/node_graph_modeling.hpp"
#include "vecto/core/node_graph_modifiers.hpp"
#include "vecto/core/graph_elements.hpp"
#include "vecto/core/node_graph_tag_properties.hpp"
#include "vecto/core/surface_stabilize.hpp"

#include <algorithm>
#include <cmath>
#include <iterator>
#include "vecto/core/property_graph_node_kind.hpp"

namespace vecto::core::graph_engine {
namespace {
using Edge = detail::GraphProgramIndex::Edge;

void numeric_input(GraphValue& value, bool vector) {
  if (vector) {
    if (const auto* number = std::get_if<double>(&value)) value = Point{*number, *number};
  } else if (const auto* point = std::get_if<Point>(&value)) value = double(point->x);
}

bool same_parameters(const PropertyGraphNode& previous, const PropertyGraphNode& node) {
  if (previous.position == node.position && previous.name == node.name) return previous == node;
  auto comparable = node;
  comparable.position = previous.position; comparable.name = previous.name;
  return previous == comparable;
}

std::string operation_key(const Context& ctx, std::string_view socket) {
  return ctx.graph().owner.text() + ':' + ctx.graph().tag.text() + ':' + ctx.node->id.text() + ':' + std::string(socket);
}

// The retained operation entry of (ctx, socket), or null when none is stored; `key` receives the
// entry's string key when it had to be built.
GraphEvaluationCache::Value* operation_entry(GraphPass& pass, const Context& ctx, std::uint32_t slot, std::string_view socket,
                                             std::string& key) {
  auto& index = pass.index;
  if (slot != kNoSlot) {
    auto& known = index.operations[slot];
    if (known.value && known.epoch == index.operations_epoch) return known.value;
  }
  key = operation_key(ctx, socket);
  const auto at = pass.cache.values.find(key);
  if (at == pass.cache.values.end()) return nullptr;
  if (slot != kNoSlot) index.operations[slot] = {&at->second, index.operations_epoch, 0};
  return &at->second;
}

// Ordinary operations and native nodes: one retained last-input entry per node and socket.
std::optional<GraphValue> evaluate_operation(GraphPass& pass, const Context& ctx, std::string_view socket, std::uint32_t slot) {
  const auto& node = *ctx.node;
  const auto& document = pass.document;
  std::optional<GraphValue> value;
  // Argument tuples reuse one buffer per recursion depth.
  const auto depth = pass.argument_depth++;
  if (pass.arguments.size() <= depth) pass.arguments.resize(depth + 1);
  struct Leave final { std::size_t& depth; ~Leave() { --depth; } } leave{pass.argument_depth};
  const auto input_count = pass.index.input_count[ctx.index()];
  bool ready = true;
  {
    auto& args = pass.arguments[depth];
    args.clear();
    args.reserve(input_count);
  }
  for (std::size_t port = 0; port < input_count; ++port) {
    // Image Trace reads its wired image itself, off the evaluation thread (node_graph_image_trace).
    if (!graph_input_active(node.kind, port) || graph_modifier_image_input(node, port)) {
      pass.arguments[depth].emplace_back(0.);
      continue;
    }
    auto v = pass_input(pass, ctx, port);
    if (v) pass.arguments[depth].push_back(std::move(*v)); else ready = false;
  }
  auto& args = pass.arguments[depth];
  if (!ready) { pass_diagnose(pass, ctx, "Input is unavailable because its source could not be evaluated."); return value; }
  std::string error;
  // Velocity reads its owner's keyed motion; as arguments, the cache below compares it too.
  if (node.kind == K::velocity &&
      !append_graph_velocity_motion(pass.authored ? *pass.authored : document, ctx.graph().owner, pass.frame, args, error)) {
    pass_diagnose(pass, ctx, error);
    return value;
  }
  double seconds = 0, fps = 0;
  if (graph_node_uses_time(node)) {
    const auto* board = document.owning_artboard(ctx.graph().owner);
    fps = board ? board->timeline.fps : document.timeline().fps;
    seconds = pass.frame / fps;
  }
  GeometryEvaluationContext node_context;
  // Transform ignores quality and view, so it keeps its cache across Interactive/Final switches.
  if (node.kind == K::bend || (node.kind == K::modifier && node.native_type != "modifier.generate.transform")) {
    const auto owner = (pass.geometry_document ? *pass.geometry_document : document).world_matrix(ctx.graph().owner).value_or(AffineTransform{});
    node_context = {pass.geometry_context.quality, compose(pass.geometry_context.local_to_view, owner),
        compose(pass.geometry_context.local_to_document, owner), fps};
  }
  std::string key;
  auto* previous = operation_entry(pass, ctx, slot, socket, key);
  // An entry recorded against the retained expansion this node lives in has its parameters.
  const auto generation = ctx.slot->generation;
  auto* known = slot != kNoSlot ? &pass.index.operations[slot] : nullptr;
  const bool same = previous && ((generation && known && known->source == generation) || same_parameters(previous->parameters, node));
  if (same && known && generation) known->source = generation;
  // A referencing modifier reads document state its arguments do not capture; its native keeps its own cache.
  // So does Trail, whose output is its graph-owned history of earlier frames.
  const bool trail = node.kind == K::modifier && node.native_type == "modifier.generate.trail";
  // Automata output depends on its graph-owned population of earlier clock ticks.
  const bool automata = node.kind == K::automata;
  const bool referencing = trail || automata || graph_modifier_reference(node) != nullptr;
  const auto* effectors = node.kind == K::cloner && args.size() > 1 ? std::get_if<GraphEffectorPtr>(&args[1]) : nullptr;
  const bool effected = effectors && *effectors;
  // A Primitive, Bend or deformer Modifier node with Fields wired into its sockets (MAT-012).
  const bool fielded = graph_node_fielded(node, args);
  // A Data Table reads the pass's pinned tables, which its arguments do not capture.
  const bool data = node.kind == K::data_table;
  if (!referencing && !data && same && previous->inputs == args && previous->seconds == seconds && previous->geometry_context == node_context) {
    value = previous->result; error = previous->error; ++pass.result.cache_hits;
  } else {
    value = trail ? evaluate_graph_trail(pass, ctx, args, error, node_context) :
        automata ? evaluate_graph_automata(pass, ctx, args, error, seconds) :
        referencing ? evaluate_graph_modifier_reference(pass, ctx, args, error, seconds, node_context) :
        graph_is_data(node.kind) ? evaluate_graph_data(pass_data_tables(pass), node, args, socket, error) :
        graph_is_modeling(node.kind) ? evaluate_graph_modeling(node, args, socket, error) :
        effected ? evaluate_graph_cloner_effectors(pass, ctx, args, error, seconds) :
        fielded && node.kind == K::primitive ? evaluate_graph_primitive_fields(pass, ctx, args, error) :
        fielded ? evaluate_graph_deformer_fields(pass, ctx, args, error, seconds, node_context) :
        graph_is_native(node.kind) ? evaluate_graph_native(node, args, error, seconds, node_context) : graph_operation(node, args, seconds, error);
    ++pass.result.operations;
    if (!previous) {
      auto& values = pass.cache.values;
      if (values.size() >= GraphEvaluationCache::limit) { values.clear(); ++pass.index.operations_epoch; }
      if (key.empty()) key = operation_key(ctx, socket);
      previous = &values.insert_or_assign(std::move(key), GraphEvaluationCache::Value{node, args, seconds, value, error, node_context})
          .first->second;
      if (known) *known = {previous, pass.index.operations_epoch, generation};
    } else {
      // The parameters already compare equal (layout and name aside) unless they changed.
      if (!same) previous->parameters = node;
      // Element-wise, so the stored tuple keeps its size and capacity (input_count).
      if (previous->inputs.size() == args.size()) std::ranges::move(args, previous->inputs.begin());
      else previous->inputs.assign(std::make_move_iterator(args.begin()), std::make_move_iterator(args.end()));
      previous->seconds = seconds; previous->result = value;
      previous->error = error; previous->geometry_context = node_context;
      if (known && generation) known->source = generation;
    }
  }
  if (!error.empty()) pass_diagnose(pass, ctx, error);
  return value;
}

std::optional<GraphValue> constant_value(const GraphPass& pass, const Context& ctx) {
  const auto& node = *ctx.node;
  const auto* board = pass.document.owning_artboard(ctx.graph().owner);
  const double fps = board ? board->timeline.fps : pass.document.timeline().fps;
  switch (node.kind) {
    case K::number: return node.number;
    case K::integer: return node.integer;
    case K::boolean: return node.boolean_values[0];
    case K::string: return node.string_values[0];
    case K::geometry_output: return std::string(geometry_output_name(node.enum_value));
    case K::time_frame: return pass.frame;
    case K::time_seconds: return pass.frame / fps;
    case K::time_fps: return fps;
    default: return std::nullopt;
  }
}

std::optional<GraphValue> group_value(GraphPass& pass, const Context& ctx) {
  const auto& node = *ctx.node;
  GraphSocketDefinition spec; spec.type = static_cast<GraphSocketType>(node.integer);
  const auto fallback = graph_socket_value(spec, &node.group_values.front());
  auto value = graph_input(node, 0) ? pass_input(pass, ctx, 0) : std::optional<GraphValue>{fallback};
  if (value) {
    if (spec.type == GraphSocketType::vector2) numeric_input(*value, true);
    if (spec.type == GraphSocketType::number) numeric_input(*value, false);
    const auto* field = std::get_if<GraphParticleFieldPtr>(&*value);
    const bool attribute = field && *field &&
        ((spec.type == GraphSocketType::number && (*field)->type == GraphParticleField::Type::number) ||
         (spec.type == GraphSocketType::integer && (*field)->type == GraphParticleField::Type::integer) ||
         (spec.type == GraphSocketType::vector3 && (*field)->type == GraphParticleField::Type::vector3));
    const bool element = std::holds_alternative<GraphElementFieldPtr>(*value) && graph_element_type(*value) == spec.type;
    if (!attribute && !element && value->index() != fallback.index()) { pass_diagnose(pass, ctx, "Group socket type does not match its connection."); value.reset(); }
  }
  return value;
}
}  // namespace

void GraphMemo::reset(std::size_t slots) { dense_.assign(slots, {}); sparse_.clear(); depth_ = 0; }
MemoValue* GraphMemo::find(std::uint32_t context, std::uint32_t slot, std::string_view socket) {
  if (!depth_ && slot != kNoSlot) return dense_[slot].state ? &dense_[slot] : nullptr;
  const auto at = sparse_.find(View{context, socket});
  return at == sparse_.end() ? nullptr : &at->second;
}
void GraphMemo::set(std::uint32_t context, std::uint32_t slot, std::string_view socket, MemoValue value) {
  if (!depth_ && slot != kNoSlot) { dense_[slot] = std::move(value); return; }
  if (const auto at = sparse_.find(View{context, socket}); at != sparse_.end()) at->second = std::move(value);
  else sparse_.emplace(Key{context, std::string(socket)}, std::move(value));
}
GraphMemo::Sparse GraphMemo::enter_iteration() {
  auto outer = std::move(sparse_);
  sparse_.clear();
  ++depth_;
  return outer;
}
void GraphMemo::leave_iteration(Sparse&& outer) noexcept { sparse_ = std::move(outer); --depth_; }

GraphPass::GraphPass(const Document& document, double frame, const Document* authored, GraphEvaluationCache& cache,
                     std::span<const GraphNodeRef> inspected, const GeometryEvaluationContext& geometry_context,
                     const std::function<bool(const Uuid&)>& include_owner, const ImagePixelResolver& images,
                     const SoundAudioResolver& audio, std::int64_t preview_iteration, std::stop_token cancellation,
                     const EvalContext* outer, GraphEvaluation& result)
    : document(document), frame(frame), authored(authored), cache(cache), index(cache.index.get()), inspected(inspected),
      geometry_context(geometry_context), include_owner(include_owner), images(images), audio(audio),
      preview_iteration(preview_iteration), cancellation(std::move(cancellation)), outer(outer), result(result),
      pass(++cache.passes), resources(document, frame, geometry_context, images, audio, outer),
      authored_resources(authored ? *authored : document, frame, geometry_context, images, audio, outer), validation(document) {}

const DataTableSnapshot* pass_data_tables(GraphPass& pass) {
  if (pass.data_tables) return pass.data_tables;
  if (!pass.embedded_tables) pass.embedded_tables = DataTableSnapshot::from_document(pass.document);
  return pass.embedded_tables.get();
}

void pass_diagnose(GraphPass& pass, const Context& ctx, std::string text) {
  if (const auto* origin = ctx.origin()) pass.result.diagnostics.push_back({origin->graph, origin->node, std::move(text)});
  else pass.result.diagnostics.push_back({ctx.graph(), ctx.node->id, std::move(text)});
}
void pass_diagnose(GraphPass& pass, GraphDiagnostic diagnostic) { pass.result.diagnostics.push_back(std::move(diagnostic)); }
GraphEvaluation::Inspection pass_inspection(const Context& ctx, std::optional<GraphValue> value, std::string socket) {
  if (const auto* origin = ctx.origin())
    return {origin->graph, origin->node, std::move(value), origin->socket.empty() ? std::move(socket) : origin->socket};
  return {ctx.graph(), ctx.node->id, std::move(value), std::move(socket)};
}
void pass_order(GraphPass& pass, const Context& ctx, const std::optional<GraphValue>& value, std::string_view socket) {
  auto& order = pass.result.order;
  if (order.size() >= GraphEvaluationCache::limit) return;
  if (!pass.inspected.empty()) pass.order_raw.emplace_back(ctx.index(), std::string(socket));
  if (const auto* origin = ctx.origin())
    order.emplace_back(origin->graph, origin->node, value, origin->socket.empty() ? std::string(socket) : origin->socket);
  else order.emplace_back(ctx.graph(), ctx.node->id, value, std::string(socket));
}

std::optional<GraphValue> pass_input(GraphPass& pass, const Context& ctx, std::size_t port) {
  const auto& node = *ctx.node;
  const auto edges = pass.index.inputs(ctx.index());
  const auto edge = port < edges.size() ? edges[port] : Edge{};
  if (edge.source == Edge::kNone) {
    if (graph_is_modeling(node.kind)) { std::string error; return graph_modeling_input(node, port, {}, error); }
    if (graph_has_loop_controls(node.kind)) { std::string error; return graph_loop_input(node, port, {}, error); }
    if (graph_is_particle(node.kind))
      if (const auto fallback = graph_particle_default_input(node, port)) return fallback;
    if ((node.kind == K::field && port == 0) || (node.kind == K::sample_field && port == 5) ||
        (node.kind == K::effector_list && port < graph_native_input_count(node))) return GraphFieldPtr{};
    if ((node.kind == K::cloner || node.kind == K::automata) && port == 1 && graph_native_input_count(node) == 2)
      return GraphEffectorPtr{};
    // An unwired Selection selects everything; an unwired value socket (an empty expression)
    // leaves the node's fill or stroke as authored.
    if (graph_set_appearance_socket(node.kind, port))
      return port == kGraphSetAppearanceSelectionPort ? GraphValue{true} : GraphValue{GraphElementFieldPtr{}};
    if (node.kind == K::modifier && port < graph_geometry_input_count(node)) return GraphValue{GraphGeometryPtr{}};
    const auto property = port - graph_native_input_count(node);
    if (graph_is_native(node.kind) && property < node.native_values.size())
      return std::visit([](const auto& v) { return GraphValue{v}; }, node.native_values[property]);
    switch (pass.index.port_default(ctx.index(), port, node.kind)) {
      case PortDefault::boolean: return GraphValue{node.boolean_values[port]};
      case PortDefault::string: return GraphValue{node.string_values[port]};
      case PortDefault::noise: return graph_noise_input_value(node, port);
      case PortDefault::number: return GraphValue{node.input_values[port]};
      case PortDefault::vector: return GraphValue{node.vector_values[port]};
      case PortDefault::none: break;
    }
    pass_diagnose(pass, ctx, "Connect a value of the required type."); return {};
  }
  if (edge.source == Edge::kMissing) { pass_diagnose(pass, ctx, "Input source no longer exists."); return {}; }
  auto value = pass_evaluate(pass, pass.contexts[static_cast<std::size_t>(edge.source)], graph_input_output(node, port), edge.slot);
  if (value && graph_has_loop_controls(node.kind)) {
    std::string error; value = graph_loop_input(node, port, value, error); if (!error.empty()) pass_diagnose(pass, ctx, error);
  }
  if (value) {
    const auto kind = node.kind;
    if (graph_is_modeling(kind)) {
      std::string error; value = graph_modeling_input(node, port, value, error);
      if (!error.empty()) pass_diagnose(pass, ctx, error);
      if (!value) return {};
    }
    // Set Appearance samples its Selection and its value sockets per curve; no other native
    // input takes an expression.
    const bool per_curve = graph_set_appearance_socket(kind, port) != nullptr;
    if (std::holds_alternative<GraphElementFieldPtr>(*value) && !per_curve &&
        (graph_has_target(kind) || graph_is_native(kind) || graph_has_loop_controls(kind) || kind == K::output_geometry)) {
      pass_diagnose(pass, ctx, "Element expressions need a geometry-domain consumer; they cannot drive scene properties or scalar geometry inputs.");
      return {};
    }
    if (std::holds_alternative<GraphParticleFieldPtr>(*value) &&
        (graph_has_target(kind) || (graph_is_native(kind) && !graph_is_particle(kind)) || kind == K::output_geometry)) {
      pass_diagnose(pass, ctx, "Particle stage violation: per-particle attributes cannot drive scene geometry, property writers, or force queries.");
      return {};
    }
    switch (pass.index.port_conversion(ctx.index(), port, kind)) {
      case PortConversion::vector: numeric_input(*value, true); break;
      case PortConversion::number: numeric_input(*value, false); break;
      case PortConversion::authored:
        // A native property's Number-ness is its authored value's type; a Noise parameter's, its default's.
        if (graph_is_native(kind)) {
          const auto property = port - graph_native_input_count(node);
          if (property < node.native_values.size() && std::holds_alternative<double>(node.native_values[property])) numeric_input(*value, false);
        } else if (std::holds_alternative<double>(graph_noise_input_value(node, port))) numeric_input(*value, false);
        break;
      case PortConversion::none: break;
    }
  }
  return value;
}

std::optional<GraphValue> pass_evaluate(GraphPass& pass, const Context& ctx, std::string_view socket, std::uint32_t slot) {
  if (ctx.node->kind == K::loop_begin) return loop_begin_value(pass, ctx, socket);
  const auto at = ctx.index();
  if (slot == kNoSlot) slot = pass.index.slot(at, socket);
  if (const auto* known = pass.memo.find(at, slot, socket)) {
    if (known->state == 1) pass_diagnose(pass, ctx, "Cycle detected. Disconnect a wire in this branch.");
    return known->number;
  }
  pass.memo.set(at, slot, socket, {1, {}});
  if (loop_exhausted(pass)) { pass.memo.set(at, slot, socket, {2, {}}); return {}; }
  const auto& node = *ctx.node;
  std::optional<GraphValue> value;
  if (!node.settings_source.empty() && !graph_node_settings(ctx.tag(), node.id))
    pass_diagnose(pass, ctx, "Instance settings source is missing. Restore the source or delete this instance.");
  else switch (static_cast<GraphDispatch>(pass.index.dispatch[at])) {
    case GraphDispatch::loop_controls: value = loop_operation(pass, ctx, socket); break;
    case GraphDispatch::group_value: value = group_value(pass, ctx); break;
    case GraphDispatch::property_read: value = evaluate_property_read(pass, ctx, socket); break;
    case GraphDispatch::query: value = evaluate_pass_query(pass, ctx, socket); break;
    case GraphDispatch::operation: value = evaluate_operation(pass, ctx, socket, slot); break;
    case GraphDispatch::constant: value = constant_value(pass, ctx); break;
  }
  pass.memo.set(at, slot, socket, {2, value});
  if (!in_loop(pass)) pass_order(pass, ctx, value, socket);
  return value;
}

bool pass_stacked(const GraphPass& pass, const std::vector<std::size_t>& list) noexcept {
  for (std::size_t i = 1; i < list.size(); ++i) {
    const auto& previous = pass.writers[list[i - 1]].context;
    const auto& next = pass.writers[list[i]].context;
    if (previous.graph().owner != next.graph().owner || previous.slot->stack >= next.slot->stack) return false;
  }
  return true;
}

std::optional<std::size_t> pass_previous_writer(const GraphPass& pass, const std::vector<std::size_t>& list,
                                                const Context& reader) noexcept {
  if (!pass_stacked(pass, list)) return {};
  for (auto at = list.rbegin(); at != list.rend(); ++at)
    if (pass.writers[*at].context.graph().owner == reader.graph().owner && pass.writers[*at].context.slot->stack < reader.slot->stack)
      return *at;
  return {};
}

std::optional<GraphValue> pass_write(GraphPass& pass, std::size_t index) {
  auto& writer = pass.writers[index];
  auto& cached = writer.value;
  if (cached.state) {
    if (cached.state == 1) pass_diagnose(pass, writer.context, "Cycle detected through a Result property read.");
    return cached.number;
  }
  cached.state = 1;
  const auto& property = writer.compiled->property;
  const auto& lists = writer.index->writers[writer.position];
  // Destinations stay keyed by the object; an FX parameter publishes on its Style definition.
  const auto sample_owner = graph_property_owner(pass.document, writer.target, lists.first);
  const auto& first_writers = *lists.first_writers;
  const auto* second_writers = property.second.empty() ? nullptr : lists.second_writers;
  if (!pass_stacked(pass, first_writers) || (second_writers && !pass_stacked(pass, *second_writers)))
    pass_diagnose(pass, writer.context, "Multiple enabled writers target this property. Disable or reconnect one.");
  else {
    cached.number = pass_input(pass, writer.context, writer.compiled->port);
    if (cached.number) {
      auto& value = *cached.number;
      if (property.type == AnimationValueType::number) numeric_input(value, !property.second.empty());
      // FX Graph values (a Repeat zone's Iteration, math) drive integer FX parameters rounded.
      if (writer.context.slot->fx && property.type == AnimationValueType::integer)
        if (const auto* n = std::get_if<double>(&value); n && std::isfinite(*n)) value = static_cast<std::int64_t>(std::llround(*n));
      bool valid = false;
      if (!property.second.empty()) {
        auto* p = std::get_if<Point>(&value);
        valid = p && std::isfinite(p->x) && std::isfinite(p->y);
        if (valid) {
          p->x = std::clamp(p->x, property.minimum, property.maximum);
          p->y = std::clamp(p->y, property.minimum, property.maximum);
        }
      } else if (property.type == AnimationValueType::number) {
        auto* n = std::get_if<double>(&value);
        valid = n && std::isfinite(*n);
        if (valid) *n = std::clamp(*n, property.minimum, property.maximum);
      } else if (property.type == AnimationValueType::integer) valid = std::holds_alternative<std::int64_t>(value);
      else if (property.type == AnimationValueType::color) {
        const auto* c = std::get_if<Color>(&value); valid = c && valid_color(*c);
      } else if (property.type == AnimationValueType::boolean) valid = std::holds_alternative<bool>(value);
      else if (property.type == AnimationValueType::text) {
        const auto* text = std::get_if<std::string>(&value);
        valid = text && valid_graph_string(*text);
      }
      if (valid && property.id != kGraphTextContent && property.id != kImageSource) {
        std::visit([&](const auto& v) {
          if constexpr (std::is_same_v<std::decay_t<decltype(v)>, Point>)
            valid = pass.validation.apply(sample_owner, lists.first, v.x, writer.compiled->first) &&
                pass.validation.apply(sample_owner, property.second, v.y, writer.compiled->second);
          else if constexpr (std::is_constructible_v<AnimationValue, decltype(v)>)
            valid = pass.validation.apply(sample_owner, property.id, v, writer.compiled->first);
          else valid = false;
        }, value);
      }
      if (!valid) {
        pass_diagnose(pass, writer.context, std::string(property.label) + " has an incompatible type or an out-of-range value.");
        cached.number.reset();
      }
    }
    if (!cached.number) pass_diagnose(pass, writer.context, "Write suspended: its input could not be evaluated.");
  }
  cached.state = 2;
  const bool fx = writer.context.slot->fx;
  if (!cached.number && !fx) pass.failed_writes.push_back({sample_owner, lists.first, property.second});
  // Only the top of a stack publishes; lower writers feed it through Animated reads.
  const bool first_top = first_writers.back() == index;
  const bool second_top = !second_writers || second_writers->back() == index;
  // An FX Graph's values override the FX of the object evaluating it, never its Style.
  if (fx) {
    // FX parameters are single channels: no Vec2D pairs.
    if (cached.number && first_top)
      std::visit([&](const auto& v) {
        if constexpr (std::is_constructible_v<AnimationValue, decltype(v)> &&
                      !std::is_same_v<std::decay_t<decltype(v)>, Point>)
          pass.result.fx_overrides.push_back(
              {writer.target, {writer.context.node->id, sample_owner, std::string(property.id), v, writer.compiled->first}});
      }, *cached.number);
    pass_order(pass, writer.context, cached.number);
    return cached.number;
  }
  if (cached.number) std::visit([&](const auto& value) {
    if constexpr (std::is_same_v<std::decay_t<decltype(value)>, Point>) {
      if (first_top) pass.result.writes.push_back({writer.context.node->id, sample_owner, lists.first, value.x, writer.compiled->first});
      if (second_top) pass.result.writes.push_back({writer.context.node->id, sample_owner, property.second, value.y, writer.compiled->second});
    } else if constexpr (std::is_constructible_v<AnimationValue, decltype(value)>) {
      if (first_top) {
        pass.result.writes.push_back({writer.context.node->id, sample_owner, std::string(property.id), value, writer.compiled->first});
        if constexpr (std::is_same_v<std::decay_t<decltype(value)>, double> || std::is_same_v<std::decay_t<decltype(value)>, std::string>)
          pass_solved_write(pass, writer, sample_owner, property.id);
      }
    }
  }, *cached.number);
  pass_order(pass, writer.context, cached.number);
  return cached.number;
}

bool pass_solved_camera_owner(GraphPass& pass, const Uuid& owner) {
  if (!pass.solved_camera_owners) {
    auto& owners = pass.solved_camera_owners.emplace();
    for (const auto& ctx : pass.contexts)
      if (ctx.node->kind == PropertyGraphNodeKind::solved_camera_sample && std::ranges::find(owners, ctx.graph().owner) == owners.end())
        owners.push_back(ctx.graph().owner);
  }
  return std::ranges::find(*pass.solved_camera_owners, owner) != pass.solved_camera_owners->end() && camera_of(pass.document, owner);
}

bool pass_coupled_failed(GraphPass& pass, std::size_t index) {
  const auto& writers = pass.writers;
  const auto& property = writers[index].index->writers[writers[index].position].first;
  // Camera channels form a group only on a Solved Camera; the owner is looked up only for them.
  auto group = graph_coupled_group(property);
  bool camera = false;
  if (!group) {
    group = graph_coupled_group(property, true);
    if (!group || !pass_solved_camera_owner(pass, writers[index].target)) return false;
    camera = true;
  }
  for (std::size_t j = 0; j < writers.size(); ++j)
    if (j != index && writers[j].target == writers[index].target && writers[j].value.state != 1 &&
        graph_coupled_group(writers[j].index->writers[writers[j].position].first, camera) == group && !pass_write(pass, j))
      return true;
  return false;
}

const Document* pass_track_placement(GraphPass& pass, const std::vector<Uuid>& chain, std::string& error) {
  auto& writers = pass.writers;
  if (!pass.indexed_transforms) {
    pass.indexed_transforms = true;
    // A footage's placement includes the plate warp of its stabilizing Corner Pins: their writes
    // (corners and mode, by the Perspective Stabilize graph) apply before a conversion reads them.
    std::unordered_map<Uuid, std::vector<std::string>> pins;
    for (std::size_t i = 0; i < writers.size(); ++i) {
      const auto& property = writers[i].index->writers[writers[i].position].first;
      if (property.starts_with("transform.")) { pass.transform_writers[writers[i].target].push_back(i); continue; }
      if (!property.starts_with("effect.")) continue;
      auto [found, inserted] = pins.try_emplace(writers[i].target);
      if (inserted)
        for (const auto& [ref, stabilize] : surface_stabilizes(pass.document, writers[i].target))
          found->second.push_back("effect." + stabilize.effect.text() + ".corner_pin.");
      if (std::ranges::any_of(found->second, [&](const std::string& prefix) { return property.starts_with(prefix); }))
        pass.transform_writers[writers[i].target].push_back(i);
    }
  }
  bool written{};
  for (const auto& id : chain) {
    const auto at = pass.transform_writers.find(id);
    if (at == pass.transform_writers.end()) continue;
    for (const auto index : at->second) {
      if (writers[index].value.state == 1) { error = "A parent's or the footage's transform depends on this track (cycle)"; return nullptr; }
      const auto value = pass_write(pass, index);
      if (!value) continue;
      if (!pass.placed) pass.placed = pass.document;
      written = true;
      if (!pass.placed_writers.insert(index).second) continue;
      const auto& writer = writers[index];
      const auto& lists = writer.index->writers[writer.position];
      const auto& property = writer.compiled->property;
      const bool first_top = lists.first_writers->back() == index;
      const bool second_top = property.second.empty() || lists.second_writers->back() == index;
      // As the pass publishes it: an FX parameter on its Style definition.
      const auto owner = graph_property_owner(pass.document, writer.target, lists.first);
      std::visit([&](const auto& v) {
        if constexpr (std::is_same_v<std::decay_t<decltype(v)>, Point>) {
          if (first_top) (void)apply_graph_property_sample(*pass.placed, {{}, owner, lists.first, v.x});
          if (second_top && !property.second.empty()) (void)apply_graph_property_sample(*pass.placed, {{}, owner, property.second, v.y});
        } else if constexpr (std::is_constructible_v<AnimationValue, decltype(v)>) {
          if (first_top) (void)apply_graph_property_sample(*pass.placed, {{}, owner, std::string(property.id), v});
        }
      }, *value);
    }
  }
  return written ? &*pass.placed : nullptr;
}
}  // namespace vecto::core::graph_engine
