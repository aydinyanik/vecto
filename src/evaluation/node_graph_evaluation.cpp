// The shared node-graph engine: one pass compiles the enabled graph tags (node_graph_program),
// evaluates every writer and output through the pass's dense index (node_graph_pass) and publishes
// the writes, outputs, viewers, inspections and diagnostics, mapped back to the authored nodes.
#include "vecto/core/node_graph.hpp"
#include "node_graph_pass.hpp"
#include "node_graph_program.hpp"
#include "vecto/core/graph_particles.hpp"
#include "vecto/core/node_graph_coupled_writes.hpp"
#include "vecto/core/node_graph_groups.hpp"
#include "vecto/core/node_graph_tag_properties.hpp"
#include "vecto/core/eval_context.hpp"
#include "vecto/core/fx_graph.hpp"
#include "vecto/core/graph_effects.hpp"

#include <algorithm>
#include <chrono>
#include <unordered_map>

namespace vecto::core {
namespace {
using graph_engine::Context;
using graph_engine::GraphPass;
using graph_engine::K;

void publish_outputs(GraphPass& pass) {
  auto& result = pass.result;
  const auto& document = pass.document;
  std::unordered_map<Uuid, std::size_t> geometry_writers, particle_writers;
  // One connected Geometry Output per graph tag; tags on one object stack in order and the
  // topmost output replaces the object's geometry.
  std::unordered_map<std::uint64_t, std::size_t> tag_geometry_writers;
  const auto tag_key = [](const Context& ctx) { return std::uint64_t{ctx.graph().owner.handle()} << 32 | ctx.graph().tag.handle(); };
  for (const auto& ctx : pass.contexts) if (ctx.node->kind == K::output_geometry && graph_input(*ctx.node, 0)) {
    ++geometry_writers[ctx.graph().owner];
    ++tag_geometry_writers[tag_key(ctx)];
  }
  for (const auto& ctx : pass.contexts) if (ctx.node->kind == K::output_particles && graph_input(*ctx.node, 0))
    ++particle_writers[ctx.graph().owner];
  const auto count = [](const auto& map, const auto& key) {
    const auto at = map.find(key);
    return at == map.end() ? std::size_t{} : at->second;
  };
  for (const auto& ctx : pass.contexts) if (ctx.node->kind == K::output_geometry) {
    const auto owner = ctx.graph().owner;
    if (count(particle_writers, owner) && count(geometry_writers, owner)) {
      graph_engine::pass_diagnose(pass, ctx, "Competing Particle/Geometry Outputs target this owner. Disconnect or disable one."); continue;
    }
    if (count(tag_geometry_writers, tag_key(ctx)) > 1) {
      graph_engine::pass_diagnose(pass, ctx, "Multiple enabled Geometry Outputs in this graph. Disable or disconnect one."); continue;
    }
    const auto value = graph_engine::pass_input(pass, ctx, 0);
    const auto* geometry = value ? std::get_if<GraphGeometryPtr>(&*value) : nullptr;
    if (geometry && *geometry) result.geometry.insert_or_assign(owner.text(), *geometry);
    else graph_engine::pass_diagnose(pass, ctx, "Geometry Output needs a connected geometry value; the object's source is retained.");
    graph_engine::pass_order(pass, ctx, value);
  }
  // Rasterize nodes read the geometry wired into them (procedural-materials.md 4.1); the image
  // part draws it.
  for (const auto& ctx : pass.contexts) if (ctx.node->kind == K::fx_rasterize && graph_input(*ctx.node, 0)) {
    const auto value = graph_engine::pass_input(pass, ctx, 0);
    const auto* geometry = value ? std::get_if<GraphGeometryPtr>(&*value) : nullptr;
    if (geometry && *geometry) result.rasterized.insert_or_assign(graph_rasterize_key(ctx.graph().owner, ctx.node->id), *geometry);
    else graph_engine::pass_diagnose(pass, ctx, "Rasterize needs a connected geometry value.");
    graph_engine::pass_order(pass, ctx, value);
  }
  // FX node parameters (MAT-012): a wired value writes the parameter on the object; the
  // renderer samples a Field wired into a Field socket per pixel.
  for (const auto& ctx : pass.contexts) {
    if (!fx_graph_member_node(ctx.node->kind) || ctx.slot->fx) continue;
    for (std::size_t port = kFxGraphMaxInputs; port < ctx.node->inputs.size(); ++port) {
      if (!graph_input(*ctx.node, port)) continue;
      if (const auto parameter = fx_graph_parameter(*ctx.node, port); !parameter.empty()) {
        const auto value = graph_engine::pass_input(pass, ctx, port);
        if (value) std::visit([&](const auto& v) {
          if constexpr (std::is_constructible_v<AnimationValue, decltype(v)> && !std::is_same_v<std::decay_t<decltype(v)>, Point>)
            result.writes.push_back({ctx.node->id, ctx.graph().owner, effect_animation_property(ctx.node->id, parameter), v, {}});
        }, *value);
        else graph_engine::pass_diagnose(pass, ctx, "A driven FX parameter needs a connected value.");
        graph_engine::pass_order(pass, ctx, value);
        continue;
      }
      const auto field = graph_fx_field_socket(*ctx.node, port);
      if (field.empty()) continue;
      const auto value = graph_engine::pass_input(pass, ctx, port);
      const auto* wired = value ? std::get_if<GraphFieldPtr>(&*value) : nullptr;
      if (wired && *wired) result.fx_fields.insert_or_assign(graph_fx_field_key(ctx.graph().owner, ctx.node->id, field), *wired);
      else graph_engine::pass_diagnose(pass, ctx, "A Field socket needs a connected Field.");
      graph_engine::pass_order(pass, ctx, value);
    }
  }
  for (const auto& ctx : pass.contexts) if (ctx.node->kind == K::output_particles) {
    const auto owner = ctx.graph().owner;
    if (count(particle_writers, owner) > 1 || (count(particle_writers, owner) && count(geometry_writers, owner))) {
      graph_engine::pass_diagnose(pass, ctx, "Competing Particle/Geometry Outputs target this owner. Disconnect or disable one."); continue;
    }
    std::string error;
    if (graph_particle_dependency_error(document, owner, ctx.tag(), error)) { graph_engine::pass_diagnose(pass, ctx, error); continue; }
    const auto value = graph_engine::pass_input(pass, ctx, 0);
    const auto* recipe = value ? std::get_if<GraphParticleRecipePtr>(&*value) : nullptr;
    if (recipe && *recipe && (*recipe)->stage == GraphParticleStage::instanced)
      result.particles.emplace(owner.text(), *recipe);
    else graph_engine::pass_diagnose(pass, ctx, "Particle Output needs Instance on Particles; no population is published.");
    graph_engine::pass_order(pass, ctx, value);
  }
  for (const auto& ctx : pass.contexts) if (ctx.node->kind == K::viewer) {
    // An image node is shown by the canvas (procedural-materials.md 6.2), not by this pass.
    const auto& viewed = graph_input(*ctx.node, 0);
    const auto* source = viewed ? graph_node(ctx.tag(), *viewed) : nullptr;
    const bool image = source && fx_graph_node_kind(source->kind);
    const auto value = image ? std::optional<GraphValue>{} : graph_engine::loop_viewer(pass, ctx);
    if (viewed && !value && !image && !graph_engine::loop_previewed(pass, ctx))
      graph_engine::pass_diagnose(pass, ctx, "Viewer input is unavailable. Check the connected source.");
    result.viewers.push_back(graph_engine::pass_inspection(ctx, value, {}));
    if (result.order.size() < GraphEvaluationCache::limit) {
      if (!pass.inspected.empty()) pass.order_raw.emplace_back(ctx.index(), std::string{});
      result.order.push_back(result.viewers.back());
    }
  }
}

// Inspection requests: a node of a graph (every output of a query or reference node, or one socket).
void inspect_requests(GraphPass& pass) {
  for (const auto& requested : pass.inspected) for (const auto& slot : pass.slots) {
    if (slot.ref.owner != requested.graph.owner || slot.ref.tag != requested.graph.tag) continue;
    const auto expanded = expanded_graph_node(requested);
    for (const auto& node : slot.graph->nodes) {
      // Image nodes run in the graph's image part; this value pass cannot evaluate their
      // ports, so inspecting one here would only post false diagnostics on its card.
      if (fx_graph_node_kind(node.kind)) continue;
      const Context context{&slot, &node};
      const auto* origin = context.origin();
      if (!(((node.id == expanded && requested.socket.empty()) || (node.id == expanded && node.kind != K::group_value) ||
             (origin && origin->graph == requested.graph && origin->node == requested.node &&
              (requested.socket.empty() || origin->socket == requested.socket))) && graph_node_type(node.kind)->has_output)) continue;
      if (graph_is_query(node.kind) && requested.socket.empty()) {
        for (const auto& spec : graph_query_outputs(node.kind)) graph_engine::inspect_value(pass, context, spec.id);
      } else if (graph_has_reference(node.kind) && requested.socket.empty()) {
        if (const auto target = resolve_graph_reference(pass.document, slot.ref.owner, node.reference))
          for (const auto& spec : graph_properties(pass.document, *target))
            if (graph_property_scope(graph_property_first(spec)) == node.scope) graph_engine::inspect_value(pass, context, spec.id);
      } else graph_engine::inspect_value(pass, context, node.kind == K::group_value ? std::string_view{} : requested.socket);
    }
  }
}

}  // namespace

GraphEvaluation evaluate_node_graphs(const Document& document, double frame, const Document* authored, GraphEvaluationCache* retained,
                                     std::span<const GraphNodeRef> inspected, const GeometryEvaluationContext& geometry_context,
                                     const std::function<bool(const Uuid&)>& include_owner,
                                      const ImagePixelResolver& images, const SoundAudioResolver& audio,
                                      std::int64_t preview_iteration, std::stop_token cancellation,
                                      const EvalContext* outer, const DataTableSnapshot* data_tables) {
  GraphEvaluation result;
  const auto started = std::chrono::steady_clock::now();
  GraphEvaluationCache temporary;
  auto& cache = retained ? *retained : temporary;
  if (cache.document != document.id()) {
    auto rendered_images = std::move(cache.rendered_images);
    cache = {};
    cache.document = document.id();
    cache.rendered_images = std::move(rendered_images);
  }
  // Without any graph and without a previously compiled program the full pass
  // below compiles nothing and returns an empty evaluation; skip the hierarchy walk.
  if (cache.program.empty() && !document.has_node_graphs() && !document_drives_fx_graphs(document)) {
    cache.index.reset();  // nothing left to index, and no authored document to keep alive
    result.duration_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count();
    return result;
  }
  {
    GraphPass pass(document, frame, authored, cache, inspected, geometry_context, include_owner, images, audio, preview_iteration,
                   std::move(cancellation), outer, result);
    pass.retained = retained != nullptr;
    pass.data_tables = data_tables ? data_tables : outer ? outer->data_tables : nullptr;
    graph_engine::compile_graph_pass(pass);
    pass.memo.reset(pass.index.slot_socket.size());
    result.order.reserve(std::min(pass.contexts.size() + pass.writers.size(), GraphEvaluationCache::limit));
    for (std::size_t i = 0; i < pass.writers.size(); ++i) (void)graph_engine::pass_write(pass, i);
    const auto published = result.writes.size();
    drop_coupled_graph_writes(result.writes, pass.failed_writes, [&](const Uuid& owner) { return graph_engine::pass_solved_camera_owner(pass, owner); });
    if (result.writes.size() != published)  // a dropped coupled write is no Solved Camera write either
      std::erase_if(result.solved_writes, [&](const GraphSolvedWrite& solved) {
        return std::ranges::none_of(result.writes, [&](const AnimationSample& write) { return write.owner == solved.owner && write.property == solved.property; });
      });
    if (!result.writes.empty() && std::ranges::any_of(pass.contexts, [](const auto& ctx) { return ctx.node->kind == K::bend || ctx.node->kind == K::modifier; })) {
      pass.geometry_document = document;
      apply_graph_writes(*pass.geometry_document, result.writes, document.mutation_revision(), {});
    }
    publish_outputs(pass);
    inspect_requests(pass);
    graph_engine::finish_graph_program(pass);
    result.duration_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count();
  }
  return result;
}
} // namespace vecto::core
