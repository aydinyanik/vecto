#include "node_graph_loop_runtime.hpp"

#include "node_graph_pass.hpp"
#include "node_graph_program.hpp"

#include <algorithm>

namespace vecto::core::graph_engine {
namespace {
const std::optional<GraphValue>* inspection(const GraphLoopRuntime& loops, std::uint32_t context, std::string_view socket) {
  const auto at = loops.inspections.find(context);
  if (at == loops.inspections.end()) return nullptr;
  for (const auto& [id, value] : at->second) if (id == socket) return &value;
  return nullptr;
}
void set_inspection(GraphLoopRuntime& loops, std::uint32_t context, std::string_view socket, std::optional<GraphValue> value) {
  auto& entries = loops.inspections[context];
  for (auto& [id, known] : entries) if (id == socket) { known = std::move(value); return; }
  entries.emplace_back(std::string(socket), std::move(value));
}
}  // namespace

bool in_loop(const GraphPass& pass) noexcept { return !pass.loops.frames.empty(); }

bool loop_exhausted(GraphPass& pass) {
  return !pass.loops.frames.empty() && (++pass.loops.work > kGraphLoopWork || pass.cancellation.stop_requested());
}

std::optional<GraphValue> loop_begin_value(GraphPass& pass, const Context& ctx, std::string_view socket) {
  const auto begin = ctx.index();
  for (auto at = pass.loops.frames.rbegin(); at != pass.loops.frames.rend(); ++at) if (at->begin == begin) {
    if (socket == "geometry") return at->original;
    if (socket == "previous_geometry") return at->previous;
    if (socket == "iteration") return std::int64_t(at->index);
  }
  pass_diagnose(pass, ctx, "Loop Begin values are available inside their paired Loop End. Use a Viewer for iteration preview."); return {};
}

std::optional<GraphValue> loop_operation(GraphPass& pass, const Context& ctx, std::string_view socket) {
  auto& loops = pass.loops;
  auto& result = pass.result;
  const auto& end = *ctx.node;
  const auto& tag = ctx.tag();
  if (end.kind == K::geometry_property) {
    const auto geometry = pass_input(pass, ctx, 0), index = pass_input(pass, ctx, 1);
    const auto* g = geometry ? std::get_if<GraphGeometryPtr>(&*geometry) : nullptr;
    const auto* i = index ? std::get_if<std::int64_t>(&*index) : nullptr;
    if (!g || !*g || !i || *i < 0 || end.integer < 0 || std::size_t(end.integer) >= kGraphGeometryProperties.size()) {
      pass_diagnose(pass, ctx, "Geometry Property needs Geometry and a nonnegative Point Index."); return {};
    }
    const std::vector<GraphLoopPoint>* points{};
    for (const auto& frame : loops.frames) if (frame.original == *g && frame.points) { points = frame.points; break; }
    std::string error;
    if (!points) {
      if (loops.property_geometry != *g) {
        loops.property_points = graph_loop_points(**g, error); loops.property_geometry = error.empty() ? *g : nullptr;
        loops.work += loops.property_points.size();
      }
      points = &loops.property_points;
    }
    if (loops.work > kGraphLoopWork || pass.cancellation.stop_requested()) {
      pass_diagnose(pass, ctx, "Geometry properties exceeded the work budget or were cancelled."); return {};
    }
    auto value = error.empty() ? graph_geometry_property(*points, std::size_t(*i), kGraphGeometryProperties[std::size_t(end.integer)].id, error) : std::nullopt;
    if (!error.empty()) pass_diagnose(pass, ctx, error);
    ++result.operations; return value;
  }
  if (end.kind == K::set_point_position) {
    const auto geometry = pass_input(pass, ctx, 0), index = pass_input(pass, ctx, 1), position = pass_input(pass, ctx, 2);
    if (!geometry || !index || !position) return {};
    const auto* g = std::get_if<GraphGeometryPtr>(&*geometry);
    const auto* i = std::get_if<std::int64_t>(&*index); const auto* p = std::get_if<Point>(&*position);
    if (!g || !*g || !i || *i < 0 || !p) { pass_diagnose(pass, ctx, "Set Point Position needs Geometry, a nonnegative Integer index and Vec2D position."); return {}; }
    for (const auto& member : (*g)->members) if (member.path) loops.work += member.path->elements.size();
    if (loops.work > kGraphLoopWork || pass.cancellation.stop_requested()) { pass_diagnose(pass, ctx, "Point edits exceed the shared loop work budget or were cancelled."); return {}; }
    std::string error; auto output = graph_set_point_position(**g, std::size_t(*i), *p, error);
    if (!error.empty()) pass_diagnose(pass, ctx, error);
    ++result.operations; return output ? std::optional<GraphValue>{output} : std::nullopt;
  }
  const auto* begin = graph_node(tag, end.loop_partner);
  if (!begin || begin->kind != K::loop_begin || begin->loop_partner != end.id || loops.frames.size() >= 16) {
    pass_diagnose(pass, ctx, "Loop pair is missing or exceeds the 16-zone nesting budget."); return {};
  }
  const auto start = ctx.sibling(begin);
  const auto domain = pass_input(pass, start, 0), repeat = pass_input(pass, start, 1), seed = pass_input(pass, start, 2),
             collect = pass_input(pass, ctx, 0);
  if (!domain || !repeat || !seed || !collect) return {};
  const auto original = std::get<GraphGeometryPtr>(*seed);
  const auto count = std::get<std::int64_t>(*repeat);
  if (count < 0 || count > std::int64_t(kGraphLoopIterations)) { pass_diagnose(pass, ctx, "Iterations must be between 0 and 100000."); return {}; }
  std::vector<GraphLoopPoint> points;
  std::size_t iterations = std::size_t(count);
  if (std::get<std::string>(*domain) == "Points") {
    if (!original) { pass_diagnose(pass, ctx, "Points mode needs point-cloud or curve Geometry."); return {}; }
    std::string error; points = graph_loop_points(*original, error);
    if (!error.empty()) { pass_diagnose(pass, ctx, error); return {}; }
    iterations = points.size();
  }
  auto final = original;
  auto collection = std::get<bool>(*collect) ? std::make_shared<GraphGeometry>() : nullptr;
  std::size_t elements{}, members{};
  if (!iterations) for (const auto& viewer : tag.nodes) if (viewer.kind == K::viewer) {
    std::string error; const auto scope = graph_loop_scope(tag, viewer.id, error);
    if (std::ranges::find(scope, begin->id) != scope.end()) loops.previews[ctx.sibling(&viewer).index()] = {};
  }
  const auto preview = iterations ? (pass.preview_iteration < 0 ? iterations - 1 : std::min(std::size_t(pass.preview_iteration), iterations - 1)) : 0;
  for (std::size_t iteration = 0; iteration < iterations; ++iteration) {
    if (++loops.work > kGraphLoopWork || pass.cancellation.stop_requested()) {
      pass_diagnose(pass, ctx, pass.cancellation.stop_requested() ? "Loop evaluation cancelled." : "Nested loops exceed the shared 1000000-operation budget."); return {};
    }
    auto saved = pass.memo.enter_iteration();
    auto saved_rays = std::move(pass.ray_results); pass.ray_results.clear();
    auto saved_rolls = std::move(pass.roll_results); pass.roll_results.clear();
    auto saved_landmarks = std::move(pass.landmarks);
    pass.landmarks.clear();
    auto saved_stabilizations = std::move(pass.stabilizations);
    pass.stabilizations.clear();
    auto saved_cameras = std::move(pass.solved_cameras);
    pass.solved_cameras.clear();
    loops.frames.push_back({start.index(), original, final,
        iteration, std::get<std::string>(*domain) == "Points" ? &points : nullptr, iteration == preview});
    bool ok = true;
    if (const auto value = pass_input(pass, ctx, 1)) {
      final = std::get<GraphGeometryPtr>(*value);
      if (collection && final) {
        members += final->members.size();
        for (const auto& member : final->members) if (member.path) elements += member.path->elements.size();
        if (elements > kGraphLoopElements || members > kGraphLoopElements) { ok = false; pass_diagnose(pass, ctx, "Collected geometry exceeds the 200000-element budget."); }
        else collection->members.insert(collection->members.end(), final->members.begin(), final->members.end());
      }
    } else ok = false;
    if (ok && std::ranges::all_of(loops.frames, &GraphLoopRuntime::Frame::preview)) {
      for (const auto& viewer : tag.nodes) if (viewer.kind == K::viewer) {
        std::string error; const auto scope = graph_loop_scope(tag, viewer.id, error);
        if (!scope.empty() && scope.back() == begin->id)
          loops.previews[ctx.sibling(&viewer).index()] = pass_input(pass, ctx.sibling(&viewer), 0);
      }
      for (const auto& request : pass.inspected) if (request.graph.owner == ctx.graph().owner && request.graph.tag == ctx.graph().tag)
        for (const auto& node : tag.nodes) {
          const auto member = ctx.sibling(&node);
          const auto* origin = member.origin();
          const bool matches = node.id == expanded_graph_node(request) || (origin &&
              origin->graph == request.graph && origin->node == request.node &&
              (request.socket.empty() || origin->socket == request.socket));
          if (!matches) continue;
          std::string error; const auto scope = graph_loop_scope(tag, node.id, error);
          if (scope.empty() || scope.back() != begin->id) continue;
          const std::string member_socket = node.kind == K::group_value ? "" : request.socket;
          set_inspection(loops, member.index(), member_socket, pass_evaluate(pass, member, member_socket));
        }
    }
    loops.frames.pop_back();
    pass.memo.leave_iteration(std::move(saved));
    pass.ray_results = std::move(saved_rays); pass.roll_results = std::move(saved_rolls);
    pass.landmarks = std::move(saved_landmarks);
    pass.stabilizations = std::move(saved_stabilizations);
    pass.solved_cameras = std::move(saved_cameras);
    if (!ok) {
      if (loops.work > kGraphLoopWork || pass.cancellation.stop_requested()) pass_diagnose(pass, ctx, "Loop evaluation stopped at the shared work budget or cancellation request.");
      return {};
    }
  }
  if (collection) final = collection;
  const auto at = ctx.index();
  pass.memo.set(at, pass.index.slot(at, "geometry"), "geometry", {2, GraphValue{final}});
  ++result.operations;
  const auto* value = pass.memo.find(at, pass.index.slot(at, socket), socket);
  return value ? value->number : std::nullopt;
}

std::optional<GraphValue> loop_viewer(GraphPass& pass, const Context& ctx) {
  if (!graph_input(*ctx.node, 0)) return {};
  const auto& tag = ctx.tag();
  std::string error; const auto scope = graph_loop_scope(tag, ctx.node->id, error);
  if (scope.empty()) return pass_input(pass, ctx, 0);
  const auto* begin = graph_node(tag, scope.front());
  const auto* end = begin ? graph_node(tag, begin->loop_partner) : nullptr;
  if (end) (void)pass_evaluate(pass, ctx.sibling(end), "geometry");
  const auto at = pass.loops.previews.find(ctx.index());
  return at != pass.loops.previews.end() ? at->second : std::nullopt;
}

bool loop_previewed(const GraphPass& pass, const Context& viewer) { return pass.loops.previews.contains(viewer.index()); }

void inspect_value(GraphPass& pass, const Context& ctx, std::string_view socket) {
  const auto& tag = ctx.tag();
  std::string error; const auto scope = graph_loop_scope(tag, ctx.node->id, error);
  std::optional<GraphValue> value;
  if (scope.empty()) value = pass_evaluate(pass, ctx, socket);
  else {
    const auto* begin = graph_node(tag, scope.front());
    const auto* end = begin ? graph_node(tag, begin->loop_partner) : nullptr;
    if (end) (void)pass_evaluate(pass, ctx.sibling(end), "geometry");
    if (const auto* known = inspection(pass.loops, ctx.index(), socket)) value = *known;
  }
  // Each context and socket appears once (its own identity, before mapping to the authored node).
  const auto index = ctx.index();
  if (std::ranges::none_of(pass.order_raw, [&](const auto& item) { return item.first == index && item.second == socket; }))
    pass_order(pass, ctx, value, socket);
}
}  // namespace vecto::core::graph_engine
