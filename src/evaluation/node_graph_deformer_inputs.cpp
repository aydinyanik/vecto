#include "node_graph_deformer_inputs.hpp"
#include "node_graph_bend.hpp"
#include "../modifiers/fit_curve_map.hpp"
#include "../modifiers/spline_deformer_map.hpp"
#include "slice_extend_batch.hpp"

namespace vecto::core {
namespace {
// Every contour of a socket as one modifier-local path, like a referenced curve.
std::shared_ptr<const CanonicalPath> curve(const GraphGeometryPtr& geometry, AffineTransform owner_to_cage, bool limited) {
  if (!geometry) return {};
  auto result = std::make_shared<CanonicalPath>();
  bool first = true;
  for (const auto& member : geometry->members) {
    if (!member.path || member.path->elements.empty()) continue;
    if (limited && result->elements.size() + member.path->elements.size() > 200000) return {};
    const auto path = transform_canonical_path(member.path, compose(owner_to_cage, member.local_matrix));
    result->bounds = first ? path->bounds : united(result->bounds, path->bounds);
    if (first) result->fill_rule = path->fill_rule;
    first = false;
    result->elements.insert(result->elements.end(), path->elements.begin(), path->elements.end());
  }
  return first ? nullptr : result;
}
// Each member is its own body, like separate hierarchy children.
std::vector<DrawItem> draw_items(const GraphGeometryPtr& geometry) {
  std::vector<DrawItem> items;
  if (!geometry) return items;
  for (const auto& member : geometry->members) {
    DrawItem item;
    item.path = member.path;
    item.world_matrix = member.local_matrix;
    item.role = member.filled_region ? DrawRole::fill : DrawRole::stroke;
    item.generated_instance = true;
    item.member_index = static_cast<std::uint32_t>(items.size());
    items.push_back(std::move(item));
  }
  return items;
}
Rect source_scope(const GraphGeometry& input, AffineTransform owner_to_cage, bool fit) {
  Rect scope{};
  bool first = true;
  for (const auto& member : input.members) if (member.path && !member.path->elements.empty()) {
    const auto local = fit ? fit_curve_source_bounds(*member.path) : member.path->bounds;
    const auto relative = compose(owner_to_cage, member.local_matrix);
    for (const Point corner : {Point{local.x, local.y}, Point{local.x + local.width, local.y},
                              Point{local.x, local.y + local.height}, Point{local.x + local.width, local.y + local.height}}) {
      const auto p = transform_point(relative, corner);
      if (first) { scope = {p.x, p.y, 0, 0}; first = false; continue; }
      const double right = std::max(scope.x + scope.width, p.x), bottom = std::max(scope.y + scope.height, p.y);
      scope.x = std::min(scope.x, p.x); scope.y = std::min(scope.y, p.y);
      scope.width = right - scope.x; scope.height = bottom - scope.y;
    }
  }
  return scope;
}
}  // namespace

bool graph_deformer_reads_inputs(DeformerKind kind) noexcept {
  return kind == DeformerKind::spline || kind == DeformerKind::fit_curve || kind == DeformerKind::slice_extend;
}

std::optional<GraphValue> evaluate_graph_referenced_deformer(const Document& document, const BendIntent& intent,
    const GraphGeometryPtr& input, const GraphDeformerInputs& sockets, const GeometryEvaluationContext& context,
    std::string& error, GraphDeformerFields* fields) {
  if (input->members.empty() || (!fields && deformer_is_identity(intent))) return GraphValue{input};
  const auto cage_to_owner = affine_from(intent.transform);
  const auto owner_to_cage = inverse(cage_to_owner);
  if (!owner_to_cage) { error = "Deformer cage transform cannot be inverted."; return {}; }
  BendEvaluationContext native{context.quality, compose(context.local_to_view, cage_to_owner),
      compose(context.local_to_document, cage_to_owner)};
  if (fields && !fields->prepare(intent, cage_to_owner, *input, error)) return {};
  Rect scope{0, 0, intent.width, intent.height};
  FitCurveCache fit_cache;
  SliceExtendBatch slices;
  if (intent.kind == DeformerKind::spline) {
    native.spline_path = curve(sockets.guide, *owner_to_cage, true);
    native.rail_path = curve(sockets.rail, *owner_to_cage, true);
    // Without its spline the hierarchy modifier shows its source.
    if (!native.spline_path) return GraphValue{input};
    scope = source_scope(*input, *owner_to_cage, false);
    native.spline_plan = prepare_spline_deformer(native);
  } else if (intent.kind == DeformerKind::fit_curve) {
    native.fit_curve_cache = &fit_cache;
    native.spline_path = curve(sockets.fit, *owner_to_cage, false);
    if (!native.spline_path) return GraphValue{input};
    if (intent.fit_curve.auto_cage) scope = source_scope(*input, *owner_to_cage, true);
  } else if (intent.kind == DeformerKind::slice_extend) {
    const auto items = draw_items(input);
    Rect bounds{};
    for (const auto& item : items) bounds = united(bounds, transformed_bounds(item.path->bounds, compose(*owner_to_cage, item.world_matrix)));
    native.slice_cutters = prepare_slice_extend_cutters(intent, draw_items(sockets.cutters), *owner_to_cage, bounds);
    native.spline_path = native.slice_cutters->fingerprint_path;
    if (fields) slices = prepare_slice_extend_batch(document, fields->intent(), items, *owner_to_cage, native, fields->sampler());
    else slices = prepare_slice_extend_batch(document, intent, items, *owner_to_cage, native, FieldStackSampler{});
    native.slice_fraction = slices.fraction;
  } else {
    error = "Deformer reads no graph inputs."; return {};
  }
  auto output = std::make_shared<GraphGeometry>();
  output->members.reserve(input->members.size());
  for (std::size_t i = 0; i < input->members.size(); ++i) {
    const auto& member = input->members[i];
    if (member.path->elements.empty()) { output->members.push_back(member); continue; }
    if (!slices.plans.empty()) native.slice_plan = slices.plans[i];
    BendEvaluationContext bound;
    const auto& member_context = graph_deformer_member_context(native, fields, *input, i, bound);
    const auto result = evaluate_bend_path(member.path, intent, scope, member_context, compose(*owner_to_cage, member.local_matrix));
    // Never publish a partly deformed population or hide native source bypass.
    if (result.warning) { error = *result.warning; return {}; }
    if (!result.path) { error = "Deformer produced no usable geometry."; return {}; }
    auto matrix = cage_to_owner;
    if (i < slices.shifts.size()) {
      const auto shift = slices.shifts[i];
      matrix.tx += cage_to_owner.a * shift.x + cage_to_owner.c * shift.y;
      matrix.ty += cage_to_owner.b * shift.x + cage_to_owner.d * shift.y;
    }
    output->members.push_back({result.path, matrix, member.index, member.count, member.filled_region});
  }
  return GraphValue{GraphGeometryPtr{std::move(output)}};
}
}
