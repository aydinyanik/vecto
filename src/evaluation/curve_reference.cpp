#include "curve_reference.hpp"
#include "vecto/core/action_result.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/document_intents.hpp"
#include "vecto/core/primitive_paths.hpp"
#include <set>
#include <tuple>
#include <unordered_map>

namespace vecto::core {
namespace {
std::shared_ptr<const CanonicalPath> collect(const Uuid& source,
    const GeometryReferenceResolver& resolve) {
  auto result = std::make_shared<CanonicalPath>();
  std::set<std::tuple<const CanonicalPath*, double, double, double, double, double, double>> seen;
  bool first = true;
  for (const auto& item : resolve(source)) {
    if (!item.path || item.path->elements.empty()) continue;
    const auto& m = item.world_matrix;
    if (!seen.emplace(item.path.get(), m.a, m.b, m.c, m.d, m.tx, m.ty).second) continue;
    if (result->elements.size() + item.path->elements.size() > 200000) return {};
    const auto path = transform_canonical_path(item.path, m);
    result->bounds = first ? path->bounds : united(result->bounds, path->bounds);
    if (first) result->fill_rule = path->fill_rule;
    first = false;
    result->elements.insert(result->elements.end(), path->elements.begin(), path->elements.end());
  }
  return first ? nullptr : result;
}

// A 3D Spline draws nothing, so no evaluated item carries it. A planar reader takes its
// flattened curve, local Z ignored, as Flatten to Path gives it (docs/features/splines-3d.md
// section 8).
std::shared_ptr<const CanonicalPath> flattened_spline(const Document& document, const Spline3DIntent& spline,
    AffineTransform world_to_local) {
  const auto world = document.world_matrix(spline.id);
  if (!world) return nullptr;
  auto curve = std::make_shared<const CanonicalPath>(evaluate_live_path_corners(spline));
  if (curve->elements.empty()) return nullptr;
  return transform_canonical_path(std::move(curve), compose(world_to_local, *world));
}

using Regions = std::vector<std::shared_ptr<const CanonicalPath>>;
std::shared_ptr<const Regions> collect_regions(const Uuid& source, const GeometryReferenceResolver& resolve) {
  auto result = std::make_shared<Regions>();
  std::set<std::tuple<const CanonicalPath*, double, double, double, double, double, double>> seen;
  std::size_t elements{};
  for (const auto& item : resolve(source)) {
    if (!item.path || item.path->elements.empty()) continue;
    const auto& m = item.world_matrix;
    if (!seen.emplace(item.path.get(), m.a, m.b, m.c, m.d, m.tx, m.ty).second) continue;
    if ((elements += item.path->elements.size()) > 200000) return {};
    result->push_back(transform_canonical_path(item.path, m));
  }
  return result->empty() ? nullptr : result;
}
}

EvalContext::Curves curve_reference_resolver(GeometryReferenceResolver resolve) {
  return [resolve = std::move(resolve),
      cache = std::unordered_map<Uuid, std::shared_ptr<const CanonicalPath>>{}](const Uuid& source) mutable {
    if (const auto found = cache.find(source); found != cache.end()) return found->second;
    const auto curve = collect(source, resolve);
    if (cache.size() < 32 && curve) cache.emplace(source, curve);
    return curve;
  };
}

EvalContext::Regions region_reference_resolver(GeometryReferenceResolver resolve) {
  return [resolve = std::move(resolve),
      cache = std::unordered_map<Uuid, std::shared_ptr<const Regions>>{}](const Uuid& source) mutable {
    if (const auto found = cache.find(source); found != cache.end()) return found->second;
    auto regions = collect_regions(source, resolve);
    if (cache.size() < 32 && regions) cache.emplace(source, regions);
    return regions;
  };
}

std::shared_ptr<const Regions> evaluated_region_references(const EvalContext& eval, const Document& document,
    const Uuid& source, EvaluationQuality quality) {
  if (eval.regions && eval.curve_document == &document) return eval.regions(source);
  if (GraphCaptureChain::recursive(eval.geometry_captures, document.id(), source)) return {};
  const GraphCaptureChain capturing{eval.geometry_captures, document.id(), source};
  auto context = eval;
  context.geometry_captures = &capturing;
  RectangleEvaluator evaluator;
  return collect_regions(source, [&](const Uuid& id) {
    std::vector<DrawItem> items;
    GeometryEvaluationContext geometry; geometry.quality = quality;
    const auto captured = evaluator.capture_graph_branch(context, document, id, eval.frame, items, geometry);
    if (!captured.ok) items.clear();
    return items;
  });
}

std::shared_ptr<const CanonicalPath> evaluated_curve_reference(const EvalContext& eval, const Document& document,
    const Uuid& source, AffineTransform world_to_local, EvaluationQuality quality) {
  if (eval.curves && eval.curve_document == &document) {
    const auto path = eval.curves(source);
    return path ? transform_canonical_path(path, world_to_local) : nullptr;
  }
  if (GraphCaptureChain::recursive(eval.geometry_captures, document.id(), source)) return {};
  const GraphCaptureChain capturing{eval.geometry_captures, document.id(), source};
  auto context = eval;
  context.geometry_captures = &capturing;
  RectangleEvaluator evaluator;
  const auto path = collect(source, [&](const Uuid& id) {
    std::vector<DrawItem> items;
    GeometryEvaluationContext geometry; geometry.quality = quality;
    const auto captured = evaluator.capture_graph_branch(context, document, id, eval.frame, items, geometry);
    if (!captured.ok) items.clear();
    return items;
  });
  return path ? transform_canonical_path(path, world_to_local) : nullptr;
}

std::shared_ptr<const CanonicalPath> path_field_curve_reference(const EvalContext& eval, const Document& document,
    const Uuid& source, AffineTransform world_to_local, EvaluationQuality quality) {
  if (const auto* spline = document.splines_3d.find(source)) return flattened_spline(document, *spline, world_to_local);
  return evaluated_curve_reference(eval, document, source, world_to_local, quality);
}
} // namespace vecto::core
