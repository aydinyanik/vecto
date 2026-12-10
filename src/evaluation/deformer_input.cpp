#include "deformer_input.hpp"

#include "vecto/core/document_algorithms.hpp"

#include <cmath>
#include <limits>
#include <utility>

namespace vecto::core {
namespace {

Point end_point(const PathElement& element) noexcept {
  return element.points[element.verb == PathVerb::cubic ? 2 : element.verb == PathVerb::quadratic ? 1 : 0];
}

}  // namespace

// Buckets the path's anchors on a grid of about one anchor per cell.
UnaffectedAnchors::UnaffectedAnchors(const CanonicalPath& path, const Uuid& deformer) : deformer_(deformer) {
  for (std::size_t element = 0; element < path.elements.size(); ++element)
    if (path.elements[element].verb != PathVerb::close)
      anchors_.push_back({end_point(path.elements[element]), input_unaffected(path, deformer, element)});
  if (anchors_.empty()) return;
  Rect bounds{anchors_.front().point.x, anchors_.front().point.y, 0.0, 0.0};
  for (const auto& anchor : anchors_) bounds = united(bounds, {anchor.point.x, anchor.point.y, 0.0, 0.0});
  origin_ = {bounds.x, bounds.y};
  const auto side = static_cast<std::size_t>(std::ceil(std::sqrt(static_cast<double>(anchors_.size()))));
  columns_ = rows_ = std::max<std::size_t>(side, 1);
  cell_ = std::max({bounds.width / columns_, bounds.height / rows_, 1e-6});
  cells_.assign(columns_ * rows_, {});
  for (std::size_t index = 0; index < anchors_.size(); ++index) cells_[cell_of(anchors_[index].point)].push_back(index);
}

std::size_t UnaffectedAnchors::cell_of(Point point) const noexcept {
  const auto clamp = [](double value, std::size_t count) {
    return static_cast<std::size_t>(std::clamp(std::floor(value), 0.0, static_cast<double>(count - 1)));
  };
  return clamp((point.y - origin_.y) / cell_, rows_) * columns_ + clamp((point.x - origin_.x) / cell_, columns_);
}

bool UnaffectedAnchors::held(Point point) const noexcept {
  if (anchors_.empty()) return false;
  const auto column = static_cast<std::ptrdiff_t>(cell_of(point) % columns_);
  const auto row = static_cast<std::ptrdiff_t>(cell_of(point) / columns_);
  double best = std::numeric_limits<double>::infinity();
  bool result = false;
  // Rings of cells outward; a ring farther than the best distance cannot hold a nearer anchor.
  const auto rings = static_cast<std::ptrdiff_t>(std::max(columns_, rows_));
  for (std::ptrdiff_t ring = 0; ring <= rings; ++ring) {
    if (std::isfinite(best) && (static_cast<double>(ring) - 1.0) * cell_ > std::sqrt(best)) break;
    for (auto y = row - ring; y <= row + ring; ++y)
      for (auto x = column - ring; x <= column + ring; ++x) {
        if (std::max(std::abs(x - column), std::abs(y - row)) != ring || x < 0 || y < 0 ||
            x >= static_cast<std::ptrdiff_t>(columns_) || y >= static_cast<std::ptrdiff_t>(rows_)) continue;
        for (const auto index : cells_[static_cast<std::size_t>(y) * columns_ + static_cast<std::size_t>(x)]) {
          const double dx = anchors_[index].point.x - point.x, dy = anchors_[index].point.y - point.y;
          if (const double distance = dx * dx + dy * dy; distance < best) {
            best = distance;
            result = anchors_[index].held;
          }
        }
      }
  }
  return result;
}

std::shared_ptr<const CanonicalPath> UnaffectedAnchors::mark(const std::shared_ptr<const CanonicalPath>& copy,
                                                             AffineTransform to_path) const {
  if (!copy || copy->elements.empty()) return copy;
  auto marked = *copy;
  const SelectionSetRef marker{deformer_, std::string(kUnaffectedOutput)};
  std::erase_if(marked.selections, [&](const auto& span) { return span.selection == marker; });
  for (std::size_t element = 0; element < marked.elements.size(); ++element) {
    const auto& value = marked.elements[element];
    if (value.verb == PathVerb::close || !held(transform_point(to_path, end_point(value)))) continue;
    if (!marked.selections.empty() && marked.selections.back().selection == marker &&
        marked.selections.back().end == element)
      marked.selections.back().end = element + 1;
    else marked.selections.push_back({marker, element, element + 1});
  }
  return std::make_shared<const CanonicalPath>(std::move(marked));
}

void mark_unaffected_copies(const Uuid& deformer, const std::shared_ptr<const CanonicalPath>& path,
                            std::shared_ptr<const TextPaintPlan>& paint_plan,
                            EvaluatedSharedVector<EvaluatedAppearanceLayer>& appearance_layers,
                            std::shared_ptr<const CanonicalPath>& clip_path) {
  if (!path || std::ranges::none_of(path->selections, [&](const auto& span) {
        return span.selection.owner == deformer && span.selection.key == kUnaffectedOutput; }))
    return;
  const UnaffectedAnchors anchors(*path, deformer);
  if (paint_plan) {
    auto plan = std::make_shared<TextPaintPlan>(*paint_plan);
    for (auto& batch : plan->batches)
      if (batch.path && batch.path != path) batch.path = anchors.mark(batch.path, {});
    paint_plan = std::move(plan);
  }
  if (!appearance_layers.empty()) {
    const auto& view = std::as_const(appearance_layers);
    std::vector<EvaluatedAppearanceLayer> layers(view.begin(), view.end());
    for (auto& layer : layers) layer.path = anchors.mark(layer.path, layer.replay_transform);
    appearance_layers = std::move(layers);
  }
  clip_path = anchors.mark(clip_path, {});
}

}  // namespace vecto::core
