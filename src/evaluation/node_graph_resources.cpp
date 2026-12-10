#include "node_graph_resources.hpp"
#include "vecto/core/action_result.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/eval_context.hpp"
#include "vecto/core/evaluator.hpp"
#include <algorithm>
#include <set>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace vecto::core {
GraphFieldPtr GraphResourceContext::field(const Uuid& target, std::string& error) {
  if (!document_.find_field(target)) { error = "Field output requires a Field object."; return {}; }
  if (!snapshot_) snapshot_ = std::make_shared<const Document>(document_);
  return std::make_shared<const GraphField>(GraphField{snapshot_, target, {}});
}
bool GraphResourceContext::capture(const Uuid& target, std::vector<DrawItem>& items,
    std::shared_ptr<const EvaluatedPointSource>* points, std::string& error) {
  if (geometry_.size() + items_.size() >= 16) {
    error = "Object Geometry exceeds the 16 captured branches per evaluation budget."; return false;
  }
  auto eval = outer_ ? *outer_ : EvalContext{};
  if (GraphCaptureChain::recursive(eval.geometry_captures, document_.id(), target)) {
    error = "Object Geometry has a recursive temporal dependency."; return false;
  }
  const GraphCaptureChain capturing{eval.geometry_captures, document_.id(), target};
  // A fresh evaluator cannot read graph output overrides back into their source.
  RectangleEvaluator capture;
  if (images_) {
    std::vector<std::pair<std::string, std::shared_ptr<const ImagePixels>>> published;
    for (const auto& id : graph_objects(document_))
      if (const auto* image = document_.raster.find_image(id))
        if (auto pixels = images_(*image)) published.emplace_back(image_content_key(*image), std::move(pixels));
    capture.publish_images(document_, published);
  }
  // Fields in the branch sample this document's frame; their diagnostics are discarded.
  EvalDiagnostics diagnostics;
  eval.authored = &document_; eval.sampled = &document_; eval.frame = frame_; eval.audio = audio_;
  eval.diagnostics = &diagnostics; eval.geometry_captures = &capturing;
  const auto captured = capture.capture_graph_branch(eval, document_, target, frame_, items, context_, points);
  if (!captured.ok) error = captured.message;
  return captured.ok;
}
const std::vector<DrawItem>* GraphResourceContext::items(const Uuid& target, std::string& error) {
  if (const auto at = items_.find(target.text()); at != items_.end()) return &at->second;
  std::vector<DrawItem> items;
  if (!capture(target, items, nullptr, error)) return nullptr;
  return &items_.emplace(target.text(), std::move(items)).first->second;
}
GraphGeometryPtr GraphResourceContext::geometry(const Uuid& target, const Uuid& owner, bool source_look,
    std::string& error) {
  const auto key = target.text() + ':' + owner.text() + (source_look ? ":look" : "");
  if (const auto at = geometry_.find(key); at != geometry_.end()) return at->second;
  const auto owner_world = document_.world_matrix(owner);
  const auto owner_inverse = owner_world ? inverse(*owner_world) : std::nullopt;
  if (!owner_inverse) { error = "Object Geometry requires an invertible graph-owner transform."; return {}; }
  std::vector<DrawItem> items;
  std::shared_ptr<const EvaluatedPointSource> points;
  if (!capture(target, items, &points, error)) return {};
  auto result = std::make_shared<GraphGeometry>();
  if (points) {
    if (points->points.size() > 100000) { error = "Object Points exceeds the 100000-point capture budget."; return {}; }
    auto path = std::make_shared<CanonicalPath>();
    for (const auto& point : points->points) path->elements.push_back({PathVerb::move, {point.position, {}, {}}});
    if (points->bounds) path->bounds = *points->bounds;
    const auto world = document_.world_matrix(target).value_or(AffineTransform{});
    result->members.push_back({path, compose(*owner_inverse, world), 0, 1, false,
        std::make_shared<const std::vector<PointCloudPoint>>(points->points), target.text()});
  }
  std::set<std::tuple<const CanonicalPath*, double, double, double, double, double, double,
      std::string, std::string, std::uint32_t, std::uint32_t>> seen;
  std::size_t elements{};
  for (const auto& item : items) {
    if (points) break; // Display markers are not additional source anchors.
    if (!item.path) continue;
    const auto m = compose(*owner_inverse, item.world_matrix);
    if (!seen.emplace(item.path.get(), m.a, m.b, m.c, m.d, m.tx, m.ty,
        item.owner.text(), item.source.text(), item.member_index, item.member_count).second) continue;
    elements += item.path->elements.size();
    if (elements > 200000) { error = "Object Geometry exceeds the 200000 path-element capture budget."; return {}; }
    const auto moves = std::ranges::count(item.path->elements, PathVerb::move, &PathElement::verb);
    const bool filled = item.canonical_filled_region && moves && moves == std::ranges::count(item.path->elements, PathVerb::close, &PathElement::verb);
    result->members.push_back({item.path, m, item.member_index, item.member_count, filled, {}, item.source.text()});
    // Source Look: the shape draws with the fills and strokes of the object that drew it. The
    // mark names that object, so its look stays linked and no colour travels with the path.
    if (source_look && document_.appearance.appearance_of(item.owner))
      result->members.back().fill_appearance = result->members.back().stroke_appearance = item.owner;
  }
  geometry_.emplace(key, result);
  return result;
}
}
